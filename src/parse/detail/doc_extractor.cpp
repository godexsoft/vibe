#include "parse/detail/doc_extractor.hpp"

#include "core/types.hpp"
#include "core/warnings.hpp"
#include "parse/detail/doc_extractor_types.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_query.hpp"
#include "util/treesitter_views.hpp"
#include "util/util.hpp"

#include <fn/and_then.hpp>
#include <fn/transform.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::parse::detail {

constexpr auto kRef = "ref";
constexpr auto kLink = "link";
constexpr auto kBlockCommentClose = "*/";
constexpr auto kTrimWhitespace = " \t\r";
constexpr auto kCode = "code";
constexpr auto kVerbatim = "verbatim";
constexpr auto kBacktickFence = "```";
constexpr auto kTildeFence = "~~~";
constexpr auto kEndcode = "endcode";
constexpr auto kEndverbatim = "endverbatim";
constexpr auto kSnippet = "snippet";
constexpr auto kHorizontalWhitespace = " \t";
constexpr auto kTRN = " \t\r\n";
constexpr auto kDetails = "details";
constexpr auto kImage = "image";
constexpr auto kBrief = "brief";
constexpr auto kDoxygenBlockOpen = "/**";

namespace {

constexpr auto kParsedCommentLog = "Parsed a doxy comment: {}";
constexpr auto kDocCommentAstLog = "doc comment AST: {}";
constexpr auto kBriefQuery = "(document (brief_header (tag_name) (brief_description (brief_text) @brief_text)))";
constexpr auto kImplicitBriefQuery = "(document (brief_header . (brief_description) @brief_text))";
constexpr auto kBriefCapture = "brief_text";
constexpr auto kCppLanguage = "cpp";
constexpr auto kCodeBlockQuery = "(code_block (code_block_language) @lang (code_block_content) @content)";
constexpr auto kLanguageCapture = "lang";
constexpr auto kCodeCapture = "content";
constexpr auto kWhitespace = " \t\n\r";
constexpr std::string_view kIdentifierCharacters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
constexpr auto kDescriptionQuery = "(document (description) @description)";
constexpr auto kDescriptionCapture = "description";
constexpr auto kListItemCommand = "li";
constexpr auto kArgumentCommand = "arg";
constexpr auto kLineBreakCommand = "n";
namespace ranges = vibe::util::ranges;

ts::Query const&
briefQuery()
{
    static auto const kQuery = ts::staticQuery(ts::docCommentLanguage(), kBriefQuery, kBriefCapture);
    return kQuery;
}

ts::Query const&
implicitBriefQuery()
{
    static auto const kQuery = ts::staticQuery(ts::docCommentLanguage(), kImplicitBriefQuery, kBriefCapture);
    return kQuery;
}

ts::Query const&
codeBlockQuery()
{
    static auto const kQuery =
        ts::staticQuery(ts::docCommentLanguage(), kCodeBlockQuery, kLanguageCapture, kCodeCapture);

    return kQuery;
}

ts::Query const&
descriptionQuery()
{
    static auto const kQuery = ts::staticQuery(ts::docCommentLanguage(), kDescriptionQuery, kDescriptionCapture);
    return kQuery;
}

constexpr auto kFullDescriptionLog = "parsed full description: '{}'";
constexpr auto kMissingDescription = "nothing";

std::string
prepareDocCommentParseText(std::string text)
{
    static constexpr auto kEndlink = "endlink";
    static constexpr auto kP = "p";
    static constexpr auto kC = "c";
    static constexpr auto kB = "b";
    static constexpr auto kA = "a";
    static constexpr auto kE = "e";
    static constexpr auto kEm = "em";

    // The grammar can read inline commands as block tags and short backtick runs
    // as code fences. Mask them in the parse input while preserving source offsets.
    constexpr std::string_view letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    constexpr std::string_view markers = "@\\`";
    for (auto marker = text.find_first_of(markers); marker != std::string::npos;
         marker = text.find_first_of(markers, marker + 1)) {
        if (text[marker] == '`') {
            auto const next = text.find_first_not_of('`', marker);
            auto const end = next == std::string::npos ? text.size() : next;
            if (end - marker < 3)
                std::fill_n(text.data() + marker, end - marker, 'x');

            marker = end - 1;
            continue;
        }

        if (marker + 1 < text.size() && (text[marker + 1] == '@' || text[marker + 1] == '\\')) {
            ++marker;
            continue;
        }

        auto const afterMarker = std::string_view(text).substr(marker + 1);
        auto const name = afterMarker.substr(0, afterMarker.find_first_not_of(letters));
        if ((!name.empty() && afterMarker.size() > name.size() && afterMarker[name.size()] == '-')
            || name == kRef
            || name == kLink
            || name == kEndlink
            || name == kP
            || name == kC
            || name == kB
            || name == kA
            || name == kE
            || name == kEm
            || name == kListItemCommand
            || name == kArgumentCommand
            || name == kLineBreakCommand) {
            text[marker] = 'x';
        }
    }

    return text;
}

/**
 * @brief Rewrites `@li`, `@arg`, and `@n` in prose as Markdown without moving any byte.
 *
 * `@li item` and `@arg item` at the start of a line become list items and `@n` becomes a hard line break, so
 * offsets recorded in the text stay valid. Code blocks, fences, and code spans are left as written.
 *
 * @param text The prose to rewrite in place
 */
void
rewriteProseCommands(std::string& text)
{
    static constexpr auto kListItem = std::string_view("-  ");
    static constexpr auto kArgumentItem = std::string_view("-   ");
    static constexpr auto kLineBreak = std::string_view("\\\n");
    static constexpr auto kTrailingBreak = std::string_view("  ");
    static constexpr auto kHorizontalSpace = " \t";
    static constexpr auto kFenceLength = 3uz;

    auto const isCommand = [&](std::size_t at, std::string_view name) {
        auto const end = at + 1 + name.size();

        return at + 1 < text.size()
            && (text[at] == '@' || text[at] == '\\')
            && std::string_view(text).substr(at + 1, name.size()) == name
            && (at == 0 || (text[at - 1] != '@' && text[at - 1] != '\\'))
            && (end == text.size() || !std::isalnum(static_cast<unsigned char>(text[end])));
    };

    std::string_view endBlock;
    std::string fence;
    for (auto lineStart = 0uz; lineStart < text.size();) {
        auto lineEnd = text.find('\n', lineStart);
        if (lineEnd == std::string::npos)
            lineEnd = text.size();

        auto const first = text.find_first_not_of(kHorizontalSpace, lineStart);
        auto const line = std::string_view(text).substr(lineStart, lineEnd - lineStart);
        auto const content = first == std::string::npos || first >= lineEnd
            ? std::string_view{}
            : std::string_view(text).substr(first, lineEnd - first);
        if (!fence.empty()) {
            if (content.starts_with(fence))
                fence.clear();
        } else if (!endBlock.empty()) {
            if (content.contains(endBlock))
                endBlock = {};
        } else if (content.starts_with(kBacktickFence) || content.starts_with(kTildeFence)) {
            fence = content.substr(0, kFenceLength);
        } else if (isCommand(first, kCode)) {
            endBlock = kEndcode;
        } else if (isCommand(first, kVerbatim)) {
            endBlock = kEndverbatim;
        } else if (!line.empty()) {
            if (isCommand(first, kListItemCommand)) {
                text.replace(first, kListItem.size(), kListItem);
            } else if (isCommand(first, kArgumentCommand)) {
                text.replace(first, kArgumentItem.size(), kArgumentItem);
            }

            auto inCode = false;
            for (auto at = first; at < lineEnd; ++at) {
                if (text[at] == '`') {
                    inCode = !inCode;
                } else if (
                    !inCode
                    && isCommand(at, kLineBreakCommand)
                    && (at == 0 || (std::isalnum(static_cast<unsigned char>(text[at - 1])) == 0))
                ) {
                    text.replace(
                        at, kLineBreak.size(), at + kLineBreak.size() == lineEnd ? kTrailingBreak : kLineBreak
                    );
                }
            }
        }

        lineStart = lineEnd + 1;
    }
}

std::string_view
trim(std::string_view text)
{
    auto const start = text.find_first_not_of(kWhitespace);
    if (start == std::string_view::npos)
        return {};

    auto const end = text.find_last_not_of(kWhitespace);

    return text.substr(start, end - start + 1);
}

DocumentationLine
readDocumentationLine(std::string_view source, std::size_t& offset, std::size_t row)
{
    auto const newline = source.find('\n', offset);
    auto const end = newline == std::string_view::npos ? source.size() : newline;
    auto line = source.substr(offset, end - offset);
    if (end == source.size() && line.ends_with(kBlockCommentClose))
        line.remove_suffix(2);

    auto start = line.find_first_not_of(kTrimWhitespace, offset == 0 ? 3uz : 0uz);
    if (offset != 0 && start != std::string_view::npos && line[start] == '*')
        start = line.find_first_not_of(kTrimWhitespace, start + 1);

    DocumentationLine content{
        .text = start == std::string_view::npos ? std::string_view{} : trim(line.substr(start)),
        .byte = offset + (start == std::string_view::npos ? 0 : start),
        .row = row,
        .column = start == std::string_view::npos ? 0 : start,
    };
    offset = end + 1;

    return content;
}

std::string_view
documentationCommandName(std::string_view text)
{
    if (!text.starts_with('@') && !text.starts_with('\\'))
        return {};

    constexpr std::string_view letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    auto const word = text.substr(1);

    auto const name = word.substr(0, word.find_first_not_of(letters));
    if (name.size() < word.size() && word[name.size()] == '-')
        return {};

    return name;
}

std::vector<DocumentationCommand>
readDocumentationCommands(std::string_view source)
{
    std::vector<DocumentationCommand> commands;
    std::string_view endBlock;
    bool mayContinue = false;
    auto offset = 0uz;
    auto row = 0uz;
    while (offset < source.size()) {
        auto const content = readDocumentationLine(source, offset, row++);

        if (content.text.empty()) {
            mayContinue = false;
            continue;
        }

        auto const command = documentationCommandName(content.text);

        if (!endBlock.empty()) {
            if (command == endBlock || content.text.starts_with(endBlock))
                endBlock = {};

            continue;
        }

        if (command == kCode
            || command == kVerbatim
            || content.text.starts_with(kBacktickFence)
            || content.text.starts_with(kTildeFence)) {
            if (command == kCode) {
                endBlock = kEndcode;
            } else if (command == kVerbatim) {
                endBlock = kEndverbatim;
            } else {
                endBlock = content.text.substr(0, 3);
            }

            mayContinue = false;
            continue;
        }

        if (!command.empty()) {
            auto const arguments = trim(content.text.substr(command.size() + 1));
            commands.push_back({.name = command, .start = content, .end = content, .text = std::string(arguments)});
            mayContinue = true;
        } else if (mayContinue) {
            auto& active = commands.back();
            if (!active.text.empty())
                active.text += '\n';

            active.text += content.text;
            active.end = content;
        }
    }

    return commands;
}

std::pair<std::string_view, std::string_view>
splitSubject(std::string_view text)
{
    auto const end = text.find_first_of(kWhitespace);
    if (end == std::string_view::npos)
        return {text, {}};

    return {text.substr(0, end), trim(text.substr(end))};
}

std::pair<std::string_view, std::string_view>
readQuotedArgument(std::string_view text)
{
    if (!text.starts_with('"'))
        return splitSubject(text);

    auto const closing = text.find('"', 1);
    if (closing == std::string_view::npos)
        return {{}, {}};

    return {text.substr(1, closing - 1), trim(text.substr(closing + 1))};
}

AuthoredImage
readImageCommand(std::string_view arguments, SourceRange location)
{
    static constexpr auto kUnsupportedImageModifiers = "Unsupported @image modifiers";
    static constexpr auto kExpectedAnOutputFormatAndFileFor = "Expected an output format and file for @image";
    static constexpr auto kHtml = "html";
    static constexpr auto kLatex = "latex";
    static constexpr auto kDocbook = "docbook";
    static constexpr auto kRtf = "rtf";
    static constexpr auto kXml = "xml";
    static constexpr auto kUnknownImageOutputFormat = "Unknown @image output format";
    static constexpr auto kWidth = "width=";
    static constexpr auto kHeight = "height=";

    auto const [format, fileArguments] = splitSubject(arguments);
    auto const [url, options] = readQuotedArgument(fileArguments);
    auto image = AuthoredImage{
        .url = std::string(url),
        .location = std::move(location),
        .format = std::string(format),
    };
    if (arguments.starts_with('{')) {
        image.diagnostic = kUnsupportedImageModifiers;
        return image;
    }

    if (format.empty() || url.empty()) {
        image.diagnostic = kExpectedAnOutputFormatAndFileFor;
        return image;
    }

    if (format != kHtml && format != kLatex && format != kDocbook && format != kRtf && format != kXml) {
        image.diagnostic = kUnknownImageOutputFormat;
        return image;
    }

    auto remaining = options;
    if (remaining.starts_with('"')) {
        auto const [caption, tail] = readQuotedArgument(remaining);
        image.caption = caption;
        remaining = tail;
    }

    while (!remaining.empty()) {
        auto const [option, tail] = splitSubject(remaining);
        if (option.starts_with(kWidth)) {
            image.width = option.substr(std::string_view(kWidth).size());
        } else if (option.starts_with(kHeight)) {
            image.height = option.substr(std::string_view(kHeight).size());
        }

        remaining = tail;
    }

    return image;
}

IncludedCode
readCodeInclude(std::string_view command, std::string_view arguments, SourceRange location)
{
    static constexpr auto kLineno = "lineno";
    static constexpr auto kTrimleft = "trimleft";
    static constexpr auto kAndBlockID = " and block ID";

    bool lineNumbers = false;
    bool trimLeft = false;
    std::optional<std::string> optionDiagnostic;
    if (arguments.starts_with('{')) {
        auto const close = arguments.find('}');
        if (close == std::string_view::npos) {
            optionDiagnostic = std::format("Unclosed @{} modifiers", command);
        } else {
            auto options = arguments.substr(1, close - 1);
            while (!options.empty()) {
                auto const comma = options.find(',');
                auto const option = trim(options.substr(0, comma));
                if (option == kLineno) {
                    lineNumbers = true;
                } else if (option == kTrimleft && command == kSnippet) {
                    trimLeft = true;
                } else {
                    optionDiagnostic = std::format("Unsupported @{} modifier '{}'", command, option);
                }

                if (comma == std::string_view::npos)
                    break;

                options.remove_prefix(comma + 1);
            }

            arguments = trim(arguments.substr(close + 1));
        }
    }

    auto const [file, block] = readQuotedArgument(arguments);
    auto include = IncludedCode{
        .file = std::string(file),
        .lineNumbers = lineNumbers,
        .trimLeft = trimLeft,
        .location = std::move(location),
    };
    if (command == kSnippet) {
        include.block = block.starts_with('[') && block.ends_with(']')
            ? std::string(trim(block.substr(1, block.size() - 2)))
            : std::string(block);
    }

    if (optionDiagnostic.has_value()) {
        include.diagnostic = std::move(optionDiagnostic);
    } else if (include.file.empty() || (include.block.has_value() && include.block->empty())) {
        include.diagnostic =
            std::format("Expected a file{} for @{}", include.block.has_value() ? kAndBlockID : "", command);
    }

    include.valid = !include.diagnostic.has_value();

    return include;
}

std::string_view
referenceSelector(std::string_view text)
{
    static constexpr auto kScopeSeparator = "::";
    static constexpr auto kOperator = "operator";
    static constexpr auto kRvalueReference = "&&";
    static constexpr auto kWordTrimCharacters = " \t\r,.;\"";
    static constexpr auto kConst = "const";
    static constexpr auto kVolatile = "volatile";

    constexpr std::array operatorTokens{
        "<=>", "<<=", ">>=", "->*", "()", "[]", "++", "--", "->", "<<", ">>", "<=", ">=",
        "==",  "!=",  "&&",  "||",  "+=", "-=", "*=", "/=", "%=", "^=", "&=", "|=", "+",
        "-",   "*",   "/",   "%",   "^",  "&",  "|",  "~",  "!",  "=",  "<",  ">",  ",",
    };
    auto end = 0uz;
    auto parens = 0uz;
    auto angles = 0uz;
    for (; end < text.size(); ++end) {
        auto const ch = text[end];
        if (ch == '\n' || ch == '\r')
            break;

        if (parens == 0
            && angles == 0
            && (end == 0 || text.substr(0, end).ends_with(kScopeSeparator))
            && text.substr(end).starts_with(kOperator)) {
            auto const tokenStart =
                text.find_first_not_of(kHorizontalWhitespace, end + std::string_view(kOperator).size());
            if (tokenStart != std::string_view::npos) {
                auto const spelling = text.substr(tokenStart);
                auto const token = std::ranges::find_if(operatorTokens, [&](auto candidate) {
                    return spelling.starts_with(candidate);
                });
                if (token != operatorTokens.end()) {
                    end = tokenStart + std::string_view(*token).size() - 1;
                    continue;
                }
            }
        }

        if (ch == '(') {
            ++parens;
        } else if (ch == ')' && parens > 0) {
            --parens;
        } else if (parens == 0 && ch == '<') {
            ++angles;
        } else if (parens == 0 && ch == '>' && angles > 0) {
            --angles;
        } else if (
            parens == 0
            && angles == 0
            && !kIdentifierCharacters.contains(ch)
            && ch != ':'
            && ch != '~'
            && (ch != '-' || end <= 0 || end + 1 >= text.size() || !kIdentifierCharacters.contains(text[end + 1]))
        ) {
            break;
        }
    }

    if (parens != 0 || angles != 0)
        return {};

    if (end > 0 && text[end - 1] == ')') {
        for (;;) {
            auto const spaces = text.find_first_not_of(kHorizontalWhitespace, end);
            if (spaces == std::string_view::npos)
                break;

            auto const suffix = text.substr(spaces);
            if (suffix.starts_with(kRvalueReference)) {
                end = spaces + 2;
            } else if (suffix.starts_with('&')) {
                end = spaces + 1;
            } else if (
                auto const word = suffix.substr(0, suffix.find_first_of(kWordTrimCharacters));
                word == kConst || word == kVolatile
            ) {
                end = spaces + word.size();
            } else {
                break;
            }
        }
    }

    return text.substr(0, end);
}

std::optional<ReferenceSpelling>
readReference(std::string_view text, bool isLink)
{
    static constexpr auto kQuoteLineEnd = "\"\r\n";
    static constexpr auto kRelativePathPrefix = "./";
    static constexpr auto kReferenceCharacters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./-";
    static constexpr auto kAtEndlink = "@endlink";
    static constexpr auto kBackslashEndlink = "\\endlink";
    static constexpr auto kLineEndings = "\r\n";

    auto const first = text.find_first_not_of(kHorizontalWhitespace);
    if (first == std::string_view::npos)
        return std::nullopt;

    auto arguments = text.substr(first);
    std::string_view target;
    if (arguments.starts_with('"')) {
        auto const close = arguments.find_first_of(kQuoteLineEnd, 1);
        if (close == std::string_view::npos || arguments[close] != '"')
            return std::nullopt;

        target = arguments.substr(1, close - 1);
        arguments.remove_prefix(close + 1);
    } else {
        constexpr auto blockEnd = " \t\r\n,;!?()[]<>\"";
        auto path = arguments.substr(0, arguments.find_first_of(blockEnd));
        path = path.substr(0, path.find_last_not_of('.') + 1);

        if (path.find_first_of(kRelativePathPrefix) != std::string_view::npos
            && path.find_first_not_of(kReferenceCharacters) == std::string_view::npos) {
            target = path;
        } else {
            target = referenceSelector(arguments);
        }

        arguments.remove_prefix(target.size());
    }

    if (target.empty())
        return std::nullopt;

    auto tail = arguments;
    auto label = target;
    bool hasExplicitLabel = false;
    auto const next = tail.find_first_not_of(kHorizontalWhitespace);
    if (isLink) {
        auto const end = std::min(tail.find(kAtEndlink), tail.find(kBackslashEndlink));
        if (end == std::string_view::npos || tail.substr(0, end).find_first_of(kLineEndings) != std::string_view::npos)
            return std::nullopt;

        auto const explicitLabel = trim(tail.substr(0, end));
        if (!explicitLabel.empty()) {
            label = explicitLabel;
            hasExplicitLabel = true;
        }

        tail.remove_prefix(end + std::string_view(kAtEndlink).size());
    } else if (next != std::string_view::npos && tail[next] == '"') {
        auto const end = tail.find_first_of(kQuoteLineEnd, next + 1);
        if (end != std::string_view::npos && tail[end] == '"') {
            label = tail.substr(next + 1, end - next - 1);
            hasExplicitLabel = true;
            tail.remove_prefix(end + 1);
        }
    }

    return ReferenceSpelling{
        .target = target,
        .label = label,
        .length = static_cast<std::size_t>(tail.data() - text.data()),
        .hasExplicitLabel = hasExplicitLabel,
    };
}

}  // namespace

