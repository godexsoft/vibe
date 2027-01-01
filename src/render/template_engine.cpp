#include "render/template_engine.hpp"

#include "core/types.hpp"
#include "render/detail/template_engine_types.hpp"
#include "render/errors.hpp"
#include "render/html_escape.hpp"
#include "util/installed_spells.hpp"
#include "util/markdown.hpp"

#include <cmark.h>
#include <inja/inja.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <ranges>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe {

constexpr auto kScopeSeparator = "::";
constexpr auto kEm = "em";
constexpr auto kStrong = "strong";
constexpr auto kCode = "code";
constexpr auto kInlineTag = "inline_tag";
constexpr auto kTag = "tag";
constexpr auto kContent = "content";
constexpr auto kLocation = "location";
constexpr auto kFile = "file";

namespace {

constexpr auto kSplitCallback = "split";
constexpr auto kMatchesCallback = "matches";
constexpr auto kContainsCallback = "contains";
constexpr auto kStartsWithCallback = "startsWith";
constexpr auto kRenderFileError = "Error rendering template: ";
constexpr auto kSpellsDirectory = "spells";

std::string
renderFragment(std::string const& name, inja::json const& data)
{
    static constexpr auto kBundledSpellsEnvironmentVariable = "VIBE_BUNDLED_SPELLS";

    thread_local detail::FragmentLibrary kLIBRARY;
    auto [it, inserted] = kLIBRARY.templates.try_emplace(name);
    if (inserted) {
        auto const* bundled = std::getenv(kBundledSpellsEnvironmentVariable);
        auto const spells = (bundled != nullptr) && ((*bundled) != 0)
            ? std::filesystem::path(bundled)
            : vibe::util::installedSpellDirectory().value_or(
                  std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / kSpellsDirectory
              );
        auto const path = spells / "templates/fragments" / (name + ".html");
        it->second = kLIBRARY.environment.parse_template(path);
    }

    auto html = kLIBRARY.environment.render(it->second, data);
    if (html.ends_with('\n'))
        html.pop_back();

    return html;
}

std::string
displayName(std::string name, std::string root)
{
    if (root.empty())
        return name;

    if (!root.starts_with(kScopeSeparator))
        root.insert(0, kScopeSeparator);

    // NOLINTNEXTLINE(no-raw-loops): Remove complete scope separators, never a lone colon.
    while (root.ends_with(kScopeSeparator))
        root.resize(root.size() - 2);

    if (name == root)
        return name.substr(root.rfind(kScopeSeparator) + 2);

    auto const prefix = root + "::";
    for (auto pos = name.find(prefix); pos != std::string::npos; pos = name.find(prefix, pos)) {
        if (pos == 0
            || ((std::isalnum(static_cast<unsigned char>(name[pos - 1])) == 0)
                && name[pos - 1] != '_'
                && name[pos - 1] != ':')) {
            name.erase(pos, prefix.size());
        } else {
            pos += prefix.size();
        }
    }

    return name;
}

std::string
requirementExpression(std::string_view clause)
{
    static constexpr auto kRequires = "requires";
    constexpr auto kRequiresLength = std::string_view(kRequires).size();

    auto const trim = [](std::string_view& value) {
        auto const whitespace = [](char character) { return std::isspace(static_cast<unsigned char>(character)) != 0; };
        value.remove_prefix(std::ranges::find_if_not(value, whitespace) - value.begin());
        value.remove_suffix(std::ranges::find_if_not(value | std::views::reverse, whitespace) - value.rbegin());
    };
    trim(clause);
    if (!clause.starts_with(kRequires)
        || (clause.size() > kRequiresLength
            && (std::isspace(static_cast<unsigned char>(clause[kRequiresLength])) == 0)
            && clause[kRequiresLength] != '('))
        return std::string(clause);

    clause.remove_prefix(kRequiresLength);
    trim(clause);
    if (clause.size() < 2 || clause.front() != '(' || clause.back() != ')')
        return std::string(clause);

    int depth = 0;
    char quote = 0;
    bool escaped = false;

    // NOLINTNEXTLINE(no-raw-loops): Quote and nesting state determine when the scan can stop.
    for (std::size_t index = 0; index < clause.size(); ++index) {
        auto const character = clause[index];
        if (quote != 0) {
            if (escaped) {
                escaped = false;
            } else if (character == '\\') {
                escaped = true;
            } else if (character == quote) {
                quote = 0;
            }
        } else if (character == '\'' || character == '"') {
            quote = character;
        } else if (character == '(') {
            ++depth;
        } else if (character == ')') {
            --depth;
            if (depth == 0 && index + 1 < clause.size())
                return std::string(clause);
        }
    }

    if (depth != 0 || (quote != 0))
        return std::string(clause);

    clause.remove_prefix(1);
    clause.remove_suffix(1);
    trim(clause);

    return std::string(clause);
}

std::string
formatRequirementExpression(std::string_view expression)
{
    std::string result;
    int parentheses = 0;
    int braces = 0;
    int brackets = 0;
    int angles = 0;
    char quote = 0;
    bool escaped = false;
    bool pendingSpace = false;
    for (std::size_t index = 0; index < expression.size(); ++index) {
        auto const character = expression[index];
        if (quote != 0) {
            result += character;
            if (escaped) {
                escaped = false;
            } else if (character == '\\') {
                escaped = true;
            } else if (character == quote) {
                quote = 0;
            }

            continue;
        }

        if (std::isspace(static_cast<unsigned char>(character)) != 0) {
            pendingSpace = true;
            continue;
        }

        if ((character == '&' || character == '|')
            && index + 1 < expression.size()
            && expression[index + 1] == character
            && parentheses == 0
            && braces == 0
            && brackets == 0
            && angles == 0) {
            result.erase(result.find_last_not_of(' ') + 1);

            if (!result.empty())
                result += '\n';

            result += character;
            result += character;
            pendingSpace = true;
            ++index;
            continue;
        }

        if (pendingSpace && !result.empty() && result.back() != '\n' && result.back() != ' ')
            result += ' ';

        pendingSpace = false;
        result += character;
        if (character == '\'' || character == '"') {
            quote = character;
        } else if (character == '(') {
            ++parentheses;
        } else if (character == ')' && parentheses > 0) {
            --parentheses;
        } else if (character == '{') {
            ++braces;
        } else if (character == '}' && braces > 0) {
            --braces;
        } else if (character == '[') {
            ++brackets;
        } else if (character == ']' && brackets > 0) {
            --brackets;
        } else if (
            character == '<'
            && index > 0
            && ((std::isalnum(static_cast<unsigned char>(expression[index - 1])) != 0)
                || expression[index - 1] == '_'
                || expression[index - 1] == ':'
                || expression[index - 1] == '>')
        ) {
            ++angles;
        } else if (character == '>' && angles > 0) {
            --angles;
        }
    }

    return result;
}

/**
 * @brief Reverses render::escapeHtml, decoding each of its entities once.
 */
std::string
unescapeHtml(std::string_view text)
{
    constexpr std::size_t kEntityCount = 5;
    static constexpr std::array<std::pair<std::string_view, char>, kEntityCount> kEntities{
        {
            {"&amp;", '&'},
            {"&lt;", '<'},
            {"&gt;", '>'},
            {"&quot;", '"'},
            {"&#39;", '\''},
        },
    };
    std::string decoded;
    decoded.reserve(text.size());
    while (!text.empty()) {
        auto const entity =
            std::ranges::find_if(kEntities, [&](auto const& entry) { return text.starts_with(entry.first); });
        if (entity == kEntities.end()) {
            decoded += text.front();
            text.remove_prefix(1);
        } else {
            decoded += entity->second;
            text.remove_prefix(entity->first.size());
        }
    }

    return decoded;
}

std::string
renderInlineMarkdownToHtml(std::string_view source)
{
    static constexpr auto kP = "<p>";
    static constexpr auto kParagraphClose = "</p>\n";
    static constexpr auto kParagraphBoundary = "</p>\n<p>";
    static constexpr auto kBrBr = "<br><br>";

    std::unique_ptr<cmark_node, decltype(&cmark_node_free)> const root(
        cmark_parse_document(source.data(), source.size(), CMARK_OPT_UNSAFE), cmark_node_free
    );
    if (!root)
        return std::string(source);

    // The source is already HTML-escaped. Markdown decodes entities in text but keeps code literally,
    // so code would be escaped twice; decode it here so cmark escapes it once.

    std::unique_ptr<cmark_iter, decltype(&cmark_iter_free)> const iterator(cmark_iter_new(root.get()), cmark_iter_free);
    for (auto event = cmark_iter_next(iterator.get()); event != CMARK_EVENT_DONE;
         event = cmark_iter_next(iterator.get())) {
        auto* node = cmark_iter_get_node(iterator.get());
        auto const type = cmark_node_get_type(node);
        if (event == CMARK_EVENT_ENTER && (type == CMARK_NODE_CODE || type == CMARK_NODE_CODE_BLOCK)) {
            auto const literal = unescapeHtml(cmark_node_get_literal(node));
            cmark_node_set_literal(node, literal.c_str());
        }
    }

    std::unique_ptr<char, decltype(&std::free)> const rendered(
        cmark_render_html(root.get(), CMARK_OPT_UNSAFE), std::free
    );
    if (!rendered)
        return std::string(source);

    std::string html(rendered.get());
    if (html.starts_with(kP) && html.ends_with(kParagraphClose)) {
        html = html.substr(std::string_view(kP).size(), html.size() - std::string_view(kParagraphBoundary).size());
        for (auto next = html.find(kParagraphBoundary); next != std::string::npos;
             next = html.find(kParagraphBoundary, next + std::string_view(kParagraphBoundary).size()))
            html.replace(next, std::string_view(kParagraphBoundary).size(), kBrBr);
    }

    return html;
}

std::string
renderDocText(std::string_view text, bool markup = true)
{
    static constexpr auto kEscapedCommandPrefix = "@\\";
    static constexpr auto kC = "c";
    static constexpr auto kParagraphCommand = "p";
    static constexpr auto kB = "b";
    static constexpr auto kA = "a";
    static constexpr auto kE = "e";
    static constexpr auto kHorizontalWhitespace = " \t";
    static constexpr auto kTRN = " \t\r\n";
    static constexpr auto kSentencePunctuation = ".,;:!?";

    std::string html;
    auto cursor = 0uz;
    for (auto marker = text.find_first_of(kEscapedCommandPrefix, cursor); marker != std::string_view::npos;
         marker = text.find_first_of(kEscapedCommandPrefix, cursor)) {
        auto const command = text.substr(marker + 1);
        auto const name = command.starts_with(kEm) ? std::string_view(kEm) : command.substr(0, 1);
        if ((marker > 0 && (text[marker - 1] == '@' || text[marker - 1] == '\\'))
            || (name != kC && name != kParagraphCommand && name != kB && name != kA && name != kE && name != kEm)
            || command.size() <= name.size()
            || (command[name.size()] != ' ' && command[name.size()] != '\t')) {
            cursor = marker + 1;
            continue;
        }

        auto const start = text.find_first_not_of(kHorizontalWhitespace, marker + name.size() + 1);
        if (start == std::string_view::npos || text[start] == '\n') {
            cursor = marker + name.size() + 1;
            continue;
        }

        auto end = text.find_first_of(kTRN, start);
        if (end == std::string_view::npos)
            end = text.size();

        while (end > start && std::string_view(kSentencePunctuation).contains(text[end - 1]))
            --end;

        if (end == start) {
            cursor = start;
            continue;
        }

        html += render::escapeHtml(text.substr(0, marker));
        if (markup) {
            std::string_view tag = kEm;
            if (name == kB) {
                tag = kStrong;
            } else if (name == kC || name == kParagraphCommand) {
                tag = kCode;
            }

            html += renderFragment(
                kInlineTag, {{kTag, tag}, {kContent, render::escapeHtml(text.substr(start, end - start))}}
            );
        } else {
            html += render::escapeHtml(text.substr(start, end - start));
        }

        text.remove_prefix(end);
        cursor = 0;
    }

    html += render::escapeHtml(text);

    return markup ? renderInlineMarkdownToHtml(html) : html;
}

std::string
imageUrl(inja::json const& images, std::string_view file, std::string_view url)
{
    auto const page = images.find(file);
    if (page == images.end())
        return {};

    auto const image = page->find(url);

    return image != page->end() && image->is_string() ? image->get<std::string>() : std::string{};
}

std::string
renderDocImage(inja::json const& image, inja::json const& images)
{
    static constexpr auto kFormat = "format";
    static constexpr auto kHtml = "html";
    static constexpr auto kDiagnostic = "diagnostic";
    static constexpr auto kUrl = "url";
    static constexpr auto kHttps = "https://";
    static constexpr auto kHttp = "http://";
    static constexpr auto kDoubleSlash = "//";
    static constexpr auto kCaption = "caption";
    static constexpr auto kWidth = "width";
    static constexpr auto kHeight = "height";
    static constexpr auto kPx = "px";
    static constexpr auto kImage = "image";
    static constexpr auto kAlt = "alt";
    static constexpr auto kStyle = "style";

    if (image.value(kFormat, std::string{}) != kHtml || image.contains(kDiagnostic))
        return {};

    auto const& authoredUrl = image.at(kUrl).get_ref<std::string const&>();
    auto const& location = image.at(kLocation);
    auto url = imageUrl(images, location.value(kFile, std::string{}), authoredUrl);
    if (url.empty()
        && (authoredUrl.starts_with(kHttps) || authoredUrl.starts_with(kHttp) || authoredUrl.starts_with(kDoubleSlash)))
        url = authoredUrl;

    if (url.empty())
        return {};

    auto const rawCaption = image.value(kCaption, std::string{});
    auto const caption = renderDocText(rawCaption);
    std::string style;
    static std::regex const kDimension(R"(^[0-9]+(?:\.[0-9]+)?(?:%|px|em|rem|cm|mm|in|pt|pc|ch|ex|vw|vh)?$)");
    for (auto const* key : {kWidth, kHeight}) {
        auto size = image.value(key, std::string{});
        if (std::regex_match(size, kDimension)) {
            if (size.back() >= '0' && size.back() <= '9')
                size += kPx;

            style += std::format("{}:{};", key, size);
        }
    }

    return renderFragment(
        kImage,
        {
            {kUrl, render::escapeHtml(url)},
            {kAlt, renderDocText(rawCaption, false)},
            {kStyle, style},
            {kCaption, caption},
        }
    );
}

}  // namespace

