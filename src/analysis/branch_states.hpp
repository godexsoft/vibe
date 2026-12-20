#pragma once

#include "analysis/compilation_database.hpp"

#include <filesystem>
#include <string_view>
#include <vector>

namespace vibe::analysis {

/**
 * @brief Whether a source line participates in a selected compile configuration.
 */
enum class BranchState {
    /**
     * @brief The line is selected by the known preprocessor conditions.
     */
    Active,
    /**
     * @brief The line is excluded by the known preprocessor conditions.
     */
    Inactive,
    /**
     * @brief The available definitions cannot determine whether the line is selected.
     */
    Unknown
};

/**
 * @brief Returns the Lua-facing name of a branch state.
 * @param state The state to name
 * @return Its lowercase name
 */
std::string_view
branchStateName(BranchState state);

/**
 * @brief Reports one state per original source line, including directives, without changing the source model.
 * @param file The source file to inspect
 * @param command The compile command supplying configuration definitions
 * @return The state of each line in source order
 */
std::vector<BranchState>
branchStates(std::filesystem::path const& file, CompileCommand const& command);

}  // namespace vibe::analysis
