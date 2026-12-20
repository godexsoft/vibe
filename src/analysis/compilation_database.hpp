#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace vibe::analysis {

/**
 * @brief A normalized entry from a compilation database.
 */
struct CompileCommand {
    /**
     * @brief The absolute path of the translation unit.
     */
    std::filesystem::path file;

    /**
     * @brief The absolute working directory for the compiler invocation.
     */
    std::filesystem::path directory;

    /**
     * @brief The compiler and its arguments, with shell quoting removed.
     */
    std::vector<std::string> arguments;
};

/**
 * @brief Loads and normalizes a compilation database; relative paths use each entry's directory.
 * @param path The path to compile_commands.json
 * @return The commands in database order
 */
std::vector<CompileCommand>
loadCompilationDatabase(std::filesystem::path const& path);

/**
 * @brief Finds the conventional database in root or root/build.
 * @param root The project directory
 * @return The database path, whether or not the file exists
 */
std::filesystem::path
findCompilationDatabase(std::filesystem::path const& root);

}  // namespace vibe::analysis
