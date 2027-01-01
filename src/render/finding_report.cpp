#include "render/finding_report.hpp"

#include "render/finding.hpp"
#include "util/output.hpp"

#include <algorithm>
#include <format>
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

}  // namespace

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
    std::ranges::stable_sort(findings, {}, [](Finding const& finding) {
        return std::tie(finding.file, finding.start, finding.rule);
    });
    std::ranges::for_each(findings, [](Finding const& finding) {
        auto const text = describe(finding);
        output::message(output::MessageLevel{levelOf(finding.severity)}, output::MessageText{text});
    });
}

}  // namespace vibe::render
