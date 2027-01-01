#include "lua/lua_script_runner.hpp"

#include "core/types.hpp"
#include "lua/detail/project_bindings_types.hpp"
#include "lua/detail/treesitter_bindings.hpp"
#include "lua/finding_session.hpp"
#include "lua/fixit.hpp"
#include "lua/lua_api.hpp"
#include "render/finding_report.hpp"
#include "util/output.hpp"

#include <sol/error.hpp>
#include <sol/types.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <expected>
#include <filesystem>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::lua {
namespace {

constexpr auto kOpenedLibrariesLog = "Opened standard Lua libraries";
constexpr auto kRootKey = "root";
constexpr auto kExecutingScriptLog = "Executing Lua script: {}";
constexpr auto kMissingResultLog = "Lua script completed without returning a boolean.";
constexpr auto kUnexpectedResultTypeLog = "Lua script returned an unexpected type: {}.";
constexpr auto kInvalidResultError = "Lua script did not return a boolean";
constexpr auto kLuaErrorPrefix = "lua: error: ";
constexpr auto kUnknownExceptionError = "Lua unknown exception";
constexpr auto kFindings = "findings";
constexpr auto kAdd = "add";
constexpr auto kList = "list";
constexpr auto kClear = "clear";
constexpr auto kFixits = "fixits";
constexpr auto kEdits = "edits";
constexpr auto kTitle = "title";
constexpr auto kId = "id";
constexpr auto kInsert = "insert";
constexpr auto kReplace = "replace";
constexpr auto kReplaceSpan = "replaceSpan";
constexpr auto kFile = "file";
constexpr auto kStartByte = "startByte";
constexpr auto kEndByte = "endByte";
constexpr auto kText = "text";
constexpr auto kExpected = "expected";
constexpr auto kFix = "fix";
constexpr auto kApply = "apply";
constexpr auto kForeignReplacement = "replacement node is not from this project";

sol::table
replacementTable(
    sol::this_state state,
    detail::LuaProject const& project,
    detail::LuaNode const& first,
    detail::LuaNode const& last,
    std::string text
)
{
    auto const* file = project.project->fileOf(first.tree.get());
    if (file == nullptr
        || first.tree.get() != last.tree.get()
        || first.node.startByte() > last.node.endByte()
        || last.node.endByte() > file->source.size())
        throw sol::error(kForeignReplacement);

    auto const start = first.node.startByte();
    auto const end = last.node.endByte();

    return sol::state_view(state).create_table_with(
        kFile,
        file->path.string(),
        kStartByte,
        start,
        kEndByte,
        end,
        kText,
        std::move(text),
        kExpected,
        file->source.substr(start, end - start)
    );
}

}  // namespace

LuaScriptRunner::LuaScriptRunner(
    ScriptPath scriptPath,
    std::vector<std::pair<std::string, std::string>> arguments,
    std::filesystem::path root,
    render::ReportFormat format
)
    : scriptPath_(std::move(scriptPath))
    , root_(std::move(root))
    , arguments_(std::move(arguments))
    , format_(format)
{
}

std::expected<ScriptOutcome, std::string>
LuaScriptRunner::execute()
{
    FindingSession findings;
    FixitSession fixits;
    auto outcome = run(findings, fixits);
    auto const fix = std::ranges::find(arguments_, kFix, &decltype(arguments_)::value_type::first);

    // An error or a fatal message does not take back what the spell found before.
    if (not outcome.has_value() || isFatal_ || fix == arguments_.end()) {
        report(findings, fixits, outcome == ScriptOutcome::Passed);
        return outcome;
    }

    // People read what was found before they read the edits. A JSON report follows after the edits.
    if (format_ == render::ReportFormat::Text)
        report(findings, fixits, outcome == ScriptOutcome::Passed);

    if (auto done = fixits.finish(fix->second, format_); not done.has_value()) {
        report(findings, fixits, false);
        return std::unexpected(std::move(done).error());
    }

    if (fix->second == kApply) {
        auto secondArguments = arguments_;
        std::erase_if(secondArguments, [](auto const& entry) { return entry.first == kFix; });

        return LuaScriptRunner(scriptPath_, std::move(secondArguments), root_, format_).execute();
    }

    report(findings, fixits, outcome == ScriptOutcome::Passed);

    return outcome;
}

void
LuaScriptRunner::report(FindingSession& findings, FixitSession const& fixits, bool hasPassed) const
{
    if (format_ == render::ReportFormat::Text) {
        render::report(findings.take());
        return;
    }

    output::print(render::toJson({.hasPassed = hasPassed, .findings = findings.take(), .fixits = fixits.fixes()}));
}

