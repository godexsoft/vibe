#include "util/markdown.hpp"

#include <cmark.h>

#include <algorithm>
#include <cstdlib>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::util {

constexpr auto kHorizontalWhitespace = " \t";

namespace {

using Node = std::unique_ptr<cmark_node, decltype(&cmark_node_free)>;
using Iterator = std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)>;

constexpr std::pair<std::string_view, std::string_view> kEmojiAliases[] = {
#include "util/emoji_aliases.inc"
};

void
replaceEmojiShortcodes(cmark_node* root)
{
    Iterator const iterator(cmark_iter_new(root), cmark_iter_free);
    for (auto event = cmark_iter_next(iterator.get()); event != CMARK_EVENT_DONE;
         event = cmark_iter_next(iterator.get())) {
        if (event != CMARK_EVENT_ENTER)
            continue;

        auto* node = cmark_iter_get_node(iterator.get());
        if (cmark_node_get_type(node) != CMARK_NODE_TEXT)
            continue;

        std::string_view const original(cmark_node_get_literal(node));
        if (!original.contains(':'))
            continue;

        std::string replaced;
        replaced.reserve(original.size());
        for (auto index = 0uz; index < original.size();) {
            if (original[index] == ':') {
                auto const end = original.find(':', index + 1);
                if (end != std::string_view::npos) {
                    auto const name = original.substr(index + 1, end - index - 1);
                    auto const found = std::ranges::lower_bound(
                        kEmojiAliases, name, std::less<>{}, [](auto const& entry) { return entry.first; }
                    );
                    if (found != std::end(kEmojiAliases) && found->first == name) {
                        replaced += found->second;
                        index = end + 1;
                        continue;
                    }
                }
            }

            replaced += original[index++];
        }

        if (replaced != original)
            cmark_node_set_literal(node, replaced.c_str());
    }
}

void
expandTaskLists(cmark_node* root)
{
    static constexpr auto kInputTypeCheckboxDisabled = "<input type=\"checkbox\" disabled> ";
    static constexpr auto kInputTypeCheckboxCheckedDisabled = "<input type=\"checkbox\" checked disabled> ";

    Iterator const iterator(cmark_iter_new(root), cmark_iter_free);
    for (auto event = cmark_iter_next(iterator.get()); event != CMARK_EVENT_DONE;
         event = cmark_iter_next(iterator.get())) {
        if (event != CMARK_EVENT_ENTER)
            continue;

        auto* item = cmark_iter_get_node(iterator.get());
        if (cmark_node_get_type(item) != CMARK_NODE_ITEM)
            continue;

        auto* paragraph = cmark_node_first_child(item);
        if (cmark_node_get_type(paragraph) != CMARK_NODE_PARAGRAPH)
            continue;

        auto* first = cmark_node_first_child(paragraph);
        if (cmark_node_get_type(first) != CMARK_NODE_TEXT)
            continue;

        std::string_view const literal(cmark_node_get_literal(first));
        if (literal.size() < 4
            || literal[0] != '['
            || literal[2] != ']'
            || (literal[1] != ' ' && literal[1] != 'x' && literal[1] != 'X')
            || (literal[3] != ' ' && literal[3] != '\t'))
            continue;

        Node checkbox(cmark_node_new(CMARK_NODE_CUSTOM_INLINE), cmark_node_free);
        cmark_node_set_on_enter(
            checkbox.get(), literal[1] == ' ' ? kInputTypeCheckboxDisabled : kInputTypeCheckboxCheckedDisabled
        );
        if (cmark_node_insert_before(first, checkbox.get()) == 0)
            continue;

        [[maybe_unused]] auto const* insertedCheckbox = checkbox.release();
        auto const remainder = std::string(literal.substr(4));
        cmark_node_set_literal(first, remainder.c_str());
    }
}

Node
parseMarkdown(std::string_view text)
{
    return Node(cmark_parse_document(text.data(), text.size(), CMARK_OPT_VALIDATE_UTF8), cmark_node_free);
}