struct DocCommentParser::Impl {
    Impl(std::string source)
        : source_(std::move(source))
        , grammar_(tree_sitter_doxygen())
    {
        tree_ = parser_.parseString(prepareDocCommentParseText(source_), grammar_);
        root_ = tree_.rootNode();
        constexpr std::size_t kMinimumCommentLength = 5;
        if (root_.namedChildCount() == 0 && source_.size() >= kMinimumCommentLength) {
            // Keep offsets while asking the grammar for prose ranges; the extractor
            // still reads the original comment, including inline commands.
            auto prose = source_;
            for (auto index = 3uz; index + 2 < prose.size(); ++index) {
                auto const character = static_cast<unsigned char>(prose[index]);
                if (std::isalnum(character) == 0 && std::isspace(character) == 0)
                    prose[index] = 'x';
            }

            // A trailing comment can be a brief phrase without a final period.
            auto const last = prose.find_last_not_of(kTRN, prose.size() - 3);
            if (last != std::string::npos && last >= 3)
                prose[last] = '.';

            tree_ = parser_.parseString(prose, grammar_);
            root_ = tree_.rootNode();
        }

        spdlog::debug(kParsedCommentLog, root_.string());
    }

    [[nodiscard]] ts::Node
    root() const
    {
        return root_;
    }

