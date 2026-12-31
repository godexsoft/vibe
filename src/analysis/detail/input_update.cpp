#include "analysis/detail/input_update.hpp"

#include "analysis/project.hpp"

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace vibe::analysis::detail {

InputUpdate
updateInputs(std::vector<std::filesystem::path> const& inputs, std::vector<std::filesystem::path> const& files)
{
    std::error_code error;
    auto const directory = std::filesystem::current_path(error);
    std::unordered_map<std::string, std::filesystem::path> spellings;
    for (auto const& input : inputs)
        spellings.try_emplace(fileKey(input, directory), input);

    InputUpdate update{.inputs = inputs};
    for (auto const& file : files) {
        auto const [known, isNew] = spellings.try_emplace(fileKey(file, directory), file);
        update.touched.insert(known->second);
        if (isNew)
            update.inputs.push_back(file);
    }

    // A spell that sorts its files gets the same list, and with it the same relic, when it loads the project again.
    auto const nameOf = [](std::filesystem::path const& path) -> auto const& { return path.native(); };
    if (std::ranges::is_sorted(inputs, {}, nameOf))
        std::ranges::sort(update.inputs, {}, nameOf);

    auto const isMissing = [&](std::filesystem::path const& input) {
        std::error_code failure;
        return update.touched.contains(input) && !std::filesystem::is_regular_file(input, failure);
    };
    std::ranges::copy_if(inputs, std::back_inserter(update.removed), isMissing);
    std::erase_if(update.inputs, isMissing);

    return update;
}

}  // namespace vibe::analysis::detail