std::string
headingText(cmark_node* heading)
{
    std::string text;
    Iterator const iterator(cmark_iter_new(heading), cmark_iter_free);
    for (auto event = cmark_iter_next(iterator.get()); event != CMARK_EVENT_DONE;
         event = cmark_iter_next(iterator.get())) {
        if (event != CMARK_EVENT_ENTER)
            continue;

        auto* node = cmark_iter_get_node(iterator.get());
        auto const type = cmark_node_get_type(node);
        if (type == CMARK_NODE_TEXT || type == CMARK_NODE_CODE) {
            text += cmark_node_get_literal(node);
        } else if (type == CMARK_NODE_SOFTBREAK || type == CMARK_NODE_LINEBREAK) {
            text += ' ';
        }
    }

    return text;
}

std::string
headingSlug(std::string_view text)
{
    static constexpr auto kSection = "section";

    std::string slug;
    for (unsigned char const ch : text) {
        if (ch >= 'A' && ch <= 'Z') {
            slug += static_cast<char>(ch + ('a' - 'A'));
        } else if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') {
            slug += static_cast<char>(ch);
        } else if (ch == ' ' || ch == '\t') {
            slug += '-';
        }
    }

    return slug.empty() ? kSection : slug;
}

std::string
takeHeadingId(cmark_node* heading)
{
    static constexpr auto kHeadingAnchorOpen = "{#";
    static constexpr auto kAnchorIdCharacters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";

    auto* last = cmark_node_last_child(heading);
    if (cmark_node_get_type(last) != CMARK_NODE_TEXT)
        return {};

    auto const text = std::string_view(cmark_node_get_literal(last));
    auto const marker = text.rfind(kHeadingAnchorOpen);
    if (!text.ends_with('}')
        || marker == std::string_view::npos
        || (marker != 0 && text[marker - 1] != ' ' && text[marker - 1] != '\t'))
        return {};

    auto const id = text.substr(marker + 2, text.size() - marker - 3);
    if (id.empty() || id.find_first_not_of(kAnchorIdCharacters) != std::string_view::npos)
        return {};

    auto end = text.substr(0, marker).find_last_not_of(kHorizontalWhitespace);
    if (end != std::string_view::npos && text[end] == '#') {
        auto const closingHashes = text.substr(0, end + 1).find_last_not_of('#');
        if (closingHashes != std::string_view::npos && (text[closingHashes] == ' ' || text[closingHashes] == '\t'))
            end = text.substr(0, closingHashes).find_last_not_of(kHorizontalWhitespace);
    }

    auto const label = std::string(text.substr(0, end + 1));
    auto normalized = normalizeMarkdownFragment(id);
    cmark_node_set_literal(last, label.c_str());

    return normalized;
}

MarkdownSpan
sourceSpan(cmark_node* node)
{
    return {
        .line = static_cast<std::size_t>(cmark_node_get_start_line(node)),
        .column = static_cast<std::size_t>(cmark_node_get_start_column(node)),
        .endLine = static_cast<std::size_t>(cmark_node_get_end_line(node)),
        .endColumn = static_cast<std::size_t>(cmark_node_get_end_column(node)),
    };
}

std::vector<std::string_view>
tableCells(std::string_view line)
{
    static constexpr auto kTrimWhitespace = " \t\r";

    auto const firstNonSpace = line.find_first_not_of(kTrimWhitespace);
    if (firstNonSpace == std::string_view::npos)
        return {{}};

    line = line.substr(firstNonSpace, line.find_last_not_of(kTrimWhitespace) - firstNonSpace + 1);
    if (!line.empty() && line.front() == '|')
        line.remove_prefix(1);

    if (!line.empty() && line.back() == '|')
        line.remove_suffix(1);

    std::vector<std::string_view> cells;
    auto start = 0uz;
    bool escaped = false;
    bool inCode = false;

    // NOLINTNEXTLINE(no-raw-loops): Cell boundaries depend on escape and code-span state.
    for (auto i = 0uz; i < line.size(); ++i) {
        if (escaped) {
            escaped = false;
            continue;
        }

        if (line[i] == '\\') {
            escaped = true;
            continue;
        }

        if (line[i] == '`')
            inCode = !inCode;

        if (line[i] == '|' && !inCode) {
            cells.push_back(line.substr(start, i - start));
            start = i + 1;
        }
    }

    cells.push_back(line.substr(start));
    for (auto& cell : cells) {
        auto const first = cell.find_first_not_of(kHorizontalWhitespace);
        if (first == std::string_view::npos) {
            cell = {};
            continue;
        }

        auto const last = cell.find_last_not_of(kHorizontalWhitespace);
        cell = cell.substr(first, last - first + 1);
    }

    return cells;
}