    [[nodiscard]] std::string const&
    source() const
    {
        return source_;
    }

private:
    std::string source_;
    ts::Parser parser_;
    ts::Language grammar_;
    ts::Tree tree_;
    ts::Node root_;
};

DocCommentParser::DocCommentParser(std::string source)
    : impl_(std::make_unique<Impl>(std::move(source)))
{
}

DocCommentParser::~DocCommentParser() = default;

ts::Node
DocCommentParser::root() const
{
    return impl_->root();
}

std::string const&
DocCommentParser::source() const
{
    return impl_->source();
}

struct DocExtractor::Impl {
    Impl(std::string const& source, SourceRange const& comment)
        : parser_(source)
        , comment_(comment)
    {
        if (!source.empty()) {
            root_ = parser_.root();
            spdlog::debug(kDocCommentAstLog, root_.string());
            source_ = parser_.source();
        }
    }

    std::optional<Document>
    extract(std::vector<DocumentationCopy> copies = {}, bool javadocBrief = false, bool warnOnEmpty = true)
    {
        static constexpr auto kDocCommentAt = "doc comment at {}:{}:{}: {}";
        static constexpr auto kMemory = "<memory>";

        if (source_.empty() || (root_.namedChildCount() == 0 && !javadocBrief)) {
            if (!copies.empty())
                return Document{.location = comment_, .copyDirectives = std::move(copies)};

            return std::nullopt;
        }

        Document doc{
            .brief = extractBrief(),
            .description = extractDescription(),
            .examples = extractExamples(),
            .location = comment_,
            .locations = std::move(locations_),
            .briefReferences = std::move(briefReferences_),
            .descriptionReferences = std::move(descriptionReferences_),
            .briefAnchors = std::move(briefAnchors_),
            .descriptionAnchors = std::move(descriptionAnchors_),
            .copyDirectives = std::move(copies),
        };
        doc.codeBlocks = extractCodeBlocks();

        // The tree-sitter-doxygen grammar can stop a description inside a Markdown fence.
        // Complete the unmatched fence from the original comment so Markdown
        // receives its full code body and closing line.
        if (doc.description.has_value()) {
            auto& description = *doc.description;
            auto fenceCount = 0uz;
            for (auto at = description.find(kBacktickFence); at != std::string::npos;
                 at = description.find(kBacktickFence, at + 3))
                ++fenceCount;

            if (fenceCount % 2 == 1) {
                auto const openingAt = description.rfind(kBacktickFence);
                auto const lineEnd = description.find('\n', openingAt);
                auto const opening =
                    std::string_view(description)
                        .substr(openingAt, lineEnd == std::string::npos ? std::string::npos : lineEnd - openingAt);
                auto const sourceOpening = source_.find(opening);
                if (sourceOpening != std::string::npos) {
                    auto const contentStart = source_.find('\n', sourceOpening + opening.size());
                    auto const closing = contentStart == std::string::npos
                        ? std::string::npos
                        : source_.find(kBacktickFence, contentStart + 1);
                    if (closing != std::string::npos) {
                        auto code =
                            util::normalizeContent(source_.substr(contentStart + 1, closing - contentStart - 1));
                        code.erase(code.find_last_not_of(kTRN) + 1);
                        description.replace(openingAt, std::string::npos, std::format("{}\n{}\n```", opening, code));
                    }
                }
            }
        }

        extractTags(doc);
        if ((javadocBrief && (!doc.brief.has_value() || hasImplicitBrief_))
            || (!doc.brief.has_value() && !doc.description.has_value()))
            extractJavadocProse(doc);

        if (hasImplicitBrief_
            && doc.brief.has_value()
            && doc.locations.brief.has_value()
            && std::ranges::any_of(doc.copyDirectives, [&](DocumentationCopy const& directive) {
                   return directive.kind != DocumentationCopyKind::Details
                       && directive.location.start.byte < doc.locations.brief->start.byte;
               })) {
            // Prose after a copied brief extends the details.
            auto const prefixLength = doc.brief->size() + 2;
            for (auto& reference : doc.descriptionReferences)
                reference.offset += prefixLength;

            doc.briefReferences.append_range(doc.descriptionReferences);
            doc.briefAnchors.append_range(doc.descriptionAnchors | std::views::transform([&](AuthoredAnchor anchor) {
                                              anchor.offset += prefixLength;
                                              return anchor;
                                          }));

            doc.descriptionAnchors = std::move(doc.briefAnchors);
            doc.briefAnchors.clear();
            doc.descriptionReferences = std::move(doc.briefReferences);
            doc.briefReferences.clear();
            if (doc.description.has_value()) {
                doc.description = std::format("{}\n\n{}", *doc.brief, *doc.description);
            } else {
                doc.description = std::move(doc.brief);
            }

            if (doc.locations.description.has_value()) {
                doc.locations.description->start = doc.locations.brief->start;
            } else {
                doc.locations.description = doc.locations.brief;
            }

            doc.brief.reset();
            doc.locations.brief.reset();
        }

        if (doc.brief.has_value())
            rewriteProseCommands(*doc.brief);

        if (doc.description.has_value())
            rewriteProseCommands(*doc.description);

        if (!doc.brief.has_value()
            && !doc.description.has_value()
            && doc.params.empty()
            && doc.templateParams.empty()
            && doc.tags.empty()
            && doc.examples.empty()
            && doc.codeBlocks.empty()
            && doc.seeAlso.empty()
            && doc.briefAnchors.empty()
            && doc.descriptionAnchors.empty()
            && doc.images.empty()
            && doc.includedCode.empty()
            && doc.copyDirectives.empty()) {
            auto const commands = readDocumentationCommands(source_);
            auto const reason = commands.empty()
                ? "empty or unrecognized comment content"
                : std::format("no supported content; first command is @{}", commands.front().name);
            auto const isGroupMetadata = !commands.empty()
                && (commands.front().name == "internal"
                    || commands.front().name == "defgroup"
                    || commands.front().name == "addtogroup"
                    || commands.front().name == "weakgroup"
                    || commands.front().name == "ingroup"
                    || commands.front().name == "name"
                    || commands.front().name == "nosubgrouping");
            if (warnOnEmpty && !isGroupMetadata) {
                core::warn(
                    std::format(
                        kDocCommentAt,
                        comment_.file.empty() ? kMemory : comment_.file.string(),
                        comment_.start.line,
                        comment_.start.column,
                        reason
                    )
                );
            }
        }

        return doc;
    }

