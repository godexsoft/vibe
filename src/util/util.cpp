#include "util/util.hpp"

#include "core/constants.hpp"

#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::util {
namespace {

constexpr auto kLineIndent = " \t";
constexpr auto kEmptyContent = "";
constexpr std::string_view kLineSeparator = "\n";

}  // namespace

std::vector<std::string>
splitNamespace(std::string_view namespaceName)
{
    return namespaceName                                                                               //
        | std::views::split(constants::kNamespaceDelimiter)                                            //
        | std::views::transform([](auto&& range) { return std::string(range.begin(), range.end()); })  //
        | std::ranges::to<std::vector>();
}

std::string
normalizeContent(std::string const& codeContent)
{
    auto processedLines = codeContent                                                                      //
        | std::views::split('\n')                                                                          //
        | std::views::transform([](auto&& range) -> std::string { return {range.begin(), range.end()}; })  //
        | std::views::transform([](std::string const& line) -> std::string {
                              auto const firstNonWs = line.find_first_not_of(kLineIndent);

                              if (firstNonWs != std::string::npos && line[firstNonWs] == '*') {
                                  auto afterAsterisk = firstNonWs + 1;
                                  if (afterAsterisk < line.size() && line[afterAsterisk] == ' ')
                                      afterAsterisk++;

                                  return line.substr(afterAsterisk);
                              }

                              return line;
                          });

    std::vector<std::string> processedVector(processedLines.begin(), processedLines.end());
    if (processedVector.empty())
        return kEmptyContent;

    return processedVector | std::views::join_with(kLineSeparator) | std::ranges::to<std::string>();
}

}  // namespace vibe::util