TemplateEngine::TemplateEngine()
{
    static constexpr std::size_t kRootArgumentIndex = 5;
    static constexpr std::size_t kLocalKindArgumentIndex = 6;
    static constexpr std::size_t kLocalOwnerArgumentIndex = 7;
    static constexpr std::size_t kParentParametersIndex = 8;
    static constexpr std::size_t kParentKindArgumentIndex = 9;
    static constexpr std::size_t kParentOwnerArgumentIndex = 10;
    static constexpr int kBasicLinkedTypeArity = 5;
    static constexpr int kScopedLinkedTypeArity = 6;
    static constexpr int kLocalLinkedTypeArity = 8;
    static constexpr int kParentLinkedTypeArity = 11;
    static constexpr unsigned kMaximumHeadingLevel = 6;

    static constexpr auto kGroupIndices = "groupIndices";
    static constexpr auto kStart = "start";
    static constexpr auto kLine = "line";
    static constexpr auto kSourceLink = "source_link";
    static constexpr auto kIcon = "icon";
    static constexpr auto kHref = "href";
    static constexpr auto kDescription = "description";
    static constexpr auto kLabel = "label";
    static constexpr auto kShowLine = "showLine";
    static constexpr auto kSourceLinks = "sourceLinks";
    static constexpr auto kSourceLinkCallback = "sourceLink";
    static constexpr auto kSourceIcon = "sourceIcon";
    static constexpr auto kRequirementExpression = "requirementExpression";
    static constexpr auto kFormatRequirementExpression = "formatRequirementExpression";
    static constexpr auto kName = "name";
    static constexpr auto kLink = "link";
    static constexpr auto kLinkedType = "linkedType";
    static constexpr auto kReferences = "References";
    static constexpr auto kImages = "images";
    static constexpr auto kIncludedCode = "includedCode";
    static constexpr auto kIsCode = "isCode";
    static constexpr auto kIsBold = "isBold";
    static constexpr auto kIsEmphasis = "isEmphasis";
    static constexpr auto kTargetAnchor = "targetAnchor";
    static constexpr auto kAnchor = "#anchor-";
    static constexpr auto kTargetPage = "targetPage";
    static constexpr auto kPage = "#page-";
    static constexpr auto kTargetLocation = "targetLocation";
    static constexpr auto kLevel = "level";
    static constexpr auto kHasUniqueId = "hasUniqueId";
    static constexpr auto kId = "id";
    static constexpr auto kAnchorTemplate = "anchor";
    static constexpr auto kTitle = "title";
    static constexpr auto kLineNumbers = "lineNumbers";
    static constexpr auto kNumber = "number";
    static constexpr auto kText = "text";
    static constexpr auto kLanguage = "language";
    static constexpr auto kCpp = "cpp";
    static constexpr auto kNumbered = "numbered";
    static constexpr auto kLines = "lines";
    static constexpr auto kOffset = "offset";
    static constexpr auto kLength = "length";
    static constexpr auto kAnchors = "Anchors";
    static constexpr auto kCodeBlocks = "codeBlocks";
    static constexpr auto kSeeAlso = "seeAlso";
    static constexpr auto kSeeAlsoSection = "see_also";
    static constexpr auto kHasPrior = "hasPrior";
    static constexpr auto kEntries = "entries";
    static constexpr auto kRenderDocumentation = "renderDocumentation";
    static constexpr auto kRenderDocumentationFragment = "renderDocumentationFragment";
    static constexpr auto kReferencesSection = "references";
    static constexpr auto kDescriptionReferences = "descriptionReferences";
    static constexpr auto kAnchorsSection = "anchors";
    static constexpr auto kDocumentation = "documentation";
    static constexpr auto kRenderAuthoredPage = "renderAuthoredPage";
    static constexpr auto kRenderMarkdownPage = "renderMarkdownPage";
    static constexpr auto kEscapeHtml = "escapeHtml";
    static constexpr auto kDisplayName = "displayName";
    static constexpr auto kRenderDocText = "renderDocText";

    // Inja has no switch for line statements, and an empty prefix matches every line start, turning a line that
    // begins with `{` into a statement. A control character never starts a template line, so `##` stays Markdown.
    static constexpr auto kNoLineStatement = "\x01";
    env_.set_line_statement(kNoLineStatement);

    // HTML autoescape stays off: this environment also renders Markdown and TSV outputs, and the HTML
    // templates escape values with escapeHtml() while inserting pre-rendered fragments verbatim.

    setupSplitCallback();
    setupMatchesCallback();
    setupContainsCallback();
    setupStartsWithCallback();
    env_.add_callback(kGroupIndices, 2, [](inja::Arguments& args) {
        auto const& items = *args.at(0);
        auto const& field = args.at(1)->get_ref<std::string const&>();
        auto groups = inja::json::object();
        for (auto const [index, item] : std::views::enumerate(items)) {
            auto const key = item.find(field);
            if (key != item.end() && key->is_string())
                groups[key->get_ref<std::string const&>()].push_back(index);
        }

        return groups;
    });
    auto sourceAnchor =
        [](
            inja::json const& range, inja::json const& pages, std::string const& label, bool showLine, bool icon = false
        ) {
            if (!range.contains(kFile))
                return std::string{};

            auto const page = pages.find(range.at(kFile).get<std::string>());
            if (page == pages.end())
                return std::string{};

            auto const line = std::to_string(range.at(kStart).at(kLine).get<std::size_t>());
            auto const href = std::format("{}#L{}", render::escapeHtml(page->get<std::string>()), line);

            return renderFragment(
                kSourceLink,
                {
                    {kIcon, icon},
                    {kHref, href},
                    {kDescription, std::format("View source at line {}", line)},
                    {kLabel, label},
                    {kShowLine, showLine},
                    {kLine, line},
                }
            );
        };
    env_.add_callback(kSourceLinks, 3, [sourceAnchor](inja::Arguments& args) {
        auto const& ranges = *args.at(0);
        auto const& pages = *args.at(1);
        auto const label = render::escapeHtml(args.at(2)->get<std::string>());
        std::string links;
        if (ranges.is_array()) {
            for (auto const& range : ranges) {
                auto const link = sourceAnchor(range, pages, label, true);
                if (!link.empty())
                    links += link + ' ';
            }
        } else {
            links = sourceAnchor(ranges, pages, label, true);
        }

        return links;
    });
    env_.add_callback(kSourceLinkCallback, 3, [sourceAnchor](inja::Arguments& args) {
        auto const& ranges = *args.at(0);
        auto const& pages = *args.at(1);
        auto label = render::escapeHtml(args.at(2)->is_null() ? "" : args.at(2)->get<std::string>());
        if (label.empty())
            return label;

        if (ranges.is_array()) {
            for (auto const& range : ranges) {
                auto link = sourceAnchor(range, pages, label, false);
                if (!link.empty())
                    return link;
            }
        } else {
            auto link = sourceAnchor(ranges, pages, label, false);
            if (!link.empty())
                return link;
        }

        return label;
    });
    env_.add_callback(kSourceIcon, 2, [sourceAnchor](inja::Arguments& args) {
        return sourceAnchor(*args.at(0), *args.at(1), "", false, true);
    });
    env_.add_callback(kRequirementExpression, 1, [](inja::Arguments& args) {
        return requirementExpression(args.at(0)->get<std::string>());
    });
    env_.add_callback(kFormatRequirementExpression, 1, [](inja::Arguments& args) {
        return formatRequirementExpression(args.at(0)->get<std::string>());
    });
    auto const linkedType = [sourceAnchor](inja::Arguments& args) {
        auto const type = args.at(0)->get<std::string>();
        auto const scope = args.at(1)->get<std::string>();
        auto const& declarations = *args.at(2);
        auto const& pages = *args.at(3);
        auto const& templateParams = *args.at(4);
        auto const root =
            args.size() > kRootArgumentIndex ? args.at(kRootArgumentIndex)->get<std::string>() : std::string{};
        auto const parameterAnchor = [&](std::size_t kind, std::size_t owner) {
            return std::format(
                "{}-{}-tparam-",
                args.at(kind)->get<std::string>(),
                args.at(owner)->is_string() ? args.at(owner)->get<std::string>() : args.at(owner)->dump()
            );
        };
        auto const localAnchor = args.size() > kLocalOwnerArgumentIndex
            ? parameterAnchor(kLocalKindArgumentIndex, kLocalOwnerArgumentIndex)
            : std::string{};
        auto const* parentParams = args.size() > kParentOwnerArgumentIndex ? args.at(kParentParametersIndex) : nullptr;
        auto const parentAnchor =
            parentParams ? parameterAnchor(kParentKindArgumentIndex, kParentOwnerArgumentIndex) : std::string{};
        static std::regex const kNamePattern(R"((?:::)?[A-Za-z_][A-Za-z_0-9]*(?:::[A-Za-z_][A-Za-z_0-9]*)*)");

        std::string html;
        auto cursor = 0uz;
        for (std::sregex_iterator it(type.begin(), type.end(), kNamePattern), end; it != end; ++it) {
            auto const offset = static_cast<std::size_t>(it->position());
            auto const name = it->str();
            auto const label = displayName(name, root);
            html += render::escapeHtml(std::string_view(type).substr(cursor, offset - cursor));
            cursor = offset + name.size();

            auto const appendParameter = [&](inja::json const& parameters, std::string const& anchor) {
                auto const parameter =
                    std::ranges::find_if(parameters, [&](auto const& param) { return param.at(kName) == name; });
                if (parameter == parameters.end())
                    return false;

                if (anchor.empty()) {
                    html += render::escapeHtml(label);
                } else {
                    html += renderFragment(
                        kLink,
                        {
                            {
                                kHref,
                                std::format(
                                    "#{}",
                                    render::escapeHtml(std::format("{}{}", anchor, parameter - parameters.begin()))
                                ),
                            },
                            {kLabel, render::escapeHtml(label)},
                        }
                    );
                }

                return true;
            };
            if (appendParameter(templateParams, localAnchor)
                || (parentParams && appendParameter(*parentParams, parentAnchor)))
                continue;

            std::string anchor;
            auto prefix = name.starts_with(kScopeSeparator) ? std::string{} : scope;
            for (;;) {
                auto qualified = name;
                if (!name.starts_with(kScopeSeparator)) {
                    qualified = prefix;
                    qualified += kScopeSeparator;
                    qualified += name;
                }

                if (auto const declaration = declarations.find(qualified); declaration != declarations.end()) {
                    anchor = sourceAnchor(*declaration, pages, label, false);
                    break;
                }

                auto const parent = prefix.rfind(kScopeSeparator);
                if (parent == std::string::npos)
                    break;

                prefix.resize(parent);
            }

            html += anchor.empty() ? label : anchor;
        }

        html += render::escapeHtml(std::string_view(type).substr(cursor));

        return html;
    };
    env_.add_callback(kLinkedType, kBasicLinkedTypeArity, linkedType);
    env_.add_callback(kLinkedType, kScopedLinkedTypeArity, linkedType);
    env_.add_callback(kLinkedType, kLocalLinkedTypeArity, linkedType);
    env_.add_callback(kLinkedType, kParentLinkedTypeArity, linkedType);
    auto const renderDocument = [sourceAnchor](
                                    inja::json const& document,
                                    std::string const& field,
                                    inja::json const& pages,
                                    inja::json const* anchors,
                                    inja::json const& images
                                ) {
        auto const value = document.find(field);
        auto const text = value != document.end() && value->is_string() ? value->get<std::string>() : std::string{};
        auto const references = document.find(field + kReferences);
        auto const documentImages = field == "description" ? document.find(kImages) : document.end();
        auto const includes = field == "description" ? document.find(kIncludedCode) : document.end();
        auto const renderReference = [&](inja::json const& reference) {
            auto label = renderDocText(reference.at(kLabel).get<std::string>());
            if (reference.value(kIsCode, false))
                return renderFragment(kInlineTag, {{kTag, kCode}, {kContent, label}});

            if (reference.value(kIsBold, false))
                return renderFragment(kInlineTag, {{kTag, kStrong}, {kContent, label}});

            if (reference.value(kIsEmphasis, false))
                return renderFragment(kInlineTag, {{kTag, kEm}, {kContent, label}});

            for (auto const& [fieldName, prefix] : {std::pair{kTargetAnchor, kAnchor}, std::pair{kTargetPage, kPage}}) {
                if (auto const target = reference.find(fieldName); target != reference.end() && target->is_string()) {
                    return renderFragment(
                        kLink,
                        {
                            {
                                kHref,
                                prefix + render::escapeHtml(target->get_ref<std::string const&>()),
                            },
                            {kLabel, label},
                        }
                    );
                }
            }

            if (auto const location = reference.find(kTargetLocation); location != reference.end()) {
                auto link = sourceAnchor(*location, pages, label, false);
                if (!link.empty())
                    return link;
            }

            return label;
        };
        auto renderAnchor = [&](inja::json const& anchor) {
            auto const level = anchor.at(kLevel).get<unsigned>();
            auto const id = anchor.at(kHasUniqueId).get<bool>()
                ? render::escapeHtml(anchor.at(kId).get_ref<std::string const&>())
                : std::string{};

            return renderFragment(
                kAnchorTemplate,
                {
                    {kLevel, level},
                    {kId, id},
                    {kTag, std::format("h{}", std::min(3u + level, kMaximumHeadingLevel))},
                    {kTitle, renderDocText(anchor.at(kTitle).get_ref<std::string const&>())},
                }
            );
        };
        auto renderImage = [&](inja::json const& item) { return renderDocImage(item, images); };
        auto renderCode = [&](inja::json const& item) {
            auto const code = item.find(kCode);
            if (code == item.end() || !code->is_string())
                return std::string{};

            std::string sourceIcon;
            if (auto const location = item.find(kTargetLocation); location != item.end())
                sourceIcon = sourceAnchor(*location, pages, "", false, true);

            auto const& source = code->get_ref<std::string const&>();
            auto const numbered = item.value(kLineNumbers, false) && item.contains(kTargetLocation);
            auto lines = inja::json::array();
            if (numbered) {
                auto lineNumber = item.at(kTargetLocation).at(kStart).at(kLine).get<std::size_t>();
                for (auto start = 0uz; start < source.size();) {
                    auto const end = source.find('\n', start);
                    auto const lineEnd = end == std::string::npos ? source.size() : end;
                    auto const visibleEnd = lineEnd > start && source[lineEnd - 1] == '\r' ? lineEnd - 1 : lineEnd;
                    lines.push_back({
                        {kNumber, lineNumber++},
                        {
                            kText,
                            render::escapeHtml(std::string_view(source).substr(start, visibleEnd - start)),
                        },
                    });
                    start = lineEnd + (end != std::string::npos);
                }
            }

            return renderFragment(
                kCode,
                {
                    {kSourceIcon, sourceIcon},
                    {kLanguage, item.value(kLanguage, kCpp)},
                    {kNumbered, numbered},
                    {kLines, std::move(lines)},
                    {kContent, render::escapeHtml(source)},
                }
            );
        };

        std::string html;
        auto cursor = 0uz;
        auto appendMarkup = [&](inja::json const& item, auto const& renderItem) {
            auto const offset = item.at(kOffset).get<std::size_t>();
            auto const length = item.at(kLength).get<std::size_t>();
            if (offset < cursor || offset > text.size() || length > text.size() - offset)
                return;

            html += render::escapeHtml(std::string_view(text).substr(cursor, offset - cursor));
            html += renderItem(item);
            cursor = offset + length;
        };
        using detail::MarkupKind;
        std::vector<std::pair<inja::json const*, MarkupKind>> markup;
        auto const* fieldAnchors = anchors;
        if (fieldAnchors == nullptr) {
            auto const found = document.find(field + kAnchors);
            if (found != document.end() && found->is_array())
                fieldAnchors = &*found;
        }

        if (fieldAnchors != nullptr) {
            for (auto const& anchor : *fieldAnchors)
                markup.emplace_back(&anchor, MarkupKind::Anchor);
        }

        if (documentImages != document.end()) {
            for (auto const& image : *documentImages) {
                if (image.contains(kOffset))
                    markup.emplace_back(&image, MarkupKind::Image);
            }
        }

        if (includes != document.end()) {
            for (auto const& include : *includes) {
                if (include.contains(kOffset))
                    markup.emplace_back(&include, MarkupKind::Code);
            }
        }

        auto const offsetOf = [](auto const& entry) { return entry.first->at(kOffset).template get<std::size_t>(); };
        std::ranges::sort(markup, {}, offsetOf);
        auto const appendMarkupEntry = [&](auto const& entry) {
            switch (entry.second) {
                case MarkupKind::Anchor:
                    appendMarkup(*entry.first, renderAnchor);
                    break;
                case MarkupKind::Image:
                    appendMarkup(*entry.first, renderImage);
                    break;
                case MarkupKind::Code:
                    appendMarkup(*entry.first, renderCode);
                    break;
            }
        };
        auto markupIndex = 0uz;
        if (references != document.end() && references->is_array()) {
            for (auto const& reference : *references) {
                while (markupIndex < markup.size()
                       && offsetOf(markup[markupIndex]) <= reference.at(kOffset).get<std::size_t>())
                    appendMarkupEntry(markup[markupIndex++]);

                appendMarkup(reference, renderReference);
            }
        }

        while (markupIndex < markup.size())
            appendMarkupEntry(markup[markupIndex++]);

        html += render::escapeHtml(std::string_view(text).substr(cursor));
        html = renderInlineMarkdownToHtml(html);
        if (documentImages != document.end()) {
            for (auto const& image : *documentImages) {
                if (!image.contains(kOffset))
                    html += renderImage(image);
            }
        }

        if (includes != document.end()) {
            for (auto const& include : *includes) {
                if (!include.contains(kOffset))
                    html += renderCode(include);
            }
        }

        if (field == kDescription && text.empty()) {
            if (auto const blocks = document.find(kCodeBlocks); blocks != document.end() && blocks->is_array()) {
                for (auto const& block : *blocks)
                    html += renderCode(block);
            }
        }

        if (field == kDescription) {
            auto const seeAlso = document.find(kSeeAlso);
            if (seeAlso != document.end() && !seeAlso->empty()) {
                auto entries = inja::json::array();
                for (auto const& entry : *seeAlso)
                    entries.push_back(renderReference(entry));

                html += renderFragment(kSeeAlsoSection, {{kHasPrior, !html.empty()}, {kEntries, std::move(entries)}});
            }
        }

        return html;
    };
    auto const renderDocumentation = [renderDocument](inja::Arguments& args) {
        static auto const kEmpty = inja::json::object();

        return renderDocument(
            *args.at(0),
            args.at(1)->get_ref<std::string const&>(),
            *args.at(2),
            nullptr,
            args.size() == 4 ? *args.at(3) : kEmpty
        );
    };
    env_.add_callback(kRenderDocumentation, 3, renderDocumentation);
    env_.add_callback(kRenderDocumentation, 4, renderDocumentation);
    env_.add_callback(kRenderDocumentationFragment, 2, [renderDocument](inja::Arguments& args) {
        static auto const kEmpty = inja::json::object();
        auto const& entry = *args.at(0);
        inja::json document = {{kDescription, entry.at(kDescription)}};
        if (auto const references = entry.find(kReferencesSection); references != entry.end())
            document[kDescriptionReferences] = *references;

        return renderDocument(document, kDescription, *args.at(1), nullptr, kEmpty);
    });
    auto const renderAuthoredPage = [renderDocument](inja::Arguments& args) {
        static auto const kEmpty = inja::json::object();
        auto const& page = *args.at(0);
        auto const anchors = page.find(kAnchorsSection);

        return renderDocument(
            page.at(kDocumentation),
            kDescription,
            *args.at(1),
            anchors != page.end() && anchors->is_array() ? &*anchors : nullptr,
            args.size() == 3 ? *args.at(2) : kEmpty
        );
    };
    env_.add_callback(kRenderAuthoredPage, 2, renderAuthoredPage);
    env_.add_callback(kRenderAuthoredPage, 3, renderAuthoredPage);
    auto const renderMarkdownPage = [](inja::Arguments& args) {
        auto const& page = *args.at(0);
        auto const& sources = *args.at(1);
        auto const& markdownPages = *args.at(2);
        auto const& text = page.at(kDocumentation).at(kDescription).get_ref<std::string const&>();
        auto const& id = page.at(kId).get_ref<std::string const&>();
        auto const prefix = page.at(kHasUniqueId).get<bool>() ? std::format("page-{}-heading-", id) : std::string{};
        auto const file = std::filesystem::path(page.at(kLocation).at(kFile).get_ref<std::string const&>());
        inja::json const* imageUrls = nullptr;
        if (args.size() == 4) {
            auto const& images = *args.at(3);
            if (auto const found = images.find(file.string()); found != images.end())
                imageUrls = &*found;
        }

        auto const resolveImage = [imageUrls](std::string_view url) -> std::string {
            if (imageUrls != nullptr) {
                auto const target = imageUrls->find(url);
                if (target != imageUrls->end() && target->is_string())
                    return target->get<std::string>();
            }

            return {};
        };
        auto const resolveLink = [&](std::string_view url) -> std::string {
            if (url.empty() || url.starts_with('/') || url.contains(':') || url.contains('?'))
                return {};

            auto const hash = url.find('#');
            auto const path = url.substr(0, hash);
            auto const fragment = hash == std::string_view::npos ? std::string_view{} : url.substr(hash + 1);
            if (path.empty()) {
                return prefix.empty() || fragment.empty()
                    ? std::string{}
                    : std::format("#{}{}", prefix, util::normalizeMarkdownFragment(fragment));
            }

            auto const target = (file.parent_path() / path).lexically_normal();
            if (auto const article = markdownPages.find(target.generic_string());
                article != markdownPages.end() && article->is_string()) {
                auto destination = std::format("#page-{}", article->get<std::string>());
                if (!fragment.empty())
                    destination += std::format("-heading-{}", util::normalizeMarkdownFragment(fragment));

                return destination;
            }

            if (auto const source = sources.find(target.string()); source != sources.end() && source->is_string()) {
                auto destination = source->get<std::string>();
                if (!fragment.empty())
                    destination += '#' + std::string(fragment);

                return destination;
            }

            return {};
        };
        auto const headingPrefix = render::escapeHtml(prefix);

        return util::renderMarkdownToHtml(
            util::MarkdownText{text},
            util::HeadingPrefix{headingPrefix},
            util::LinkResolver{resolveLink},
            util::ImageResolver{resolveImage}
        );
    };
    env_.add_callback(kRenderMarkdownPage, 3, renderMarkdownPage);
    env_.add_callback(kRenderMarkdownPage, 4, renderMarkdownPage);
    env_.add_callback(kEscapeHtml, 1, [](inja::Arguments& args) {
        auto const& value = *args.at(0);
        return value.is_null() ? std::string{} : render::escapeHtml(value.get<std::string>());
    });
    env_.add_callback(kDisplayName, 2, [](inja::Arguments& args) {
        return displayName(args.at(0)->get<std::string>(), args.at(1)->get<std::string>());
    });
    env_.add_callback(kRenderDocText, 1, [](inja::Arguments& args) {
        auto const& value = *args.at(0);
        return value.is_null() ? std::string{} : renderDocText(value.get<std::string>());
    });
}

