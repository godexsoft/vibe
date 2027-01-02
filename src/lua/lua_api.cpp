#include "lua_api.hpp"

#include "analysis/branch_states.hpp"
#include "analysis/compilation_database.hpp"
#include "analysis/project.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "lua/detail/conversions.hpp"
#include "lua/detail/event_bindings.hpp"
#include "lua/detail/lua_api_types.hpp"
#include "lua/detail/project_bindings.hpp"
#include "lua/detail/tui_bindings.hpp"
#include "lua/lua_types.hpp"
#include "parse/source_processing.hpp"
#include "render/errors.hpp"
#include "render/template_engine.hpp"
#include "util/file_io.hpp"
#include "util/file_pattern.hpp"
#include "util/monadic_pipe.hpp"
#include "util/output.hpp"
#include "util/pattern_string.hpp"
#include "util/treesitter.hpp"

#include <fn/and_then.hpp>
#include <fn/transform.hpp>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>
#include <sol/error.hpp>
#include <sol/forward.hpp>
#include <sol/state.hpp>
#include <sol/state_view.hpp>
#include <sol/types.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::lua {
namespace {

constexpr auto kLuaTableError = "Lua table '{}' must contain only strings.";
constexpr auto kDirsTableLabel = "dirsTable";
constexpr auto kPatternsTableLabel = "patternsTable";
constexpr auto kSourceRequiredError = "extractContext currently requires the source code string, not the AST object.";
constexpr auto kSourceTypeError = "Input must be a source string or AST object";
constexpr auto kMergeContextsLog =
    "mergeContexts from Lua tables is complex and not fully implemented. Returning first context "
    "if available.";
constexpr auto kEmptyContextListError = "Input context list is empty";
constexpr auto kFirstContextTypeError = "First element in context list is not a table";
constexpr auto kMergeContextsError = "Error merging contexts: {}";
constexpr auto kUnknownMergeError = "Unknown error merging contexts";
constexpr auto kFilesTableLabel = "filesTable";
constexpr auto kApiTable = "vibe";

constexpr auto kCompilationDatabaseFunction = "compilationDatabase";
constexpr auto kCompileFileKey = "file";
constexpr auto kCompileDirectoryKey = "directory";
constexpr auto kCompileArgumentsKey = "arguments";
constexpr auto kBranchStatesFunction = "branchStates";
constexpr auto kDecodeJsonFunction = "decodeJson";
constexpr auto kFilesModule = "files";
constexpr auto kFindFunction = "find";
constexpr auto kReadFunction = "read";
constexpr auto kWriteFunction = "write";
constexpr auto kWriteAllFunction = "writeAll";
constexpr auto kAbsoluteFunction = "absolute";
constexpr auto kLogModule = "log";
constexpr auto kDebugFunction = "debug";
constexpr auto kInfoFunction = "info";
constexpr auto kWarnFunction = "warn";
constexpr auto kErrorFunction = "error";
constexpr auto kInfoLevel = "info";
constexpr auto kWarnLevel = "warn";
constexpr auto kErrorLevel = "error";
constexpr auto kCppModule = "cpp";
constexpr auto kParseFunction = "parse";
constexpr auto kParseTypeFunction = "parseType";
constexpr auto kContextModule = "context";
constexpr auto kExtractFunction = "extract";
constexpr auto kProcessFunction = "process";
constexpr auto kMergeFunction = "merge";
constexpr auto kTemplatesModule = "templates";
constexpr auto kRenderFunction = "render";
constexpr auto kRenderFileFunction = "renderFile";
constexpr auto kRenderCachedFunction = "renderCached";
constexpr auto kRenderAllFunction = "renderAll";
constexpr auto kFreezeFunction = "freeze";
constexpr auto kProjectFunction = "project";
constexpr auto kProfileModule = "profile";
constexpr auto kAddFunction = "add";
constexpr auto kTuiModule = "tui";
constexpr auto kStatusFunction = "status";
constexpr auto kFatalFunction = "fatal";
constexpr auto kEventsFunction = "events";
constexpr auto kMonotonicSecondsFunction = "monotonicSeconds";
constexpr auto kRegisteredApiLog = "Registered 'vibe' Lua API table and types";

detail::FrozenJson
freezeTable(sol::table const& table)
{
    // fetch_add mutates the counter even though clang-tidy suggests const.
    // NOLINTNEXTLINE(misc-const-correctness)
    static std::atomic<std::uint64_t> nextId{1};

    return {
        .value = detail::luaTableToJson(table),
        .id = nextId.fetch_add(1, std::memory_order_relaxed),
    };
}

LuaResult
compilationDatabase(sol::this_state state, sol::optional<std::string> path)
{
    sol::state_view lua(state);
    try {
        auto const databasePath = path && !path->empty()
            ? std::filesystem::path(*path)
            : analysis::findCompilationDatabase(std::filesystem::current_path());
        auto const commands = analysis::loadCompilationDatabase(databasePath);
        auto result = lua.create_table();
        for (auto const& command : commands) {
            auto entry = lua.create_table();
            entry[kCompileFileKey] = command.file.string();
            entry[kCompileDirectoryKey] = command.directory.string();
            auto arguments = lua.create_table();
            for (auto const& argument : command.arguments)
                arguments.add(argument);

            entry[kCompileArgumentsKey] = arguments;
            result.add(entry);
        }

        return LuaResult(lua, sol::make_object(lua, result));
    } catch (std::exception const& error) {
        return LuaResult(lua, std::string(error.what()));
    }
}

LuaResult
branchStates(sol::this_state state, std::string const& file, sol::table const& entry)
{
    sol::state_view lua(state);
    try {
        auto const source = std::filesystem::absolute(file).lexically_normal();
        analysis::CompileCommand command;
        command.file = entry.get<std::string>(kCompileFileKey);
        command.directory = entry.get<std::string>(kCompileDirectoryKey);
        auto const arguments = entry.get<sol::table>(kCompileArgumentsKey);
        for (auto const i : std::views::iota(1uz, arguments.size() + 1))
            command.arguments.push_back(arguments.get<std::string>(i));

        auto result = lua.create_table();
        for (auto const line : analysis::branchStates(source, command))
            result.add(std::string(analysis::branchStateName(line)));

        return LuaResult(lua, sol::make_object(lua, result));
    } catch (std::exception const& error) {
        return LuaResult(lua, std::string(error.what()));
    }
}

void
reportStatus(std::string const& section, std::string const& message)
{
    output::status(output::StatusSection{section}, output::StatusText{message});
}

void
reportMessage(std::string const& level, std::string const& message)
{
    output::message(output::MessageLevel{level}, output::MessageText{message});
}

[[noreturn]] void
reportFatal(std::string const& message)
{
    reportMessage(kErrorLevel, message);
    throw sol::error(sol::detail::direct_error, kFatalSignal);
}

double
monotonicSeconds()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

static std::expected<std::vector<std::string>, std::string>
luaTableToStringVector(sol::table const& table, std::string const& tableName)
{
    std::vector<std::string> result;
    for (auto const& [key, value] : table) {
        if (!value.is<std::string>())
            return std::unexpected(std::format(kLuaTableError, tableName));

        result.push_back(value.as<std::string>());
    }

    return result;
}

static std::expected<std::vector<SourceFile>, std::string>
findFilePaths(sol::table const& dirsTable, sol::table const& patternsTable)
{
    auto findWithDirectories = [&](auto const& dirs) {
        auto findWithPatterns = [&](auto const& patterns) __attribute__((no_sanitize("address", "leak"))) {
            return util::findAbsoluteSourceFiles(
                std::vector<DirectoryPath>(dirs.begin(), dirs.end()),
                std::vector<util::PatternString>(patterns.begin(), patterns.end())
            );
        };

        return luaTableToStringVector(patternsTable, kPatternsTableLabel) | fn::and_then(findWithPatterns);
    };

    return luaTableToStringVector(dirsTable, kDirsTableLabel) | fn::and_then(findWithDirectories);
}

LuaResult
findFiles(sol::this_state state, sol::table const& dirsTable, sol::table const& patternsTable)
{
    auto toPaths = [](auto const& files) {
        return files
            | std::views::transform([](SourceFile const& file) { return file.value_of().string(); })
            | std::ranges::to<std::vector>();
    };
    auto result = findFilePaths(dirsTable, patternsTable) | fn::transform(toPaths);

    return detail::expectedToLuaResult(sol::state_view(state), std::move(result));
}

static std::string
absolutePath(std::string const& path)
{
    // A directory has one spelling, with or without a separator at the end.
    auto const absolute = std::filesystem::path(analysis::fileKey(path));

    return (absolute.has_filename() ? absolute : absolute.parent_path()).string();
}

LuaResult
readFile(sol::this_state state, std::string const& filePath)
{
    return detail::expectedToLuaResult(sol::state_view(state), util::readFileContents(filePath));
}

LuaResult
decodeJson(sol::this_state state, std::string const& source)
{
    sol::state_view const lua(state);
    try {
        return LuaResult(lua, detail::jsonToLua(lua, nlohmann::json::parse(source)));
    } catch (nlohmann::json::exception const& error) {
        return LuaResult(lua, std::string(error.what()));
    }
}

LuaResult
writeFile(sol::this_state state, util::OutputFile const& filePath, util::FileContents const& content)
{
    return detail::expectedToLuaResult(sol::state_view(state), util::writeFileContents(filePath, content));
}

LuaResult
writeFilesParallel(sol::this_state state, sol::table const& filesTable)
{
    static constexpr auto kPath = "path";
    static constexpr auto kContent = "content";

    try {
        std::vector<detail::FileWrite> files;
        files.reserve(filesTable.size());
        for (auto const index : std::views::iota(1uz, filesTable.size() + 1)) {
            sol::table const file = filesTable[index];
            files.push_back(
                {.path = util::OutputFile{file.get<std::string>(kPath)},
                 .content = util::FileContents{file.get<std::string>(kContent)}}
            );
        }

        std::vector<std::expected<void, std::string>> results(files.size());
        core::parallelFor(files.size(), [&](std::size_t index) {
            results[index] = util::writeFileContents(files[index].path, files[index].content);
        });
        auto const failed = std::ranges::find_if(results, [](auto const& result) { return not result.has_value(); });
        if (failed != results.end())
            return detail::expectedToLuaResult(sol::state_view(state), std::move(*failed));

        return detail::expectedToLuaResult(sol::state_view(state), std::expected<void, std::string>{});
    } catch (std::exception const& e) {
        return detail::expectedToLuaResult(
            sol::state_view(state), std::expected<void, std::string>(std::unexpect, e.what())
        );
    }
}

LuaResult
renderTemplatesParallel(sol::this_state state, std::string const& templatePath, sol::table const& dataTables)
{
    try {
        auto const data = std::views::iota(1uz, dataTables.size() + 1)
            | std::views::transform([&](std::size_t index) {
                              return detail::luaTableToJson(dataTables.get<sol::table>(index));
                          })
            | std::ranges::to<std::vector>();

        std::vector<std::expected<std::string, std::string>> results(data.size());
        core::parallelFor(data.size(), [&](std::size_t index) {
            thread_local TemplateEngine engine;
            auto rendered = engine.renderCached(TemplateFile{templatePath}, data[index]);
            if (rendered.has_value()) {
                results[index] = std::move(*rendered).value_of();
            } else {
                results[index] = std::unexpected(std::move(rendered).error());
            }
        });
        auto const failed = std::ranges::find_if(results, [](auto const& result) { return not result.has_value(); });
        if (failed != results.end())
            return detail::expectedToLuaResult(sol::state_view(state), std::move(*failed));

        auto output = results
            | std::views::transform([](auto& result) { return std::move(*result); })
            | std::ranges::to<std::vector>();

        return detail::expectedToLuaResult(
            sol::state_view(state), std::expected<std::vector<std::string>, std::string>{std::move(output)}
        );
    } catch (std::exception const& e) {
        return detail::expectedToLuaResult(
            sol::state_view(state), std::expected<std::vector<std::string>, std::string>(std::unexpect, e.what())
        );
    }
}

LuaResult
parseCpp(sol::this_state state, std::string const& sourceString)
{
    auto shareTree = [](ts::Tree&& tree) { return std::make_shared<ts::Tree>(std::move(tree)); };
    auto result = parse::parseCpp(SourceText{sourceString}) | fn::transform(shareTree);

    return detail::expectedToLuaResult(sol::state_view(state), std::move(result));
}

LuaResult
extractContext(sol::this_state state, sol::object const& astOrSource)
{
    sol::state_view const lua(state);
    if (!astOrSource.is<std::string>()) {
        std::string error = astOrSource.is<std::shared_ptr<ts::Tree>>() ? kSourceRequiredError : kSourceTypeError;
        return LuaResult(lua, std::move(error));
    }

    auto toLua = [&](Context const& context) { return detail::contextToLua(lua, context); };
    auto result = parse::extractContext(SourceText{astOrSource.as<std::string>()}) | fn::and_then(toLua);

    return detail::expectedToLuaResult(lua, std::move(result));
}

LuaResult
mergeContexts(sol::this_state state, sol::table const& contextList)
{
    sol::state_view const lua(state);
    std::expected<sol::table, std::string> result;
    try {
        spdlog::warn(kMergeContextsLog);
        if (contextList.empty()) {
            result = std::unexpected(kEmptyContextListError);
        } else {
            sol::object const first = contextList[1];
            if (first.is<sol::table>()) {
                result = first.as<sol::table>();
            } else {
                result = std::unexpected(kFirstContextTypeError);
            }
        }
    } catch (std::exception const& e) {
        result = std::unexpected(std::format(kMergeContextsError, e.what()));
    } catch (...) {
        result = std::unexpected(kUnknownMergeError);
    }

    return detail::expectedToLuaResult(lua, std::move(result));
}

static std::expected<std::string, std::string>
renderTemplateContents(std::string const& templateString, sol::table const& dataTable)
{
    try {
        auto documentText = [](RenderedDocument&& document) { return std::move(document).value_of(); };
        return renderTemplateText(TemplateText{templateString}, detail::luaTableToJson(dataTable))
            | fn::transform(documentText);
    } catch (std::exception const& e) {
        return std::unexpected(std::format("{}{}", render::errors::kRenderTemplateError, e.what()));
    } catch (...) {
        return std::unexpected(render::errors::kUnknownRenderError);
    }
}

LuaResult
renderTemplate(sol::this_state state, std::string const& templateString, sol::table const& dataTable)
{
    return detail::expectedToLuaResult(sol::state_view(state), renderTemplateContents(templateString, dataTable));
}

LuaResult
renderTemplateFileImpl(sol::this_state state, std::string const& templatePath, sol::table const& dataTable, bool cached)
{
    static constexpr auto kErrorRenderingTemplate = "Error rendering template: ";

    if (!cached) {
        auto contents = util::readFileContents(templatePath);
        if (not contents.has_value()) {
            return detail::expectedToLuaResult(
                sol::state_view(state),
                std::expected<std::string, std::string>(std::unexpect, std::move(contents).error())
            );
        }
    }

    std::expected<std::string, std::string> result;
    try {
        auto documentText = [](RenderedDocument&& document) { return std::move(document).value_of(); };
        static std::unordered_map<std::string, detail::CachedTemplateData> cachedData;
        auto const data = cached ? nlohmann::json{} : detail::luaTableToJson(dataTable);
        nlohmann::json const* renderData = &data;
        if (cached) {
            auto& entry = cachedData[templatePath];
            detail::updateCachedJson(dataTable, entry.data, entry.frozenIds);
            renderData = &entry.data;
        }

        static TemplateEngine cachedEngine;
        result = (cached ? cachedEngine.renderCached(TemplateFile{templatePath}, *renderData)
                         : TemplateEngine{}.render(TemplateFile{templatePath}, *renderData))
            | fn::transform(documentText);
        if (!result && result.error().starts_with(kErrorRenderingTemplate)) {
            result.error()
                .replace(0, std::string(kErrorRenderingTemplate).size(), render::errors::kRenderTemplateError);
        }
    } catch (std::exception const& e) {
        result = std::unexpected(std::format("{}{}", render::errors::kRenderTemplateError, e.what()));
    } catch (...) {
        result = std::unexpected(render::errors::kUnknownRenderError);
    }

    return detail::expectedToLuaResult(sol::state_view(state), std::move(result));
}

LuaResult
renderTemplateFile(sol::this_state state, std::string const& templatePath, sol::table const& dataTable)
{
    return renderTemplateFileImpl(state, templatePath, dataTable, false);
}

LuaResult
renderCachedTemplateFile(sol::this_state state, std::string const& templatePath, sol::table const& dataTable)
{
    return renderTemplateFileImpl(state, templatePath, dataTable, true);
}

LuaResult
processSources(sol::this_state state, sol::table const& filesTable, std::optional<bool> distributeGroupDocs)
{
    return detail::processSourcesTable(
        state, filesTable, distributeGroupDocs ? sol::optional<bool>(*distributeGroupDocs) : sol::nullopt
    );
}

void
openSpellLibraries(sol::state& lua)
{
    lua.open_libraries(
        sol::lib::base, sol::lib::package, sol::lib::string, sol::lib::os, sol::lib::io, sol::lib::math, sol::lib::table
    );
}

void
registerVibeApi(sol::state_view lua)
{
    registerAllLuaTypes(lua);
    detail::registerProjectTypes(lua);
    detail::registerEventTypes(lua);
    sol::table vibe = lua.create_table(kApiTable);

    auto files = lua.create_table();
    files[kFindFunction] = findFiles;
    files[kReadFunction] = readFile;
    files[kWriteFunction] = [](sol::this_state state, std::string const& filePath, std::string content) {
        return writeFile(state, util::OutputFile{filePath}, util::FileContents{std::move(content)});
    };
    files[kWriteAllFunction] = writeFilesParallel;
    files[kAbsoluteFunction] = absolutePath;
    vibe[kFilesModule] = files;

    auto log = lua.create_table();
    log[kDebugFunction] = [](std::string const& text) { spdlog::debug("{}", text); };
    log[kInfoFunction] = [](std::string const& text) { reportMessage(kInfoLevel, text); };
    log[kWarnFunction] = [](std::string const& text) { reportMessage(kWarnLevel, text); };
    log[kErrorFunction] = [](std::string const& text) { reportMessage(kErrorLevel, text); };
    log[kFatalFunction] = reportFatal;
    log[kStatusFunction] = reportStatus;
    vibe[kLogModule] = log;

    auto cpp = lua.create_table();
    cpp[kParseFunction] = parseCpp;
    cpp[kParseTypeFunction] = detail::parseTypeText;
    cpp[kCompilationDatabaseFunction] = compilationDatabase;
    cpp[kBranchStatesFunction] = branchStates;
    vibe[kCppModule] = cpp;

    auto context = lua.create_table();
    context[kExtractFunction] = extractContext;
    context[kProcessFunction] = processSources;
    context[kMergeFunction] = mergeContexts;
    vibe[kContextModule] = context;

    auto templates = lua.create_table();
    templates[kRenderFunction] = renderTemplate;
    templates[kRenderFileFunction] = renderTemplateFile;
    templates[kRenderCachedFunction] = renderCachedTemplateFile;
    templates[kRenderAllFunction] = renderTemplatesParallel;
    templates[kFreezeFunction] = freezeTable;
    vibe[kTemplatesModule] = templates;

    auto profile = lua.create_table();
    profile[kAddFunction] = [](std::string const& stage, double seconds) {
        if (core::profile::isEnabled())
            core::profile::add(stage, seconds);
    };
    vibe[kProfileModule] = profile;

    vibe[kProjectFunction] = detail::openProject;
    vibe[kEventsFunction] = detail::openEvents;
    vibe[kDecodeJsonFunction] = decodeJson;
    vibe[kMonotonicSecondsFunction] = monotonicSeconds;
    vibe[kTuiModule] = detail::createTuiTable(lua);

    spdlog::debug(kRegisteredApiLog);
}

}  // namespace vibe::lua