    [[nodiscard]] AuthoredPage
    extractPage(
        DocumentationCommand const& directive,
        std::vector<DocumentationCommand> const& commands,
        std::string_view scope
    ) const
    {
        static constexpr auto kIndex = "index";
        static constexpr auto kMainPage = "Main page";
        static constexpr auto kNotitle = "notitle";
        static constexpr auto kInvalidAuthoredPageID = "Invalid authored page ID";

        auto const& header = directive.start;
        auto const command = directive.name;
        auto const isMainPage = command == "mainpage";
        auto const arguments = trim(header.text.substr(command.size() + 1));
        auto const [id, title] = isMainPage ? std::pair{std::string_view(kIndex), arguments} : splitSubject(arguments);
        auto pageTitle = title;
        if (pageTitle.empty()) {
            pageTitle = isMainPage ? kMainPage : id;
        }

        auto page = AuthoredPage{
            .id = std::string(id),
            .title = std::string(pageTitle),
            .isMainPage = isMainPage,
            .scope = std::string(scope),
            .location = referenceRange(header.byte, header.byte + header.text.size()),
            .doc = {.location = comment_},
        };
        if (isMainPage && title == kNotitle)
            page.title.clear();

        if (id.empty() || id.find_first_not_of(kIdentifierCharacters) != std::string_view::npos) {
            page.diagnostic = kInvalidAuthoredPageID;
        }

        auto const lineEnd = source_.find('\n', header.byte);
        auto const bodyEnd = source_.ends_with(kBlockCommentClose) ? source_.size() - 2 : source_.size();
        if (lineEnd == std::string::npos || lineEnd >= bodyEnd)
            return page;

        auto const rawStart = lineEnd + 1;
        auto const raw = std::string_view(source_).substr(rawStart, bodyEnd - rawStart);
        auto body = util::normalizeContent(std::string(raw));
        auto const prose = trim(body);
        if (!prose.empty()) {
            auto const leading = static_cast<std::size_t>(prose.data() - body.data());
            extractPageMarkup(page, commands, header.row + 1, body);
            extractInlineReferences(body, rawStart, raw, page.doc.descriptionReferences, &page.anchors);
            std::ranges::sort(page.anchors, {}, &AuthoredAnchor::offset);
            for (auto& anchor : page.anchors)
                anchor.offset -= leading;

            for (auto& image : page.doc.images) {
                if (image.offset.has_value())
                    *image.offset -= leading;
            }

            for (auto& include : page.doc.includedCode) {
                if (include.offset.has_value())
                    *include.offset -= leading;
            }

            for (auto& reference : page.doc.descriptionReferences)
                reference.offset -= leading;

            std::erase_if(page.doc.descriptionReferences, [&](DocumentationReference const& reference) {
                auto const next = std::ranges::upper_bound(page.anchors, reference.offset, {}, &AuthoredAnchor::offset);
                if (next != page.anchors.begin()
                    && reference.offset < std::prev(next)->offset + std::prev(next)->length)
                    return true;

                auto const nextImage = std::ranges::upper_bound(
                    page.doc.images, reference.offset, {}, [](auto const& image) { return *image.offset; }
                );
                if (nextImage != page.doc.images.begin()
                    && reference.offset < *std::prev(nextImage)->offset + std::prev(nextImage)->length)
                    return true;

                auto const nextInclude = std::ranges::upper_bound(
                    page.doc.includedCode, reference.offset, {}, [](auto const& include) { return *include.offset; }
                );

                return nextInclude != page.doc.includedCode.begin()
                    && reference.offset < *std::prev(nextInclude)->offset + std::prev(nextInclude)->length;
            });
            page.doc.description = std::string(prose);
            rewriteProseCommands(*page.doc.description);
            page.doc.locations.description = referenceRange(rawStart, bodyEnd);
        }

        return page;
    }

private:
    // Scan the physical lines to keep the opening paragraph boundary even when the grammar
    // finds its first period in a later paragraph or cannot recognize a brief at all.
    void
    extractJavadocProse(Document& doc)
    {
        std::optional<std::size_t> briefStart;
        std::optional<std::size_t> detailStart;
        auto briefEnd = 0uz;
        auto textEnd = 0uz;
        auto ticks = 0uz;
        bool briefFinished = false;
        bool explicitDetails = false;
        auto offset = 0uz;
        for (auto row = 0uz; offset < source_.size(); ++row) {
            auto line = readDocumentationLine(source_, offset, row);
            if (line.text.empty()) {
                briefFinished |= briefStart.has_value();
                continue;
            }

            auto const command = documentationCommandName(line.text);
            if (command == kDetails && briefStart.has_value() && !detailStart.has_value() && !explicitDetails) {
                explicitDetails = true;
                briefFinished = true;
                auto const text = trim(line.text.substr(command.size() + 1));
                if (text.empty())
                    continue;

                line.byte += static_cast<std::size_t>(text.data() - line.text.data());
                line.text = text;
            } else if (
                (!command.empty() && command != kRef && command != kLink)
                || line.text.starts_with(kBacktickFence)
                || line.text.starts_with(kTildeFence)
            ) {
                break;
            }

            textEnd = line.byte + line.text.size();
            if (briefFinished) {
                if (!detailStart.has_value())
                    detailStart = line.byte;

                continue;
            }

            if (!briefStart.has_value())
                briefStart = line.byte;

            briefEnd = textEnd;
            if (auto end = firstSentenceEnd(line.text, ticks); end.has_value()) {
                briefEnd = line.byte + *end;
                briefFinished = true;
                if (auto const remainder = line.text.find_first_not_of(kWhitespace, *end);
                    remainder != std::string_view::npos)
                    detailStart = line.byte + remainder;
            }
        }

        if (!briefStart.has_value()
            || (doc.locations.brief.has_value()
                && doc.locations.brief->start.byte == comment_.start.byte + *briefStart
                && doc.locations.brief->end.byte == comment_.start.byte + briefEnd))
            return;

        auto const extractProse =
            [&](std::size_t start, std::size_t end, auto& location, auto& references, auto& anchors) {
                auto const raw = std::string_view(source_).substr(start, end - start);
                auto text = util::normalizeContent(std::string(raw));
                location = referenceRange(start, end);
                references.clear();
                anchors.clear();
                extractInlineReferences(text, start, raw, references, &anchors);

                return text;
            };
        doc.brief = extractProse(*briefStart, briefEnd, doc.locations.brief, doc.briefReferences, doc.briefAnchors);
        hasImplicitBrief_ = true;
        if (detailStart.has_value()) {
            doc.description = extractProse(
                *detailStart, textEnd, doc.locations.description, doc.descriptionReferences, doc.descriptionAnchors
            );
        } else {
            doc.description.reset();
            doc.locations.description.reset();
            doc.descriptionReferences.clear();
        }
    }

    static std::optional<std::size_t>
    firstSentenceEnd(std::string_view line, std::size_t& ticks)
    {
        for (auto index = 0uz; index < line.size(); ++index) {
            auto const ch = line[index];
            if (ch == '`') {
                auto const next = line.find_first_not_of('`', index);
                auto const end = next == std::string_view::npos ? line.size() : next;
                auto const run = end - index;
                if (ticks == run) {
                    ticks = 0;
                } else if (ticks == 0) {
                    ticks = run;
                }

                index = end - 1;
            } else if (ticks == 0 && (ch == '@' || ch == '\\')) {
                auto const command = documentationCommandName(line.substr(index));
                if (command == kRef || command == kLink) {
                    auto const arguments = line.substr(index + command.size() + 1);
                    if (auto reference = readReference(arguments, command == kLink); reference.has_value())
                        index += command.size() + reference->length;
                }
            } else if (
                ticks == 0
                && (ch == '.' || ch == '?' || ch == '!')
                && (index + 1 == line.size() || std::string_view(kWhitespace).contains(line[index + 1]))
            ) {
                return index + 1;
            }
        }

        return std::nullopt;
    }

    void
    extractPageMarkup(
        AuthoredPage& page,
        std::vector<DocumentationCommand> const& commands,
        std::size_t row,
        std::string_view body
    ) const
    {
        static constexpr auto kSection = "section";
        static constexpr auto kSubsection = "subsection";
        static constexpr auto kSubsubsection = "subsubsection";
        static constexpr auto kParagraph = "paragraph";
        static constexpr auto kSubparagraph = "subparagraph";

        auto const levelOf = [](std::string_view name) -> std::optional<unsigned> {
            if (name == kSection)
                return 1;

            if (name == kSubsection)
                return 2;

            if (name == kSubsubsection)
                return 3;

            if (name == kParagraph)
                return 4;

            if (name == kSubparagraph) {
                constexpr unsigned kSubparagraphLevel = 5;
                return kSubparagraphLevel;
            }

            return std::nullopt;
        };
        auto lineStart = 0uz;
        for (auto const& command : commands) {
            auto const level = levelOf(command.name);
            auto const isInclude = command.name == "snippet" || command.name == "include";
            if ((!level.has_value() && command.name != kImage && !isInclude) || command.start.row < row)
                continue;

            while (row < command.start.row) {
                auto const end = body.find('\n', lineStart);
                if (end == std::string_view::npos)
                    return;

                lineStart = end + 1;
                ++row;
            }

            auto const line = body.substr(lineStart, body.find('\n', lineStart) - lineStart);
            auto const column = line.find(command.start.text);
            if (column == std::string_view::npos)
                continue;

            auto const length = command.start.text.size();
            auto const location = referenceRange(command.start.byte, command.start.byte + length);
            auto const arguments = trim(command.start.text.substr(command.name.size() + 1));
            if (command.name == kImage) {
                auto image = readImageCommand(arguments, location);
                image.offset = lineStart + column;
                image.length = length;
                page.doc.images.push_back(std::move(image));
                continue;
            }

            if (isInclude) {
                auto include = readCodeInclude(command.name, arguments, location);
                include.offset = lineStart + column;
                include.length = length;
                page.doc.includedCode.push_back(std::move(include));
                continue;
            }

            if (!level.has_value())
                continue;

            auto const [id, title] = splitSubject(arguments);
            page.anchors.push_back({
                .id = std::string(id),
                .title = std::string(title),
                .level = *level,
                .location = location,
                .offset = lineStart + column,
                .length = length,
            });
        }
    }

    [[nodiscard]] SourcePosition
    hostPosition(std::size_t byte, std::size_t row, std::size_t column) const
    {
        if (byte >= comment_.end.byte - comment_.start.byte)
            return comment_.end;

        return {
            .byte = comment_.start.byte + byte,
            .line = comment_.start.line + row,
            .column = (row == 0 ? comment_.start.column : 1) + column,
        };
    }

    [[nodiscard]] SourceRange
    hostRange(ts::Node const& node) const
    {
        auto const start = node.startPoint();
        auto const end = node.endPoint();

        return {
            .file = comment_.file,
            .start = hostPosition(node.startByte(), start.row, start.column),
            .end = hostPosition(node.endByte(), end.row, end.column),
        };
    }

    [[nodiscard]] SourceRange
    hostRange(DocumentationCommand const& command) const
    {
        auto const& start = command.start;
        auto const& end = command.end;

        return {
            .file = comment_.file,
            .start = hostPosition(start.byte, start.row, start.column),
            .end = hostPosition(end.byte + end.text.size(), end.row, end.column + end.text.size()),
        };
    }

    [[nodiscard]] SourceRange
    referenceRange(std::size_t start, std::size_t end) const
    {
        auto const at = [&](std::size_t byte) {
            auto const prefix = std::string_view(source_).substr(0, byte);
            auto const previousLine = prefix.rfind('\n');
            auto const column = previousLine == std::string_view::npos ? byte : byte - previousLine - 1;

            return hostPosition(byte, static_cast<std::size_t>(std::ranges::count(prefix, '\n')), column);
        };

        return {.file = comment_.file, .start = at(start), .end = at(end)};
    }

