#include "render/finding_report.hpp"

#include "render/finding.hpp"
#include "util/file_io.hpp"
#include "util/output.hpp"

#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace vibe::render {
namespace {

/**
 * @brief Names a file relative to the current directory when it is in there.
 */
std::string
shortName(std::filesystem::path const& file, std::filesystem::path const& here)
{
    static constexpr auto kParent = "..";

    auto const relative =
        file.is_absolute() ? file.lexically_normal().lexically_relative(here) : file.lexically_normal();
    auto const isInside = !relative.empty() && *relative.begin() != kParent;

    return (isInside ? relative : file).string();
}

/**
 * @brief Names the files as they are shown, and orders the findings by place and rule.
 */
void
arrange(std::vector<Finding>& findings, std::filesystem::path const& here)
{
    for (auto& finding : findings)
        finding.file = shortName(finding.file, here);

    std::ranges::stable_sort(findings, {}, [](Finding const& finding) {
        return std::tie(finding.file, finding.start, finding.rule);
    });
}

constexpr std::string_view kReset = "\033[0m";
constexpr std::string_view kBold = "\033[1m";
constexpr std::string_view kDim = "\033[2m";
constexpr std::string_view kMarkerColor = "\033[1;92m";

std::string_view
colorOf(Severity severity)
{
    static constexpr std::string_view kError = "\033[1;91m";
    static constexpr std::string_view kWarning = "\033[1;93m";
    static constexpr std::string_view kNote = "\033[1;96m";

    switch (severity) {
        case Severity::Error:
            return kError;
        case Severity::Warning:
            return kWarning;
        case Severity::Note:
            return kNote;
    }

    std::unreachable();
}

std::string
colored(std::string_view text, std::string_view color, TextStyle style)
{
    return style.isColored ? std::format("{}{}{}", color, text, kReset) : std::string(text);
}

std::string
counted(std::size_t count, std::string_view thing)
{
    static constexpr auto kPluralEnding = "s";

    return std::format("{} {}{}", count, thing, count == 1 ? "" : kPluralEnding);
}

std::string
describe(Finding const& finding, TextStyle style)
{
    auto const column =
        finding.start.column.transform([](auto value) { return std::format(":{}", value); }).value_or("");
    auto const place = std::format("{}:{}{}:", finding.file, finding.start.line, column);
    auto const severity = std::format("{}:", severityName(finding.severity));
    auto const check = finding.check.value_or(finding.rule);
    auto const rule =
        check == finding.rule ? std::format("[{}]", finding.rule) : std::format("[{}/{}]", check, finding.rule);

    return std::format(
        "{} {} {} {}\n",
        colored(place, kBold, style),
        colored(severity, colorOf(finding.severity), style),
        finding.message,
        colored(rule, kDim, style)
    );
}

/**
 * @brief Whether a byte continues a UTF-8 character, and so takes no room of its own.
 */
bool
isContinuationByte(char byte)
{
    static constexpr auto kMask = 0xC0;
    static constexpr auto kContinuation = 0x80;

    return (static_cast<unsigned char>(byte) & kMask) == kContinuation;
}

/**
 * @brief The source files that findings are about, each read once.
 */
using Sources = std::map<std::string, std::vector<std::string>, std::less<>>;

std::vector<std::string> const&
linesOf(std::string const& file, Sources& sources)
{
    auto const [entry, isNew] = sources.try_emplace(file);
    if (isNew) {
        auto const text = util::readFileContents(file).value_or("");
        entry->second = text
            | std::views::split('\n')
            | std::views::transform([](auto&& line) { return std::string(std::string_view(line)); })
            | std::ranges::to<std::vector>();
    }

    return entry->second;
}

/**
 * @brief As many blanks as a text is wide on a terminal. Tabs stay, so that what follows lines up.
 */
std::string
blanksFor(std::string_view text)
{
    return text
        | std::views::filter([](char byte) { return !isContinuationByte(byte); })
        | std::views::transform([](char byte) { return byte == '\t' ? '\t' : ' '; })
        | std::ranges::to<std::string>();
}

/**
 * @brief The source line of a finding, and a marker below the code it is about.
 */
std::string
excerpt(Finding const& finding, Sources& sources, TextStyle style)
{
    auto const& lines = linesOf(finding.file, sources);
    if (finding.start.line > lines.size())
        return {};

    auto line = std::string_view(lines[finding.start.line - 1]);
    if (line.ends_with('\r'))
        line.remove_suffix(1);

    static constexpr auto kLine = "{:>5} {} {}\n";
    static constexpr auto kBar = "|";
    auto const bar = colored(kBar, kDim, style);
    auto shown = std::format(kLine, finding.start.line, bar, line);
    if (!finding.start.column.has_value() || *finding.start.column > line.size())
        return shown;

    // Code that goes on in the next line is marked to the end of this one.
    auto const first = *finding.start.column - 1;
    auto const isOneLine = finding.end.has_value() && finding.end->line == finding.start.line;
    auto const last = isOneLine ? finding.end->column.value_or(line.size() + 1) - 1 : line.size();
    auto const code = line.substr(first, std::max(last, first + 1) - first);
    auto const width = static_cast<std::size_t>(std::ranges::count_if(code, std::not_fn(isContinuationByte)));
    auto const marker = finding.end.has_value() ? "^" + std::string(std::max(width, 1uz) - 1, '~') : "^";

    return shown + std::format(kLine, "", bar, blanksFor(line.substr(0, first)) + colored(marker, kMarkerColor, style));
}

}  // namespace