bool
isTableDelimiter(std::vector<std::string_view> const& cells)
{
    if (cells.empty())
        return false;

    for (auto cell : cells) {
        if (!cell.empty() && cell.front() == ':')
            cell.remove_prefix(1);

        if (!cell.empty() && cell.back() == ':')
            cell.remove_suffix(1);

        if (cell.size() < 3 || cell.find_first_not_of('-') != std::string_view::npos)
            return false;
    }

    return true;
}

void
expandTables(cmark_node* root, std::string_view text)
{
    static constexpr auto kTableN = "<table>\n";
    static constexpr auto kTbodyTableN = "</tbody></table>\n";
    static constexpr auto kTheadTr = "<thead><tr>";
    static constexpr auto kTr = "<tr>";
    static constexpr auto kTrTheadNTbody = "</tr></thead>\n<tbody>";
    static constexpr auto kTrN = "</tr>\n";
    static constexpr auto kTh = "<th>";
    static constexpr auto kTd = "<td>";
    static constexpr auto kTableHeaderClose = "</th>";
    static constexpr auto kTableCellClose = "</td>";

    std::vector<std::string_view> lines;
    for (auto start = 0uz; start < text.size();) {
        auto const end = text.find('\n', start);
        lines.push_back(text.substr(start, end == std::string_view::npos ? end : end - start));
        if (end == std::string_view::npos)
            break;

        start = end + 1;
    }

    auto const visit = [&](auto&& self, cmark_node* parent) -> void {
        for (auto* node = cmark_node_first_child(parent); node != nullptr;) {
            auto* next = cmark_node_next(node);
            if (cmark_node_get_type(node) != CMARK_NODE_PARAGRAPH) {
                self(self, node);
                node = next;
                continue;
            }

            auto const first = static_cast<std::size_t>(cmark_node_get_start_line(node));
            auto const last = static_cast<std::size_t>(cmark_node_get_end_line(node));
            if (first == 0 || last > lines.size() || last < first + 1) {
                node = next;
                continue;
            }

            auto const headers = tableCells(lines[first - 1]);
            auto const separators = tableCells(lines[first]);
            if (headers.size() != separators.size() || !isTableDelimiter(separators)) {
                node = next;
                continue;
            }

            Node table(cmark_node_new(CMARK_NODE_CUSTOM_BLOCK), cmark_node_free);
            cmark_node_set_on_enter(table.get(), kTableN);
            cmark_node_set_on_exit(table.get(), kTbodyTableN);
            auto tableEnd = last;
            for (auto line = first + 1; line < last; ++line) {
                if (!lines[line].contains('|') || tableCells(lines[line]).size() != headers.size()) {
                    tableEnd = line;
                    break;
                }
            }

            for (auto line = first - 1; line < tableEnd; ++line) {
                if (line == first)
                    continue;

                auto const cells = tableCells(lines[line]);
                Node row(cmark_node_new(CMARK_NODE_CUSTOM_BLOCK), cmark_node_free);
                cmark_node_set_on_enter(row.get(), line == first - 1 ? kTheadTr : kTr);
                cmark_node_set_on_exit(row.get(), line == first - 1 ? kTrTheadNTbody : kTrN);
                for (auto const cellText : cells) {
                    Node cell(cmark_node_new(CMARK_NODE_CUSTOM_INLINE), cmark_node_free);
                    cmark_node_set_on_enter(cell.get(), line == first - 1 ? kTh : kTd);
                    cmark_node_set_on_exit(cell.get(), line == first - 1 ? kTableHeaderClose : kTableCellClose);
                    auto const parsed = parseMarkdown(cellText);
                    if (auto* paragraph = cmark_node_first_child(parsed.get())) {
                        for (auto* child = cmark_node_first_child(paragraph); child != nullptr;) {
                            auto* following = cmark_node_next(child);
                            cmark_node_unlink(child);
                            cmark_node_append_child(cell.get(), child);
                            child = following;
                        }
                    }

                    cmark_node_append_child(row.get(), cell.release());
                }

                cmark_node_append_child(table.get(), row.release());
            }

            if (!cmark_node_replace(node, table.get())) {
                node = next;
                continue;
            }

            Node const replaced(node, cmark_node_free);
            auto* insertionPoint = table.get();
            [[maybe_unused]] auto const* insertedTable = table.release();
            if (tableEnd < last) {
                std::string remainder;
                for (auto const& line : std::span(lines).subspan(tableEnd, last - tableEnd)) {
                    remainder += line;
                    remainder += '\n';
                }

                auto const parsed = parseMarkdown(remainder);
                for (auto* child = cmark_node_first_child(parsed.get()); child != nullptr;) {
                    auto* following = cmark_node_next(child);
                    cmark_node_unlink(child);
                    cmark_node_insert_after(insertionPoint, child);
                    insertionPoint = child;
                    child = following;
                }
            }

            node = next;
        }
    };
    visit(visit, root);
}

}  // namespace