    void
    extractInlineReferences(
        std::string_view text,
        std::size_t rawStart,
        std::string_view raw,
        std::vector<DocumentationReference>& references,
        std::vector<AuthoredAnchor>* anchors = nullptr
    ) const
    {
        static constexpr auto kEscapedBacktickCommand = "@\\`";
        static constexpr auto kTNR = " \t\n\r{";
        static constexpr auto kLinkWithSpace = "link ";
        static constexpr auto kLinkT = "link\t";
        static constexpr auto kBoldWithSpace = "b ";
        static constexpr auto kBT = "b\t";
        static constexpr auto kSubpage = "subpage ";
        static constexpr auto kSubpageT = "subpage\t";
        static constexpr auto kRefWithSpace = "ref ";
        static constexpr auto kRefT = "ref\t";
        static constexpr auto kMarkdownLinkOpen = "](";
        static constexpr auto kNR = "]\n\r";
        static constexpr auto kMarkdownAnchorOpen = "](#";

        auto cursor = 0uz;
        auto rawLineStart = 0uz;
        auto textLineStart = 0uz;
        auto codeTicks = 0uz;
        std::string_view endBlock;
        for (auto marker = text.find_first_of(kEscapedBacktickCommand); marker != std::string_view::npos;
             marker = text.find_first_of(kEscapedBacktickCommand, cursor)) {
            cursor = marker + 1;
            auto const command = text.substr(cursor);
            auto const word = command.substr(0, command.find_first_of(kTNR));
            if (!endBlock.empty()) {
                if (word == endBlock)
                    endBlock = {};

                continue;
            }

            if (text[marker] == '`') {
                auto const end = text.find_first_not_of('`', marker);
                cursor = end == std::string_view::npos ? text.size() : end;
                auto const ticks = cursor - marker;
                if (codeTicks == ticks) {
                    codeTicks = 0;
                } else if (codeTicks == 0) {
                    codeTicks = ticks;
                }

                continue;
            }

            if (codeTicks > 0)
                continue;

            if (cursor < text.size() && (text[cursor] == '@' || text[cursor] == '\\')) {
                ++cursor;
                continue;
            }

            if ((anchors != nullptr) && (word == kCode || word == kVerbatim)) {
                endBlock = word == kCode ? kEndcode : kEndverbatim;
                continue;
            }

            auto const isLink = command.starts_with(kLinkWithSpace) || command.starts_with(kLinkT);
            auto const isCode = (word == "c" || word == "p")
                && (command.starts_with(std::format("{} ", word)) || command.starts_with(std::format("{}\t", word)));
            auto const isBold = word == "b" && (command.starts_with(kBoldWithSpace) || command.starts_with(kBT));
            auto const isEmphasis = (word == "a" || word == "e" || word == "em")
                && (command.starts_with(std::format("{} ", word)) || command.starts_with(std::format("{}\t", word)));
            auto const isSubpage =
                (anchors != nullptr) && (command.starts_with(kSubpage) || command.starts_with(kSubpageT));
            auto const isAnchor = (anchors != nullptr) && word == "anchor";
            if (!isLink
                && !isSubpage
                && !isAnchor
                && !isCode
                && !isBold
                && !isEmphasis
                && !command.starts_with(kRefWithSpace)
                && !command.starts_with(kRefT))
                continue;

            auto commandSize = 3uz;
            if (isCode || isBold || isEmphasis) {
                commandSize = word.size();
            } else if (isAnchor) {
                constexpr std::size_t kAnchorCommandLength = 6;
                commandSize = kAnchorCommandLength;
            } else if (isSubpage) {
                constexpr std::size_t kSubpageCommandLength = 7;
                commandSize = kSubpageCommandLength;
            } else if (isLink) {
                commandSize = 4uz;
            }

            auto const arguments = command.substr(commandSize);
            std::optional<ReferenceSpelling> reference;
            if (isAnchor) {
                auto const id = arguments.substr(0, arguments.find('\n'));
                auto const target = splitSubject(trim(id)).first;
                auto const length =
                    target.empty() ? 0uz : static_cast<std::size_t>(target.data() - arguments.data()) + target.size();
                reference = ReferenceSpelling{
                    .target = target,
                    .label = {},
                    .length = length,
                    .hasExplicitLabel = false,
                };
            } else {
                reference = readReference(arguments, isLink);
            }

            if (not reference.has_value())
                continue;

            cursor += commandSize + reference->length;
            auto markupStart = marker;
            if (word == kRef
                && marker >= 2
                && text.substr(marker - 2, 2) == kMarkdownLinkOpen
                && cursor < text.size()
                && text[cursor] == ')') {
                auto const open = text.rfind('[', marker - 2);
                if (open != std::string_view::npos
                    && (open == 0 || text[open - 1] != '!')
                    && text.substr(open + 1, marker - open - 3).find_first_of(kNR) == std::string_view::npos) {
                    reference->label = text.substr(open + 1, marker - open - 3);
                    reference->hasExplicitLabel = true;
                    markupStart = open;
                    ++cursor;
                }
            }

            auto const spelling = text.substr(markupStart, cursor - markupStart);
            auto lineEnd = text.find('\n', textLineStart);
            while (lineEnd != std::string_view::npos && lineEnd < marker) {
                textLineStart = lineEnd + 1;
                rawLineStart = raw.find('\n', rawLineStart) + 1;
                lineEnd = text.find('\n', textLineStart);
            }

            auto const textLine = text.substr(textLineStart, lineEnd - textLineStart);
            auto const rawLine = raw.substr(rawLineStart, raw.find('\n', rawLineStart) - rawLineStart);
            if (!rawLine.ends_with(textLine))
                continue;

            auto const start = rawLineStart + rawLine.size() - textLine.size() + markupStart - textLineStart;
            auto const location = referenceRange(rawStart + start, rawStart + start + spelling.size());
            if (isAnchor) {
                anchors->push_back({
                    .id = std::string(reference->target),
                    .location = location,
                    .offset = marker,
                    .length = spelling.size(),
                });
                continue;
            }

            references.push_back({
                .target = std::string(reference->target),
                .label = std::string(reference->label),
                .location = location,
                .offset = markupStart,
                .length = spelling.size(),
                .hasExplicitLabel = reference->hasExplicitLabel,
                .isSubpage = isSubpage,
                .isCode = isCode,
                .isBold = isBold,
                .isEmphasis = isEmphasis,
            });
        }

        for (auto close = text.find(kMarkdownAnchorOpen); close != std::string_view::npos;
             close = text.find(kMarkdownAnchorOpen, close + 3)) {
            auto const open = text.rfind('[', close);
            auto const end = text.find(')', close + 3);
            if (open == std::string_view::npos
                || end == std::string_view::npos
                || (open > 0 && text[open - 1] == '!')
                || text.substr(open, end - open).contains('\n')
                || std::ranges::count(text.substr(0, open), '`') % 2 != 0
                || text.substr(open + 1, close - open - 1).contains(']'))
                continue;

            auto const target = text.substr(close + 3, end - close - 3);
            if (target.empty() || target.find_first_of(kTrimWhitespace) != std::string_view::npos)
                continue;

            auto lineStart = 0uz;
            auto rawStartOfLine = 0uz;
            for (auto newline = text.find('\n', lineStart); newline != std::string_view::npos && newline < open;
                 newline = text.find('\n', lineStart)) {
                lineStart = newline + 1;
                rawStartOfLine = raw.find('\n', rawStartOfLine) + 1;
            }

            auto const line = text.substr(lineStart, text.find('\n', lineStart) - lineStart);
            auto const rawLine = raw.substr(rawStartOfLine, raw.find('\n', rawStartOfLine) - rawStartOfLine);
            if (!rawLine.ends_with(line))
                continue;

            auto const start = rawStartOfLine + rawLine.size() - line.size() + open - lineStart;
            references.push_back({
                .target = std::string(target),
                .label = std::string(text.substr(open + 1, close - open - 1)),
                .location = referenceRange(rawStart + start, rawStart + start + end - open + 1),
                .offset = open,
                .length = end - open + 1,
                .hasExplicitLabel = true,
            });
        }

        std::ranges::sort(references, {}, &DocumentationReference::offset);
    }

    /**
     * The end of the comment's text: before the closing delimiter and any asterisks that run into it.
     */
    [[nodiscard]] std::size_t
    contentEnd() const
    {
        auto end = source_.ends_with(kBlockCommentClose) ? source_.size() - 2 : source_.size();
        while (end > 0 && source_[end - 1] == '*')
            --end;

        return end;
    }

    /**
     * The text from @p start to @p end, cut at the comment's closing delimiter, without trailing whitespace.
     */
    [[nodiscard]] std::string_view
    clippedText(std::size_t start, std::size_t end) const
    {
        auto const stop = std::min(end, contentEnd());
        if (start >= stop)
            return {};

        auto const text = std::string_view(source_).substr(start, stop - start);
        auto const last = text.find_last_not_of(kWhitespace);

        return last == std::string_view::npos ? std::string_view{} : text.substr(0, last + 1);
    }

    [[nodiscard]] std::optional<CapturedText>
    readCapture(ts::Node const& node, bool trimProse) const
    {
        auto const nodeStart = node.startByte();
        auto raw = clippedText(nodeStart, node.endByte());
        if (raw.empty())
            return std::nullopt;

        if (trimProse)
            raw = trim(raw);

        auto text = util::normalizeContent(std::string(raw));
        if (text.empty())
            return std::nullopt;

        return CapturedText{.text = std::move(text), .raw = raw, .node = node};
    }

    /**
     * The end of the last line of the paragraph whose text starts at @p from: Doxygen ends a
     * paragraph at a blank line or at the next command.
     */
    [[nodiscard]] std::size_t
    paragraphEnd(std::size_t from) const
    {
        auto const newline = source_.find('\n', from);
        auto firstLine =
            std::string_view(source_).substr(from, (newline == std::string::npos ? source_.size() : newline) - from);
        if (newline == std::string::npos && firstLine.ends_with(kBlockCommentClose))
            firstLine.remove_suffix(2);

        auto const last = firstLine.find_last_not_of(kWhitespace);
        auto end = last == std::string_view::npos ? from : from + last + 1;
        auto offset = newline == std::string::npos ? source_.size() : newline + 1;
        for (auto row = 0uz; offset < source_.size();) {
            auto const line = readDocumentationLine(source_, offset, row++);
            if (line.text.empty()
                || !documentationCommandName(line.text).empty()
                || line.text.starts_with(kBacktickFence))
                break;

            end = line.byte + line.text.size();
        }

        return end;
    }