std::expected<ScriptOutcome, std::string>
LuaScriptRunner::run(FindingSession& findings, FixitSession& fixits)
{
    static constexpr auto kVibe = "vibe";
    static constexpr auto kArgs = "args";
    static constexpr auto kSpellDir = "spellDir";
    static constexpr auto kCurrentDirectory = ".";

    try {
        if (!luaLibsOpened_) {
            openSpellLibraries(lua_);
            luaLibsOpened_ = true;
            spdlog::debug(kOpenedLibrariesLog);
        }

        registerVibeApi(sol::state_view(lua_.lua_state()));
        auto fixitsModule = lua_.create_table();
        fixitsModule[kAdd] = [&fixits](sol::table const& spec) { fixits.add(spec); };
        fixitsModule[kList] = [&fixits](sol::this_state state) {
            auto lua = sol::state_view(state);
            auto listed = lua.create_table();
            auto const& fixes = fixits.fixes();
            for (auto const [index, fix] : std::views::enumerate(fixes)) {
                auto spec = lua.create_table_with(kId, index + 1, kTitle, fix.title);
                auto edits = lua.create_table();
                for (auto const [editIndex, edit] : std::views::enumerate(fix.edits)) {
                    edits[editIndex + 1] = lua.create_table_with(
                        kFile, edit.file.string(), kStartByte, edit.start, kEndByte, edit.end, kText, edit.text
                    );
                }

                spec[kEdits] = edits;
                listed[index + 1] = spec;
            }

            return listed;
        };
        fixitsModule[kApply] = [&fixits](sol::table const& selected) {
            std::vector<std::size_t> ids;
            for (auto const index : std::views::iota(1uz, selected.size() + 1))
                ids.push_back(selected.get<std::size_t>(index));

            if (auto done = fixits.applySelected(ids); not done.has_value())
                throw sol::error(done.error());
        };
        fixitsModule[kClear] = [&fixits] { fixits.clear(); };
        auto findingsModule = lua_.create_table();
        findingsModule[kAdd] = [&](sol::table const& spec) { findings.add(spec, fixits); };
        findingsModule[kList] = [&](sol::this_state state) { return findings.list(state); };
        findingsModule[kClear] = [&] { findings.clear(); };
        lua_[kVibe][kFindings] = findingsModule;
        fixitsModule[kInsert] = [](sol::this_state state, std::string const& file, std::size_t byte, std::string text) {
            return sol::state_view(state)
                .create_table_with(kFile, file, kStartByte, byte, kEndByte, byte, kText, std::move(text));
        };
        fixitsModule[kReplace] =
            [](
                sol::this_state state, detail::LuaProject const& project, detail::LuaNode const& node, std::string text
            ) { return replacementTable(state, project, node, node, std::move(text)); };
        fixitsModule[kReplaceSpan] = replacementTable;
        lua_[kVibe][kFixits] = fixitsModule;
        auto spellArguments = lua_.create_table();
        for (auto const& [key, value] : arguments_)
            spellArguments[key] = value;

        lua_[kVibe][kArgs] = spellArguments;
        lua_[kVibe][kRootKey] = root_.string();

        // Spells load their templates and libraries from beside themselves, wherever they are cast from.
        auto const spellDir = scriptPath_.value_of().parent_path();
        lua_[kVibe][kSpellDir] = spellDir.empty() ? std::string(kCurrentDirectory) : spellDir.string();
        spdlog::debug(kExecutingScriptLog, scriptPath_.value_of().string());

        auto const result = lua_.script_file(scriptPath_.value_of().string());

        if (!result.valid()) {
            sol::error const err = result;
            if (std::string_view(err.what()).contains(kFatalSignal)) {
                isFatal_ = true;
                return ScriptOutcome::Failed;
            }

            return std::unexpected(err.what());
        }

        sol::type const resultType = result.get_type();

        if (resultType == sol::type::boolean) {
            return result.get<bool>() ? ScriptOutcome::Passed : ScriptOutcome::Failed;
        }

        if (resultType == sol::type::none || resultType == sol::type::lua_nil) {
            spdlog::warn(kMissingResultLog);
        } else {
            spdlog::warn(kUnexpectedResultTypeLog, sol::type_name(lua_, resultType));
        }

        return std::unexpected(kInvalidResultError);

    } catch (sol::error const& e) {
        std::string message = e.what();
        if (message.contains(kFatalSignal)) {
            isFatal_ = true;
            return ScriptOutcome::Failed;
        }

        if (message.starts_with(kLuaErrorPrefix))
            message.erase(0, std::char_traits<char>::length(kLuaErrorPrefix));

        return std::unexpected(std::move(message));
    } catch (std::exception const& e) {
        return std::unexpected(e.what());
    } catch (...) {
        return std::unexpected(kUnknownExceptionError);
    }
}

}  // namespace vibe::lua
