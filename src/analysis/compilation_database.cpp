#include "analysis/compilation_database.hpp"

#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>

#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace vibe::analysis {
namespace {

constexpr auto kUnterminatedQuoteError = "Unterminated quote in compilation command";
constexpr auto kBuildDirectory = "build";
constexpr auto kDatabaseFileName = "compile_commands.json";
constexpr auto kOpenDatabaseError = "Cannot open compilation database: ";
constexpr auto kDatabaseArrayError = "Compilation database must be a JSON array";
constexpr auto kFileKey = "file";
constexpr auto kMissingFileError = "Compilation database entry has no file";
constexpr auto kDirectoryKey = "directory";
constexpr auto kArgumentsKey = "arguments";
constexpr auto kCommandKey = "command";
constexpr auto kMissingArgumentsError = "Compilation database entry has no arguments or command";

std::vector<std::string>
splitCommand(std::string const& command)
{
    std::vector<std::string> result;
    std::string word;
    char quote = 0;
    bool started = false;
    for (std::size_t i = 0; i < command.size(); ++i) {
        char const ch = command[i];
        if (quote == '\'') {
            if (ch == '\'') {
                quote = 0;
            } else {
                word += ch;
            }
        } else if (quote == '"') {
            if (ch == '"') {
                quote = 0;
            } else if (ch == '\\' && i + 1 < command.size()) {
                word += command[++i];
            } else {
                word += ch;
            }
        } else if (ch == '\'' || ch == '"') {
            quote = ch;
            started = true;
        } else if (ch == '\\' && i + 1 < command.size()) {
            word += command[++i];
            started = true;
        } else if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            if (started) {
                result.push_back(std::move(word));
                word.clear();
                started = false;
            }
        } else {
            word += ch;
            started = true;
        }
    }

    if (quote != 0)
        throw std::runtime_error(kUnterminatedQuoteError);

    if (started)
        result.push_back(std::move(word));

    return result;
}

}  // namespace

std::filesystem::path
findCompilationDatabase(std::filesystem::path const& root)
{
    auto const local = root / kDatabaseFileName;
    return std::filesystem::exists(local) ? local : root / kBuildDirectory / kDatabaseFileName;
}

std::vector<CompileCommand>
loadCompilationDatabase(std::filesystem::path const& path)
{
    std::ifstream stream(path);
    if (!stream)
        throw std::runtime_error(kOpenDatabaseError + path.string());

    auto const database = nlohmann::json::parse(stream);
    if (!database.is_array())
        throw std::runtime_error(kDatabaseArrayError);

    std::vector<CompileCommand> result;
    auto const databaseDirectory = std::filesystem::absolute(path).parent_path();
    for (auto const& entry : database) {
        if (!entry.is_object() || !entry.contains(kFileKey) || !entry[kFileKey].is_string())
            throw std::runtime_error(kMissingFileError);

        auto directory = std::filesystem::path(entry.value(kDirectoryKey, databaseDirectory.string()));
        if (directory.is_relative())
            directory = databaseDirectory / directory;

        directory = directory.lexically_normal();
        auto file = std::filesystem::path(entry[kFileKey].get<std::string>());
        if (file.is_relative())
            file = directory / file;

        std::vector<std::string> arguments;
        if (entry.contains(kArgumentsKey) && entry[kArgumentsKey].is_array()) {
            arguments = entry[kArgumentsKey]
                | std::views::transform([](auto const& argument) { return argument.template get<std::string>(); })
                | std::ranges::to<std::vector>();
        } else if (entry.contains(kCommandKey) && entry[kCommandKey].is_string()) {
            arguments = splitCommand(entry[kCommandKey].get<std::string>());
        } else {
            throw std::runtime_error(kMissingArgumentsError);
        }

        result.push_back({.file = file.lexically_normal(), .directory = directory, .arguments = std::move(arguments)});
    }

    return result;
}

}  // namespace vibe::analysis