void
TemplateEngine::setupSplitCallback()
{
    env_.add_callback(kSplitCallback, 2, [](inja::Arguments& args) {
        std::string const input = args.at(0)->get<std::string>();
        std::string const delimiter = args.at(1)->get<std::string>();

        std::vector<std::string> result;
        auto pos = 0uz;
        auto prev = 0uz;

        while ((pos = input.find(delimiter, prev)) != std::string::npos) {
            result.push_back(input.substr(prev, pos - prev));
            prev = pos + delimiter.length();
        }

        result.push_back(input.substr(prev));

        return result;
    });
}

void
TemplateEngine::setupMatchesCallback()
{
    env_.add_callback(kMatchesCallback, 2, [](inja::Arguments& args) {
        std::string const input = args.at(0)->get<std::string>();
        std::string const pattern = args.at(1)->get<std::string>();

        std::regex const re(pattern);

        return std::regex_search(input, re);
    });
}

void
TemplateEngine::setupContainsCallback()
{
    env_.add_callback(kContainsCallback, 2, [](inja::Arguments& args) {
        std::string const input = args.at(0)->get<std::string>();
        std::string const substring = args.at(1)->get<std::string>();

        return input.contains(substring);
    });
}

void
TemplateEngine::setupStartsWithCallback()
{
    env_.add_callback(kStartsWithCallback, 2, [](inja::Arguments& args) {
        std::string const input = args.at(0)->get<std::string>();
        std::string const prefix = args.at(1)->get<std::string>();

        return input.starts_with(prefix);
    });
}