    /**
     * The first line of the paragraph holding @p byte; a command line opens a paragraph of its own.
     */
    [[nodiscard]] std::optional<DocumentationLine>
    paragraphOf(std::size_t byte) const
    {
        std::optional<DocumentationLine> first;
        for (auto offset = 0uz, row = 0uz; offset < source_.size();) {
            auto const line = readDocumentationLine(source_, offset, row++);
            if (line.text.empty()) {
                first.reset();
            } else if (!first.has_value() || !documentationCommandName(line.text).empty()) {
                first = line;
            }

            if (byte < offset)
                return first;
        }

        return first;
    }

    /**
     * Where prose resumes after @p from, skipping blank lines; empty if a command or the end comes first.
     */
    [[nodiscard]] std::optional<std::size_t>
    proseAfter(std::size_t from) const
    {
        auto const newline = source_.find('\n', from);
        for (auto offset = newline == std::string::npos ? source_.size() : newline + 1, row = 0uz;
             offset < source_.size();) {
            auto const line = readDocumentationLine(source_, offset, row++);
            if (line.text.empty())
                continue;

            if (!documentationCommandName(line.text).empty() || line.text.starts_with(kBacktickFence))
                return std::nullopt;

            return line.byte;
        }

        return std::nullopt;
    }

    /**
     * The end of the prose starting at @p from, before the first command that is not a code block.
     */
    [[nodiscard]] std::size_t
    proseEnd(std::size_t from) const
    {
        auto end = paragraphEnd(from);
        for (auto next = proseAfter(end); next.has_value(); next = proseAfter(end))
            end = paragraphEnd(*next);

        return end;
    }

    std::optional<std::string>
    recordRange(
        std::size_t start,
        std::size_t end,
        std::optional<SourceRange>& location,
        std::vector<DocumentationReference>& references,
        std::vector<AuthoredAnchor>* anchors
    )
    {
        auto const raw = clippedText(start, end);
        auto text = util::normalizeContent(std::string(raw));
        if (text.empty())
            return std::nullopt;

        location = referenceRange(start, start + raw.size());
        extractInlineReferences(text, start, raw, references, anchors);

        return text;
    }

    std::optional<std::string>
    extractTextCapture(
        ts::Query const& query,
        std::string_view captureName,
        std::optional<SourceRange>& location,
        std::vector<DocumentationReference>& references,
        bool trimProse = false,
        std::vector<AuthoredAnchor>* anchors = nullptr
    )
    {
        auto read = [&](ts::Node const& node) { return readCapture(node, trimProse); };
        auto record = [&](CapturedText captured) {
            auto const start = static_cast<std::size_t>(captured.raw.data() - source_.data());
            location = trimProse ? referenceRange(start, start + captured.raw.size()) : hostRange(captured.node);
            extractInlineReferences(captured.text, start, captured.raw, references, anchors);

            return std::move(captured.text);
        };

        // Only the first match is documentation text; later matches belong to nested blocks.

        return root_
            | ts::views::captures(query, captureName)
            | ranges::first
            | fn::and_then(read)
            | fn::transform(record);
    }

    std::optional<std::string>
    extractBrief()
    {
        auto brief =
            extractTextCapture(briefQuery(), kBriefCapture, locations_.brief, briefReferences_, false, &briefAnchors_);
        if (brief.has_value()) {
            briefEnd_ = (root_ | ts::views::captures(briefQuery(), kBriefCapture) | ranges::first)
                | fn::transform([](ts::Node const& node) { return static_cast<std::size_t>(node.endByte()); });
            return brief;
        }

        brief = extractTextCapture(
            implicitBriefQuery(), kBriefCapture, locations_.brief, briefReferences_, true, &briefAnchors_
        );
        hasImplicitBrief_ = brief.has_value();

        return brief;
    }

    std::vector<Example>
    extractExamples()
    {
        auto const isCpp = [&](auto const& captured) { return std::get<0>(captured).text(source_) == kCppLanguage; };
        auto const toExample = [&](auto const& captured) -> std::optional<std::pair<Example, SourceRange>> {
            auto const content = std::get<1>(captured);
            auto code = util::normalizeContent(content.text(source_));
            if (code.empty())
                return std::nullopt;

            return std::pair{
                Example{std::move(code)},
                hostRange(content.parent().value_or(content)),
            };
        };
        auto const located = root_
            | ts::views::captures(codeBlockQuery(), kLanguageCapture, kCodeCapture)
            | std::views::filter(isCpp)
            | ranges::filterMap(toExample)
            | std::ranges::to<std::vector>();
        locations_.examples.append_range(located | std::views::values);

        return located | std::views::keys | std::ranges::to<std::vector>();
    }

    [[nodiscard]] std::vector<DocumentationCodeBlock>
    extractCodeBlocks() const
    {
        static constexpr auto kAtEndverbatim = "@endverbatim";
        static constexpr auto kBackslashEndverbatim = "\\endverbatim";
        static constexpr auto kAtEndcode = "@endcode";
        static constexpr auto kBackslashEndcode = "\\endcode";
        static constexpr auto kText = "text";
        static constexpr auto kAtCode = "@code";
        static constexpr auto kBackslashCode = "\\code";
        static constexpr auto kAtVerbatim = "@verbatim";
        static constexpr auto kBackslashVerbatim = "\\verbatim";
        static constexpr auto kCppSpelling = "c++";
        static constexpr auto kCxx = "cxx";

        std::vector<DocumentationCodeBlock> blocks;

        // The tree-sitter-doxygen grammar does not expose every code and verbatim block
        // consistently. Read their original lines to retain source ranges.
        auto offset = 0uz;
        auto row = 0uz;
        std::optional<std::size_t> opening;
        bool fenced = false;
        bool verbatim = false;
        auto contentStart = 0uz;
        while (offset < source_.size()) {
            auto const line = readDocumentationLine(source_, offset, row++);
            auto const text = trim(line.text);
            if (opening.has_value()) {
                if ((fenced && text == kBacktickFence)
                    || (verbatim && (text == kAtEndverbatim || text == kBackslashEndverbatim))
                    || (!fenced && !verbatim && (text == kAtEndcode || text == kBackslashEndcode))) {
                    auto const closingLineStart = line.byte - line.column;
                    auto code = util::normalizeContent(source_.substr(contentStart, closingLineStart - contentStart));
                    code.erase(code.find_last_not_of(kTRN) + 1);
                    if (!code.empty()) {
                        blocks.push_back({
                            .code = std::move(code),
                            .language = verbatim ? kText : kCppLanguage,
                            .location = referenceRange(*opening, line.byte + text.size()),
                        });
                    }

                    opening.reset();
                }

                continue;
            }

            constexpr std::size_t kCodeCommandLength = 5;
            constexpr std::size_t kVerbatimCommandLength = 9;
            auto const codeCommand = (text.starts_with(kAtCode) || text.starts_with(kBackslashCode))
                && (text.size() == kCodeCommandLength
                    || text[kCodeCommandLength] == '{'
                    || text[kCodeCommandLength] == ' '
                    || text[kCodeCommandLength] == '\t');
            auto const verbatimCommand = (text.starts_with(kAtVerbatim) || text.starts_with(kBackslashVerbatim))
                && (text.size() == kVerbatimCommandLength
                    || text[kVerbatimCommandLength] == ' '
                    || text[kVerbatimCommandLength] == '\t');
            if (codeCommand || verbatimCommand) {
                auto commandEnd = verbatimCommand ? kVerbatimCommandLength : kCodeCommandLength;
                if (codeCommand && text.size() > kCodeCommandLength && text[kCodeCommandLength] == '{') {
                    auto const brace = text.find('}', kCodeCommandLength + 1);
                    if (brace == std::string_view::npos)
                        continue;

                    commandEnd = brace + 1;
                }

                auto const closing = verbatimCommand ? std::string_view(kEndverbatim) : std::string_view(kEndcode);
                auto closeAt = text.find(std::format("@{}", closing), commandEnd);
                if (closeAt == std::string_view::npos)
                    closeAt = text.find(std::format("\\{}", closing), commandEnd);

                if (closeAt != std::string_view::npos) {
                    auto code = std::string(trim(text.substr(commandEnd, closeAt - commandEnd)));
                    if (!code.empty()) {
                        blocks.push_back({
                            .code = std::move(code),
                            .language = verbatimCommand ? kText : kCppLanguage,
                            .location = referenceRange(line.byte, line.byte + closeAt + closing.size() + 1),
                        });
                    }

                    continue;
                }

                opening = line.byte;
                contentStart = offset;
                fenced = false;
                verbatim = verbatimCommand;
                continue;
            }

            if (!text.starts_with(kBacktickFence))
                continue;

            auto const language = trim(text.substr(3));
            auto const end = language.find_first_of(kHorizontalWhitespace);
            auto const name = language.substr(0, end);
            if (name == kCppLanguage || name == kCppSpelling || name == kCxx) {
                opening = line.byte;
                contentStart = offset;
                fenced = true;
                verbatim = false;
            }
        }

        std::ranges::sort(blocks, {}, [](DocumentationCodeBlock const& block) { return block.location.start.byte; });

        return blocks;
    }

