#pragma once
#include "core/types.hpp"

#include <sol/state_view.hpp>
#include <sol/table.hpp>

#include <expected>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
namespace vibe::lua::detail {

/**
 * @brief The context categories to convert, and the fields to keep per category.
 *
 * No categories converts the whole context, and a category without a field set keeps every field.
 */
struct ContextSelection {
    std::vector<std::string> categories;
    std::unordered_map<std::string, std::unordered_set<std::string>> fields;
    std::unordered_set<std::string> files;
    bool filterByFiles{};
};

std::expected<sol::table, std::string>
contextToLuaDirect(sol::state_view lua, Context const& context, ContextSelection const& selection = {});

}  // namespace vibe::lua::detail