std::expected<RenderedDocument, std::string>
TemplateEngine::render(TemplateFile const& templateFile, inja::json const& data)
{
    try {
        inja::Template const temp = env_.parse_template(templateFile);
        return RenderedDocument{env_.render(temp, data)};
    } catch (std::exception const& e) {
        return std::unexpected(kRenderFileError + std::string(e.what()));
    }
}

std::expected<RenderedDocument, std::string>
TemplateEngine::renderCached(TemplateFile const& templateFile, inja::json const& data)
{
    try {
        auto const& path = templateFile.value_of();
        auto [it, inserted] = cachedTemplates_.try_emplace(path);
        if (inserted) {
            try {
                it->second = env_.parse_template(path);
            } catch (...) {
                cachedTemplates_.erase(it);
                throw;
            }
        }

        return RenderedDocument{env_.render(it->second, data)};
    } catch (std::exception const& e) {
        return std::unexpected(kRenderFileError + std::string(e.what()));
    }
}

std::expected<RenderedDocument, std::string>
TemplateEngine::renderString(TemplateText const& templateString, inja::json const& data)
{
    try {
        return RenderedDocument{env_.render(templateString.value_of(), data)};
    } catch (std::exception const& e) {
        return std::unexpected(std::format("{}{}", render::errors::kRenderTemplateError, e.what()));
    }
}

std::expected<RenderedDocument, std::string>
renderTemplateText(TemplateText const& text, inja::json const& data)
{
    try {
        return TemplateEngine{}.renderString(text, data);
    } catch (std::exception const& e) {
        return std::unexpected(std::format("{}{}", render::errors::kRenderTemplateError, e.what()));
    } catch (...) {
        return std::unexpected(render::errors::kUnknownRenderError);
    }
}

}  // namespace vibe
