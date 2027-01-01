#include "render/finding_report.hpp"

#include "render/finding.hpp"
#include "util/output.hpp"

#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>

#include <algorithm>
#include <filesystem>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace vibe::render {
namespace {

std::string_view
levelOf(Severity severity)
{
    static constexpr auto kError = "error";
    static constexpr auto kWarn = "warn";
    static constexpr auto kInfo = "info";

    switch (severity) {
        case Severity::Error:
            return kError;
        case Severity::Warning:
            return kWarn;
        case Severity::Note:
            return kInfo;
    }

    std::unreachable();
}

void
sortByPlace(std::vector<Finding>& findings)
{
    std::ranges::stable_sort(findings, {}, [](Finding const& finding) {
        return std::tie(finding.file, finding.start, finding.rule);
    });
}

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

}  // namespace

std::string_view
severityName(Severity severity)
{
    return std::ranges::find(kSeverityNames, severity, &decltype(kSeverityNames)::value_type::second)->first;
}

std::string
describe(Finding const& finding)
{
    auto const column =
        finding.start.column.transform([](auto value) { return std::format(":{}", value); }).value_or("");

    return std::format("{}:{}{}: {}: {}", finding.file, finding.start.line, column, finding.rule, finding.message);
}

void
report(std::vector<Finding> findings)
{
    sortByPlace(findings);
    std::ranges::for_each(findings, [](Finding const& finding) {
        auto const text = describe(finding);
        output::message(output::MessageLevel{levelOf(finding.severity)}, output::MessageText{text});
    });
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
    for (auto& finding : report.findings)
        finding.file = shortName(finding.file, here);

    sortByPlace(report.findings);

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