MarkdownContents
inspectMarkdown(std::string_view text)
{
    auto const root = parseMarkdown(text);
    replaceEmojiShortcodes(root.get());
    MarkdownContents contents;
    auto* heading = cmark_node_first_child(root.get());
    if (cmark_node_get_type(heading) == CMARK_NODE_HEADING && cmark_node_get_heading_level(heading) == 1) {
        takeHeadingId(heading);
        contents.title = MarkdownTitle{.text = headingText(heading), .span = sourceSpan(heading)};
    }

    Iterator const iterator(cmark_iter_new(root.get()), cmark_iter_free);
    for (auto event = cmark_iter_next(iterator.get()); event != CMARK_EVENT_DONE;
         event = cmark_iter_next(iterator.get())) {
        auto* node = cmark_iter_get_node(iterator.get());
        if (event == CMARK_EVENT_ENTER && cmark_node_get_type(node) == CMARK_NODE_IMAGE)
            contents.images.push_back({.url = cmark_node_get_url(node), .span = sourceSpan(node)});
    }

    return contents;
}

std::string
normalizeMarkdownFragment(std::string_view fragment)
{
    std::string normalized(fragment);
    for (auto& ch : normalized) {
        if (ch >= 'A' && ch <= 'Z')
            ch = static_cast<char>(ch + ('a' - 'A'));
    }

    return normalized;
}

std::string
renderMarkdownToHtml(
    MarkdownText text,
    HeadingPrefix headingPrefix,
    LinkResolver const& resolveLink,
    ImageResolver const& resolveImage
)
{
    auto const root = parseMarkdown(text);
    expandTables(root.get(), text);
    expandTaskLists(root.get());
    std::unordered_set<std::string> usedIds;
    Iterator const iterator(cmark_iter_new(root.get()), cmark_iter_free);
    for (auto event = cmark_iter_next(iterator.get()); event != CMARK_EVENT_DONE;
         event = cmark_iter_next(iterator.get())) {
        if (event != CMARK_EVENT_ENTER)
            continue;

        auto* node = cmark_iter_get_node(iterator.get());
        auto const type = cmark_node_get_type(node);
        if (type == CMARK_NODE_HEADING && !headingPrefix.value_of().empty()) {
            auto slug = takeHeadingId(node);
            if (slug.empty())
                slug = headingSlug(headingText(node));

            auto id = slug;
            for (auto suffix = 1uz; !usedIds.insert(id).second; ++suffix)
                id = std::format("{}-{}", slug, suffix);

            Node anchor(cmark_node_new(CMARK_NODE_CUSTOM_INLINE), cmark_node_free);
            auto const html = std::format("<span id=\"{}{}\"></span>", headingPrefix.value_of(), id);
            cmark_node_set_on_enter(anchor.get(), html.c_str());
            if (cmark_node_prepend_child(node, anchor.get()) != 0) [[maybe_unused]]
                auto const* insertedAnchor = anchor.release();

            constexpr int kMaximumHeadingLevel = 6;
            cmark_node_set_heading_level(node, std::min(cmark_node_get_heading_level(node) + 2, kMaximumHeadingLevel));
        } else if (type == CMARK_NODE_LINK || type == CMARK_NODE_IMAGE) {
            auto const& resolve = type == CMARK_NODE_LINK ? resolveLink.value_of() : resolveImage.value_of();
            auto const target = resolve(cmark_node_get_url(node));
            if (!target.empty())
                cmark_node_set_url(node, target.c_str());
        }
    }

    replaceEmojiShortcodes(root.get());
    std::unique_ptr<char, decltype(&std::free)> const html(cmark_render_html(root.get(), CMARK_OPT_DEFAULT), std::free);

    return html ? std::string(html.get()) : std::string{};
}

}  // namespace vibe::util