    void
    extractTags(Document& doc) const
    {
        static constexpr auto kReturn = "Return";
        static constexpr auto kReturns = "Returns";
        static constexpr auto kReturnCommand = "return";
        static constexpr auto kCallgraph = "callgraph";
        static constexpr auto kInclude = "include";
        static constexpr auto kSee = "see";
        static constexpr auto kSa = "sa";
        static constexpr auto kBackslashAWithSpace = "\\a ";
        static constexpr auto kAtAWithSpace = "@a ";
        static constexpr auto kParam = "param";
        static constexpr auto kTparam = "tparam";
        static constexpr auto kReturnsCommand = "returns";
        static constexpr auto kResult = "result";
        static constexpr auto kThrow = "throw";
        static constexpr auto kException = "exception";
        static constexpr auto kThrows = "throws";
        static constexpr auto kRetval = "retval";
        static constexpr auto kPre = "pre";
        static constexpr auto kPost = "post";
        static constexpr auto kInvariant = "invariant";
        static constexpr auto kNote = "note";
        static constexpr auto kWarning = "warning";
        static constexpr auto kAttention = "attention";
        static constexpr auto kTodo = "todo";
        static constexpr auto kDeprecated = "deprecated";
        static constexpr auto kSince = "since";
        static constexpr auto kVersion = "version";
        static constexpr auto kBug = "bug";
        static constexpr auto kRemark = "remark";
        static constexpr auto kRemarks = "remarks";
        static constexpr auto kAuthor = "author";
        static constexpr auto kAuthors = "authors";
        static constexpr auto kDate = "date";
        static constexpr auto kCopyright = "copyright";
        static constexpr auto kTest = "test";
        static constexpr auto kImportant = "important";
        static constexpr auto kPar = "par";
        static constexpr auto kXrefitem = "xrefitem";
        static constexpr auto kInternal = "internal";

        // Records a tag whose description is a slice of the command's text, keeping reference offsets relative to
        // that slice.
        auto const addTag =
            [&](DocumentationCommand const& command,
                std::string_view kind,
                std::string_view subject,
                std::string_view text,
                std::string_view description) {
                doc.tags.push_back({
                    .kind = std::string(kind),
                    .name = std::string(subject),
                    .description = std::string(description),
                    .location = hostRange(command),
                });
                auto const raw = std::string_view(source_).substr(
                    command.start.byte, command.end.byte + command.end.text.size() - command.start.byte
                );
                std::vector<DocumentationReference> references;
                extractInlineReferences(text, command.start.byte, raw, references);
                auto const shift = static_cast<std::size_t>(description.data() - text.data());
                auto& kept = doc.tagReferences.emplace_back();
                for (auto& reference : references) {
                    if (reference.offset >= shift) {
                        reference.offset -= shift;
                        kept.push_back(std::move(reference));
                    }
                }
            };

        for (auto const& command : readDocumentationCommands(source_)) {
            auto name = command.name;
            if (name == kReturn || name == kReturns)
                name = kReturnCommand;

            if (name == kInternal) {
                doc.isInternal = true;
                continue;
            }

            auto text = trim(command.text);

            if (name == kCallgraph) {
                doc.tags.push_back({.kind = kCallgraph, .location = hostRange(command)});
                doc.tagReferences.emplace_back();
                continue;
            }

            if (name == kImage) {
                auto const& line = command.start;
                doc.images.push_back(readImageCommand(
                    trim(line.text.substr(name.size() + 1)), referenceRange(line.byte, line.byte + line.text.size())
                ));
                continue;
            }

            if (name == kSnippet || name == kInclude) {
                auto const& line = command.start;
                doc.includedCode.push_back(readCodeInclude(
                    name,
                    trim(line.text.substr(name.size() + 1)),
                    referenceRange(line.byte, line.byte + line.text.size())
                ));
                continue;
            }

            if (name == kSee || name == kSa) {
                auto const line = command.start.text;
                auto arguments = trim(line.substr(name.size() + 1));
                while (!arguments.empty()) {
                    if (arguments.starts_with(kBackslashAWithSpace) || arguments.starts_with(kAtAWithSpace))
                        arguments = trim(arguments.substr(3));

                    auto const reference = readReference(arguments, false);
                    if (!reference.has_value())
                        break;

                    auto const start = command.start.byte + static_cast<std::size_t>(arguments.data() - line.data());
                    doc.seeAlso.push_back({
                        .target = std::string(reference->target),
                        .label = std::string(reference->label),
                        .location = referenceRange(start, start + reference->length),
                        .hasExplicitLabel = reference->hasExplicitLabel,
                    });
                    arguments = trim(arguments.substr(reference->length));
                    if (!arguments.starts_with(','))
                        break;

                    arguments = trim(arguments.substr(1));
                }

                continue;
            }

            if (name == kParam || name == kTparam) {
                std::string direction;
                if (name == kParam && text.starts_with('[')) {
                    auto const close = text.find(']');
                    if (close != std::string_view::npos) {
                        direction = text.substr(1, close - 1);
                        std::erase_if(direction, [](char ch) { return ch == ' ' || ch == '\t'; });
                        text = trim(text.substr(close + 1));
                    }
                }

                auto const [parameter, description] = splitSubject(text);
                if (parameter.empty())
                    continue;

                auto& descriptions = name == kParam ? doc.params : doc.templateParams;
                auto& locations = name == kParam ? doc.locations.params : doc.locations.templateParams;
                auto const [entry, inserted] = descriptions.try_emplace(std::string(parameter), description);
                if (inserted) {
                    locations.try_emplace(entry->first, hostRange(command));
                    auto& references = name == kParam ? doc.paramReferences : doc.templateParamReferences;
                    auto const raw = std::string_view(source_).substr(
                        command.start.byte, command.end.byte + command.end.text.size() - command.start.byte
                    );
                    extractInlineReferences(description, command.start.byte, raw, references[entry->first]);
                    if (!direction.empty())
                        doc.parameterDirections.try_emplace(entry->first, std::move(direction));
                }

                continue;
            }

            if (name == kDetails) {
                if (text.empty())
                    continue;

                auto const raw = std::string_view(source_).substr(
                    command.start.byte, command.end.byte + command.end.text.size() - command.start.byte
                );
                std::vector<DocumentationReference> references;
                extractInlineReferences(text, command.start.byte, raw, references);
                auto const prefix = doc.description.has_value() ? doc.description->size() + 2 : 0uz;
                doc.descriptionReferences.append_range(
                    references | std::views::as_rvalue | std::views::transform([&](DocumentationReference reference) {
                        reference.offset += prefix;
                        return reference;
                    })
                );

                doc.description =
                    doc.description.has_value() ? std::format("{}\n\n{}", *doc.description, text) : std::string(text);
                if (not doc.locations.description.has_value())
                    doc.locations.description = hostRange(command);

                continue;
            }

            if (name == kPar) {
                auto const newline = text.find('\n');
                auto const title = trim(text.substr(0, newline));
                auto const body =
                    newline == std::string_view::npos ? text.substr(text.size()) : trim(text.substr(newline + 1));
                addTag(command, kPar, title, text, body);
                continue;
            }

            if (name == kXrefitem) {
                auto const [key, afterKey] = splitSubject(text);
                auto const [heading, afterHeading] = readQuotedArgument(afterKey);
                auto const [list, description] = readQuotedArgument(afterHeading);
                if (key.empty() || heading.empty() || list.empty())
                    continue;

                addTag(command, kXrefitem, heading, text, description);
                continue;
            }

            if (name == kRemarks) {
                name = kRemark;
            } else if (name == kAuthors) {
                name = kAuthor;
            }

            if (name == kRemark
                || name == kAuthor
                || name == kDate
                || name == kCopyright
                || name == kTest
                || name == kImportant) {
                addTag(command, name, {}, text, text);
                continue;
            }

            if (name == kReturnsCommand || name == kResult) {
                name = kReturnCommand;
            } else if (name == kThrow || name == kException) {
                name = kThrows;
            }

            std::string_view subject;
            if (name == kRetval || name == kThrows) {
                auto const [value, description] = splitSubject(text);
                subject = value;
                text = description;
            } else if (
                name != kReturnCommand
                && name != kPre
                && name != kPost
                && name != kInvariant
                && name != kNote
                && name != kWarning
                && name != kAttention
                && name != kTodo
                && name != kDeprecated
                && name != kSince
                && name != kVersion
                && name != kBug
            ) {
                continue;
            }

            doc.tags.push_back({
                .kind = std::string(name),
                .name = std::string(subject),
                .description = std::string(text),
                .location = hostRange(command),
            });
            doc.tagReferences.emplace_back();
            auto const raw = std::string_view(source_).substr(
                command.start.byte, command.end.byte + command.end.text.size() - command.start.byte
            );
            extractInlineReferences(text, command.start.byte, raw, doc.tagReferences.back());
        }
    }

    std::optional<std::string>
    extractDescription()
    {
        static constexpr auto kShort = "short";

        // The grammar loses the details after a brief continued on an indented line; they are
        // the prose that follows the brief, up to the first command.
        if (briefEnd_.has_value()
            && !(root_ | ts::views::captures(descriptionQuery(), kDescriptionCapture) | ranges::first).has_value()) {
            auto const start = proseAfter(*briefEnd_);
            if (!start.has_value())
                return std::nullopt;

            return recordRange(
                *start, proseEnd(*start), locations_.description, descriptionReferences_, &descriptionAnchors_
            );
        }

        // The grammar can also start the details late, inside the paragraph after the brief or on
        // the continuation of a command's paragraph, and end them early, losing the lines after a
        // `*` that opens a word such as `*this`. The details are the prose after the brief, up to
        // the first command or code block.

        if (auto const node = root_ | ts::views::captures(descriptionQuery(), kDescriptionCapture) | ranges::first;
            node.has_value() && !hasImplicitBrief_) {
            auto start = std::optional<std::size_t>{node->startByte()};
            if (auto const paragraph = paragraphOf(node->startByte());
                paragraph.has_value() && paragraph->byte < node->startByte()) {
                auto const command = documentationCommandName(paragraph->text);
                if (!command.empty() && command != kBrief && command != kShort)
                    start = proseAfter(paragraphEnd(paragraph->byte));
            }

            if (briefEnd_.has_value()) {
                if (auto const afterBrief = proseAfter(*briefEnd_);
                    afterBrief.has_value() && (!start.has_value() || *afterBrief < *start))
                    start = afterBrief;
            }

            if (!start.has_value())
                return std::nullopt;

            auto const end =
                *start > node->endByte() ? proseEnd(*start) : std::max(proseEnd(*start), std::size_t{node->endByte()});
            if (*start != node->startByte() || end != node->endByte()) {
                return recordRange(*start, end, locations_.description, descriptionReferences_, &descriptionAnchors_);
            }
        }

        auto const description = extractTextCapture(
            descriptionQuery(),
            kDescriptionCapture,
            locations_.description,
            descriptionReferences_,
            hasImplicitBrief_,
            &descriptionAnchors_
        );
        spdlog::debug(kFullDescriptionLog, description.value_or(kMissingDescription));

        return description;
    }