std::string_view
severityName(Severity severity)
{
    return std::ranges::find(kSeverityNames, severity, &decltype(kSeverityNames)::value_type::second)->first;
}

std::string
toText(std::vector<Finding> findings, TextStyle style)
{
    arrange(findings, std::filesystem::current_path());

    Sources sources;
    std::string text;
    for (auto const& finding : findings) {
        text += describe(finding, style);
        if (style.hasSource)
            text += excerpt(finding, sources, style);
    }

    return text;
}

void
report(std::vector<Finding> findings)
{
    static constexpr auto kInfo = "info";
    static constexpr auto kFinding = "finding";
    static constexpr auto kFile = "file";

    if (findings.empty())
        return;

    auto const files = findings | std::views::transform(&Finding::file) | std::ranges::to<std::set>();
    auto const count = std::format("{} in {}", counted(findings.size(), kFinding), counted(files.size(), kFile));
    auto const isOnTerminal = output::isPrintedOnTerminal();
    auto text = toText(
        std::move(findings), {.hasSource = isOnTerminal, .isColored = isOnTerminal && !output::isColorDisabled()}
    );
    text.pop_back();
    output::print(text);
    output::message(output::MessageLevel{kInfo}, output::MessageText{count});
}

std::string
toJson(Report report)
{
    static constexpr auto kFormatVersion = 1;
    static constexpr auto kFormat = "format";
    static constexpr auto kVibe = "vibe";
    static constexpr auto kPassed = "passed";
    static constexpr auto kFindings = "findings";
    static constexpr auto kFixits = "fixits";
    static constexpr auto kFile = "file";
    static constexpr auto kLine = "line";
    static constexpr auto kColumn = "column";
    static constexpr auto kEndLine = "endLine";
    static constexpr auto kEndColumn = "endColumn";
    static constexpr auto kRule = "rule";
    static constexpr auto kCheck = "check";
    static constexpr auto kSeverity = "severity";
    static constexpr auto kMessage = "message";
    static constexpr auto kFixit = "fixit";
    static constexpr auto kId = "id";
    static constexpr auto kTitle = "title";
    static constexpr auto kEdits = "edits";
    static constexpr auto kStartByte = "startByte";
    static constexpr auto kEndByte = "endByte";
    static constexpr auto kText = "text";
    static constexpr auto kNoIndent = -1;

    using Json = nlohmann::ordered_json;
    auto const here = std::filesystem::current_path();
    arrange(report.findings, here);

    auto findings = Json::array();
    for (auto const& finding : report.findings) {
        Json entry{{kFile, finding.file}, {kLine, finding.start.line}};
        auto const setIfKnown = [&](std::string_view key, auto const& value) {
            if (value.has_value())
                entry[key] = *value;
        };
        setIfKnown(kColumn, finding.start.column);
        if (finding.end.has_value()) {
            entry[kEndLine] = finding.end->line;
            setIfKnown(kEndColumn, finding.end->column);
        }

        entry[kRule] = finding.rule;
        setIfKnown(kCheck, finding.check);
        entry[kSeverity] = severityName(finding.severity);
        entry[kMessage] = finding.message;
        setIfKnown(kFixit, finding.fixit);
        findings.push_back(std::move(entry));
    }

    auto fixits = Json::array();
    for (auto const& [index, fixit] : std::views::enumerate(report.fixits)) {
        auto edits = Json::array();
        for (auto const& edit : fixit.edits) {
            edits.push_back(
                {{kFile, shortName(edit.file, here)},
                 {kStartByte, edit.start},
                 {kEndByte, edit.end},
                 {kText, edit.text}}
            );
        }

        fixits.push_back({{kId, index + 1}, {kTitle, fixit.title}, {kEdits, std::move(edits)}});
    }

    Json const json{
        {kFormat, kFormatVersion},
        {kVibe, VIBE_VERSION},
        {kPassed, report.hasPassed},
        {kFindings, std::move(findings)},
        {kFixits, std::move(fixits)},
    };

    // Source code can contain bytes that are not UTF-8, which JSON cannot.
    static constexpr auto kOnBadText = Json::error_handler_t::replace;

    return json.dump(kNoIndent, ' ', false, kOnBadText);
}

}  // namespace vibe::render