    DocCommentParser parser_;
    ts::Node root_;
    std::string source_;
    SourceRange const& comment_;
    DocumentLocations locations_;
    std::vector<DocumentationReference> briefReferences_;
    std::vector<DocumentationReference> descriptionReferences_;
    std::vector<AuthoredAnchor> briefAnchors_;
    std::vector<AuthoredAnchor> descriptionAnchors_;
    bool hasImplicitBrief_{};
    std::optional<std::size_t> briefEnd_;
};

DocExtractor::DocExtractor(std::string const& source, SourceRange const& comment)
    : impl_(std::make_unique<Impl>(source, comment))
{
}

DocExtractor::~DocExtractor() = default;

std::optional<Document>
DocExtractor::extract(std::vector<DocumentationCopy> copies, bool javadocBrief, bool warnOnEmpty)
{
    return impl_->extract(std::move(copies), javadocBrief, warnOnEmpty);
}

AuthoredPage
DocExtractor::extractPage(
    DocumentationCommand const& directive,
    std::vector<DocumentationCommand> const& commands,
    std::string_view scope
) const
{
    return impl_->extractPage(directive, commands, scope);
}

namespace {

// Convert comment delimiters without changing any existing byte positions.
std::string
normalizeDocComment(std::string_view source)
{
    static constexpr auto kCommentLinePrefix = " * ";
    static constexpr auto kN = "\n*/";
    static constexpr auto kDoxygenBangBlockOpen = "/*!";

    std::string normalized(source);
    if (isLineDocComment(source)) {
        normalized.replace(0, 3, kDoxygenBlockOpen);
        if (isTrailingDocComment(source))
            normalized[3] = ' ';

        for (auto newline = source.find('\n'); newline != std::string_view::npos;
             newline = source.find('\n', newline + 1)) {
            auto const start = source.find_first_not_of(kHorizontalWhitespace, newline + 1);
            if (start != std::string_view::npos && isLineDocComment(source.substr(start))) {
                normalized.replace(start, 3, kCommentLinePrefix);
                if (isTrailingDocComment(source.substr(start)))
                    normalized[start + 3] = ' ';
            }
        }

        normalized += kN;
    } else if (source.starts_with(kDoxygenBangBlockOpen)) {
        normalized[2] = '*';
    }

    if (isTrailingDocComment(source))
        normalized[3] = ' ';

    return normalized;
}

std::optional<Document>
extractWithCopies(std::string normalized, SourceRange const& comment, bool javadocBrief, bool warnOnEmpty = true)
{
    static constexpr auto kCopydoc = "copydoc";
    static constexpr auto kCopybrief = "copybrief";
    static constexpr auto kCopydetails = "copydetails";
    static constexpr auto kCopy = "@copy";
    static constexpr auto kBackslashCopy = "\\copy";

    auto const kindOf = [](std::string_view name) -> std::optional<DocumentationCopyKind> {
        if (name == kCopydoc)
            return DocumentationCopyKind::All;

        if (name == kCopybrief)
            return DocumentationCopyKind::Brief;

        if (name == kCopydetails)
            return DocumentationCopyKind::Details;

        return std::nullopt;
    };
    std::vector<DocumentationCopy> copies;
    if (!normalized.contains(kCopy) && !normalized.contains(kBackslashCopy))
        return DocExtractor(normalized, comment).extract({}, javadocBrief, warnOnEmpty);

    auto masked = normalized;
    for (auto const& command : readDocumentationCommands(normalized)) {
        auto const& line = command.start;
        auto name = command.name;
        auto arguments = line.text.substr(name.size() + 1);
        if (name == kBrief || name == kDetails) {
            auto const nested = trim(arguments);
            if (nested.starts_with('@') || nested.starts_with('\\')) {
                name = splitSubject(nested.substr(1)).first;
                arguments = nested.substr(name.size() + 1);
            }
        }

        auto const kind = kindOf(name);
        if (!kind.has_value())
            continue;

        auto const selector = readReference(arguments, false);
        auto const end = selector.has_value()
            ? static_cast<std::size_t>(arguments.data() - line.text.data()) + selector->length
            : line.text.size();
        auto const position = [&](std::size_t offset) {
            return SourcePosition{
                .byte = comment.start.byte + line.byte + offset,
                .line = comment.start.line + line.row,
                .column = (line.row == 0 ? comment.start.column : 1) + line.column + offset,
            };
        };
        auto const marker = static_cast<std::size_t>(arguments.data() - line.text.data()) - name.size() - 1;
        copies.push_back({
            .kind = *kind,
            .target = selector.has_value() ? std::string(selector->target) : std::string{},
            .location = {.file = comment.file, .start = position(marker), .end = position(end)},
        });
        std::fill_n(masked.data() + line.byte, end, ' ');
    }

    return DocExtractor(masked, comment).extract(std::move(copies), javadocBrief, warnOnEmpty);
}

}  // namespace

bool
isLineDocComment(std::string_view text)
{
    static constexpr auto kDoxygenLineOpen = "///";
    static constexpr auto kFourSlashLineOpen = "////";
    static constexpr auto kDoxygenBangLineOpen = "//!";

    if (text == kDoxygenLineOpen)
        return true;

    if (text.starts_with(kFourSlashLineOpen))
        return false;

    if (text.starts_with(kDoxygenLineOpen) && text.find_first_not_of('/') == std::string_view::npos)
        return false;

    return text.starts_with(kDoxygenLineOpen) || text.starts_with(kDoxygenBangLineOpen);
}

bool
isTrailingDocComment(std::string_view text)
{
    static constexpr auto kDoxygenTrailingBlockOpen = "/**<";
    static constexpr auto kDoxygenTrailingBangBlockOpen = "/*!<";
    static constexpr auto kDoxygenTrailingLineOpen = "///<";
    static constexpr auto kDoxygenTrailingBangLineOpen = "//!<";

    return text.starts_with(kDoxygenTrailingBlockOpen)
        || text.starts_with(kDoxygenTrailingBangBlockOpen)
        || text.starts_with(kDoxygenTrailingLineOpen)
        || text.starts_with(kDoxygenTrailingBangLineOpen);
}

std::optional<Document>
extractDocument(std::string const& source, SourceRange const& comment)
{
    return extractWithCopies(
        normalizeDocComment(source), comment, source.starts_with(kDoxygenBlockOpen) && !isTrailingDocComment(source)
    );
}

std::optional<AuthoredPage>
extractAuthoredPage(std::string const& source, SourceRange const& comment, std::string_view scope)
{
    static constexpr auto kPage = "@page";
    static constexpr auto kBackslashPage = "\\page";
    static constexpr auto kMainpage = "@mainpage";
    static constexpr auto kBackslashMainpage = "\\mainpage";
    static constexpr auto kPageCommand = "page";
    static constexpr auto kMainpageCommand = "mainpage";

    if (!source.contains(kPage)
        && !source.contains(kBackslashPage)
        && !source.contains(kMainpage)
        && !source.contains(kBackslashMainpage))
        return std::nullopt;

    auto const normalized = normalizeDocComment(source);
    auto const commands = readDocumentationCommands(normalized);
    auto const page = std::ranges::find_if(commands, [](auto const& command) {
        return command.name == kPageCommand || command.name == kMainpageCommand;
    });
    if (page == commands.end())
        return std::nullopt;

    return DocExtractor(normalized, comment).extractPage(*page, commands, scope);
}

std::optional<ExplicitDocumentation>
extractExplicitDocumentation(std::string const& source, SourceRange const& comment, std::string scope)
{
    static constexpr auto kConcept = "concept";
    static constexpr auto kFile = "file";
    static constexpr auto kClass = "class";
    static constexpr auto kStruct = "struct";
    static constexpr auto kUnion = "union";
    static constexpr auto kVar = "var";
    static constexpr auto kEnum = "enum";
    static constexpr auto kDef = "def";
    static constexpr auto kFn = "fn";

    auto const kindFor = [](std::string_view command) -> std::optional<DocumentationTarget> {
        if (command == kConcept)
            return DocumentationTarget::Concept;

        if (command == kFile)
            return DocumentationTarget::File;

        if (command == kClass || command == kStruct || command == kUnion)
            return DocumentationTarget::Record;

        if (command == kVar)
            return DocumentationTarget::Variable;

        if (command == kEnum)
            return DocumentationTarget::Enumeration;

        if (command == kDef)
            return DocumentationTarget::Macro;

        if (command == kFn)
            return DocumentationTarget::Function;

        return std::nullopt;
    };
    if (!source.contains('@') && !source.contains('\\'))
        return std::nullopt;

    auto const normalized = normalizeDocComment(source);
    for (auto const& command : readDocumentationCommands(normalized)) {
        auto const kind = kindFor(command.name);
        if (not kind.has_value())
            continue;

        auto target = trim(command.start.text.substr(command.name.size() + 1));
        if (*kind == DocumentationTarget::Concept
            || *kind == DocumentationTarget::Record
            || *kind == DocumentationTarget::Enumeration
            || *kind == DocumentationTarget::Macro)
            target = splitSubject(target).first;

        if (*kind == DocumentationTarget::File && target.size() >= 2 && target.front() == '"' && target.back() == '"')
            target = target.substr(1, target.size() - 2);

        // Keep line and byte offsets intact when removing the structural directive.
        auto masked = normalized;
        std::fill_n(masked.data() + command.start.byte, command.start.text.size(), ' ');
        auto const directiveOnly =
            std::ranges::all_of(masked, [](unsigned char ch) { return std::isspace(ch) || ch == '*' || ch == '/'; });
        return ExplicitDocumentation{
            .kind = *kind,
            .target = std::string(target),
            .scope = std::move(scope),
            .doc = extractWithCopies(
                std::move(masked),
                comment,
                source.starts_with(kDoxygenBlockOpen) && !isTrailingDocComment(source),
                !directiveOnly
            ),
        };
    }

    return std::nullopt;
}

}  // namespace vibe::parse::detail
