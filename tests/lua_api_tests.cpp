#include "core/types.hpp"
#include "live/event_source.hpp"
#include "lua/lua_api.hpp"
#include "lua/lua_script_runner.hpp"
#include "lua/lua_types.hpp"
#include "on_scope_exit.hpp"
#include "parse/source_processing.hpp"
#include "relic/store.hpp"
#include "scoped_environment.hpp"
#include "temp_directory.hpp"
#include "util/output.hpp"
#include "util/treesitter.hpp"
#include "watch_directory.hpp"

#include <gtest/gtest.h>
#include <lua.h>
#include <sol/error.hpp>
#include <sol/forward.hpp>
#include <sol/protected_function_result.hpp>
#include <sol/stack_core.hpp>
#include <sol/state.hpp>
#include <sol/table.hpp>
#include <sol/types.hpp>
#include <spdlog/common.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>  // For std::shared_ptr
#include <optional>
#include <ranges>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using vibe::lua::LuaResult;

namespace vibe::testing {

// Helper to safely call a method on the LuaResult userdata via Lua pcall
sol::protected_function_result
safeCallMethod(sol::object const& obj, std::string_view methodName)
{
    if (!obj.valid())
        throw std::runtime_error("Invalid object passed to safeCallMethod");

    if (obj.get_type() != sol::type::userdata) {
        throw std::runtime_error(std::format("Object is not userdata, cannot call method '{}'", methodName));
    }

    if (!obj.is<LuaResult>())
        throw std::runtime_error("Object is not the expected LuaResult userdata type");

    sol::state_view const lua = obj.lua_state();
    lua_State* l = lua.lua_state();

    sol::stack::push(l, obj);
    int const metatableFound = lua_getmetatable(l, -1);
    if (metatableFound == 0) {
        lua_pop(l, 1);  // Pop object
        throw std::runtime_error("Result userdata does not have a metatable (lua_getmetatable failed)");
    }

    sol::table metatable = sol::stack::get<sol::table>(l, -1);
    lua_pop(l, 1);  // Pop metatable
    lua_pop(l, 1);  // Pop object

    if (!metatable.valid()) {
        throw std::runtime_error("Failed to wrap metatable retrieved via Lua C API into sol::table");
    }

    sol::object methodObj = metatable[methodName];
    bool const foundDirectly = methodObj.is<sol::function>();

    if (!foundDirectly) {
        sol::object const indexObj = metatable["__index"];
        if (indexObj.is<sol::table>()) {
            sol::table indexTable = indexObj.as<sol::table>();
            methodObj = indexTable[methodName];
        }
    }

    if (!methodObj.is<sol::function>()) {
        throw std::runtime_error(
            std::format("Member '{}' is not a function in the Result metatable or its __index table", methodName)
        );
    }

    sol::protected_function const method = methodObj.as<sol::protected_function>();

    return method(obj);
}

[[nodiscard]] ::testing::AssertionResult
isLuaSuccess(sol::object const& obj)
{
    if (!obj.valid())
        return ::testing::AssertionFailure() << "Lua object is invalid";

    if (!obj.is<LuaResult>()) {
        return ::testing::AssertionFailure()
            << "Expected LuaResult userdata, got "
            << sol::type_name(obj.lua_state(), obj.get_type());
    }

    auto const pfr = safeCallMethod(obj, "has_error");
    if (!pfr.valid()) {
        sol::error const err(pfr);
        return ::testing::AssertionFailure() << "Calling has_error() failed: " << err.what();
    }

    if (pfr.get<bool>()) {
        auto const errPfr = safeCallMethod(obj, "error");
        std::string const errMsg = errPfr.valid() ? errPfr.get<std::string>() : "<error fetching error>";
        return ::testing::AssertionFailure() << "Expected Lua success Result, but got error Result: " << errMsg;
    }

    return ::testing::AssertionSuccess();
}

[[nodiscard]] ::testing::AssertionResult
isLuaError(sol::object const& obj, std::string const& expectedMsgPart = "")
{
    if (!obj.valid())
        return ::testing::AssertionFailure() << "Lua object is invalid";

    if (!obj.is<LuaResult>()) {
        return ::testing::AssertionFailure()
            << "Expected LuaResult userdata, got "
            << sol::type_name(obj.lua_state(), obj.get_type());
    }

    auto const pfr = safeCallMethod(obj, "has_value");
    if (!pfr.valid()) {
        sol::error const err(pfr);
        return ::testing::AssertionFailure() << "Calling has_value() failed: " << err.what();
    }

    if (pfr.get<bool>()) {
        return ::testing::AssertionFailure() << "Expected Lua error Result, but got success Result.";
    }

    auto const errPfr = safeCallMethod(obj, "error");
    if (!errPfr.valid()) {
        sol::error const err(errPfr);
        return ::testing::AssertionFailure() << "Calling error() failed: " << err.what();
    }

    std::string const errMsg = errPfr.get<std::string>();
    if (!expectedMsgPart.empty() && !errMsg.contains(expectedMsgPart)) {
        return ::testing::AssertionFailure()
            << "Expected error message containing '"
            << expectedMsgPart
            << "', but got: "
            << errMsg;
    }

    return ::testing::AssertionSuccess();
}

// Helper to get value object from success result (throws on error or wrong type)
sol::object
getLuaValueObject(sol::object const& obj)
{
    if (!isLuaSuccess(obj)) {
        auto const errPfr = safeCallMethod(obj, "error");
        std::string const errMsg = errPfr.valid() ? errPfr.get<std::string>() : "<error fetching error>";
        throw std::runtime_error("Attempted to get value object from non-success Lua Result: " + errMsg);
    }

    auto const pfr = safeCallMethod(obj, "value");
    if (!pfr.valid()) {
        sol::error const err(pfr);
        throw std::runtime_error(std::string("Failed to call value(): ") + err.what());
    }

    return pfr.get<sol::object>();
}

// Helper to get specific C++ type T from the value object
template <typename T>
T
getLuaValue(sol::object const& obj)
{
    sol::object const valueObj = getLuaValueObject(obj);
    if constexpr (std::is_same_v<T, std::vector<std::string>>) {
        if (!valueObj.is<sol::table>()) {
            throw std::runtime_error("Expected Lua table for vector<string> value, got different type");
        }

        sol::table tbl = valueObj.as<sol::table>();
        std::vector<std::string> vec;
        vec.reserve(tbl.size());
        for (auto const i : std::views::iota(1uz, tbl.size() + 1)) {
            if (tbl[i].is<std::string>()) {
                vec.push_back(tbl[i].template get<std::string>());
            } else {
                throw std::runtime_error("Non-string value found in table expected to be vector<string>");
            }
        }

        // Sort for consistent comparison

        std::ranges::sort(vec);
        return vec;
    } else if constexpr (std::is_same_v<T, sol::table>) {
        if (!valueObj.is<sol::table>())
            throw std::runtime_error("Expected Lua table value, got different type");

        return valueObj.as<sol::table>();
    } else {
        if (!valueObj.is<T>()) {
            throw std::runtime_error(
                std::format(
                    "Lua value object (type: {}) is not convertible to expected type {}",
                    sol::type_name(valueObj.lua_state(), valueObj.get_type()),
                    typeid(T).name()
                )
            );
        }

        return valueObj.as<T>();
    }
}

// Helper to get error string from error result (throws on success or wrong type)
std::string
getLuaErrorString(sol::object const& obj)
{
    if (!obj.valid())
        throw std::runtime_error("Invalid object passed to GetLuaErrorString");

    if (!obj.is<LuaResult>())
        throw std::runtime_error("Object is not LuaResult in GetLuaErrorString");

    auto const pfrHv = safeCallMethod(obj, "has_value");
    if (!pfrHv.valid()) {
        sol::error const err(pfrHv);
        throw std::runtime_error("Calling has_value() failed in GetLuaErrorString: " + std::string(err.what()));
    }

    if (pfrHv.get<bool>())
        throw std::runtime_error("Attempted to get error string from success Lua Result");

    auto const pfrErr = safeCallMethod(obj, "error");
    if (!pfrErr.valid()) {
        sol::error const err(pfrErr);
        throw std::runtime_error("Calling error() failed in GetLuaErrorString: " + std::string(err.what()));
    }

    return pfrErr.get<std::string>();
}

class LuaApiTest : public ::testing::Test {
protected:
    sol::state lua_;
    TempDirectory tempFs_;
    // Keeps scans out of the user's cache.
    vibe::testing::ScopedEnvironment relicDirectory_{"VIBE_RELIC_DIR", (tempFs_.root() / "relics").string()};

    LuaApiTest()
    {
        spdlog::set_level(spdlog::level::off);
        lua_.open_libraries(
            sol::lib::base, sol::lib::package, sol::lib::string, sol::lib::os, sol::lib::io, sol::lib::table
        );
        vibe::lua::registerVibeApi(sol::state_view(lua_.lua_state()));
    }

    sol::table
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
    getVibeTable()
    {
        sol::object const vibeObj = lua_["vibe"];
        EXPECT_TRUE(vibeObj.valid());
        EXPECT_EQ(vibeObj.get_type(), sol::type::table);

        return vibeObj.as<sol::table>();
    }

    std::string
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
    readFileContent(fs::path const& filePath)
    {
        std::ifstream const file(filePath);
        if (!file) {
            throw std::runtime_error("Failed to open file for reading in test: " + filePath.string());
        }

        std::stringstream buffer;
        buffer << file.rdbuf();

        return buffer.str();
    }
};

// --- Test Case: Execute Lua Script with All API Calls ---

TEST_F(LuaApiTest, StatusMessageAndClockReportToTheUser)
{
    ::testing::internal::CaptureStderr();
    auto const result = lua_.safe_script(
        R"LUA(
        vibe.log.status("scan", "reading one file")
        vibe.log.debug("only with --verbose")
        vibe.log.info("plain note")
        vibe.log.warn("careful now")
        vibe.log.error("broken thing")
        local first = vibe.monotonicSeconds()
        local second = vibe.monotonicSeconds()
        assert(type(first) == "number" and first > 0 and second >= first)
    )LUA",
        sol::script_pass_on_error
    );
    vibe::output::finish();
    auto const stderrText = ::testing::internal::GetCapturedStderr();
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }

    EXPECT_FALSE(stderrText.contains("only with --verbose")) << stderrText;
    EXPECT_TRUE(stderrText.contains("plain note")) << stderrText;
    EXPECT_TRUE(stderrText.contains("careful now")) << stderrText;
    EXPECT_TRUE(stderrText.contains("broken thing")) << stderrText;
    EXPECT_FALSE(stderrText.contains("not a level")) << stderrText;
}

TEST_F(LuaApiTest, NodesExposeFieldsChildListsAndSexp)
{
    auto const result = lua_.safe_script(
        R"LUA(
        local source = "int add(int a, int b) { return a + b; }"
        local root = vibe.cpp.parse(source):value():rootNode()
        local definition = root:namedChild(0)
        assert(definition:type() == "function_definition")

        local declarator = definition:childByFieldName("declarator")
        assert(declarator and declarator:type() == "function_declarator")
        assert(declarator:childByFieldName("declarator"):text(source) == "add")
        assert(definition:childByFieldName("no_such_field") == nil)

        local parameters = declarator:childByFieldName("parameters")
        local all, named = parameters:children(), parameters:namedChildren()
        assert(#all == parameters:childCount() and #named == parameters:namedChildCount())
        assert(#named == 2 and named[1]:text(source) == "int a" and named[2]:text(source) == "int b")
        assert(all[1]:type() == "(" and all[#all]:type() == ")")
        assert(#definition:childByFieldName("body"):namedChildren() == 1)

        local sexp = parameters:sexp()
        assert(sexp:find("(parameter_list (parameter_declaration", 1, true), sexp)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ValueRaisesTheFailureAtTheCallerLocation)
{
    auto const result = lua_.safe_script(
        R"LUA(
        local ok, err = pcall(function()
            return vibe.files.read("/no/such/vibe/file"):value()
        end)
        assert(not ok)
        assert(tostring(err):find("Failed to open file: /no/such/vibe/file", 1, true), tostring(err))
        assert(tostring(err):find(":3: ", 1, true), tostring(err))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, DecodeJsonReturnsLuaTablesAndErrors)
{
    auto const result = lua_.script(R"(
        local parsed = vibe.decodeJson('[{"file":"example.cpp","arguments":["c++","-c"],"active":true}]')
        assert(parsed:has_value())
        local entry = parsed:value()[1]
        assert(entry.file == "example.cpp")
        assert(entry.arguments[2] == "-c")
        assert(entry.active == true)
        local invalid = vibe.decodeJson('{broken')
        assert(invalid:has_error())
        return true
    )");
    ASSERT_TRUE(result.valid());
    EXPECT_TRUE(result.get<bool>());
}

TEST_F(LuaApiTest, TuiRendersViewsWithoutATerminal)
{
    auto const result = lua_.script(R"(
        local tui = vibe.tui
        local view = tui.window("Symbols", tui.vbox({
            tui.text("Filter", { bold = true, color = "cyan" }),
            tui.input({ value = "", placeholder = "type to filter" }),
            tui.separator(),
            tui.list({ items = { "alpha", "beta", "gamma" }, selected = 2 }),
        }))
        return tui.render(view, 30, 9)
    )");
    ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
    EXPECT_EQ(
        result.get<std::string>(),
        "╭Symbols─────────────────────╮\n"
        "│Filter                      │\n"
        "│ type to filter             │\n"
        "├────────────────────────────┤\n"
        "│alpha                       │\n"
        "│beta                        │\n"
        "│gamma                       │\n"
        "│                            │\n"
        "╰────────────────────────────╯"
    );
}

TEST_F(LuaApiTest, TuiListScrollsToTheSelectedItem)
{
    auto const result = lua_.script(R"(
        local tui = vibe.tui
        local items = {}
        for index = 1, 8 do items[index] = "item" .. index end
        return tui.render(tui.list({ items = items, selected = 8 }), 8, 3)
            .. "|" .. tui.render(tui.list({ items = items, selected = 9 }), 8, 3)
    )");
    ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
    EXPECT_EQ(
        result.get<std::string>(),
        "item6\n"
        "item7  ╻\n"
        "item8  ┃"
        "|"
        "item1  ┃\n"
        "item2  ╹\n"
        "item3"
    );
}

TEST_F(LuaApiTest, ProjectExposesSourceTreeAndTypeRules)
{
    auto const source = tempFs_.createFile("project-api.cpp", R"(
namespace lib { template <class T> struct Wrapper {}; }
struct Item { int weight; };
void f(lib::Wrapper<Item> w) { use(*w); use(w.get()); }
void g() { int x = 1; use(x); }
void h(bool flag) { if (flag && check()) use(flag); }
)");
    lua_["projectSourcePath"] = source.string();
    auto const result = lua_.safe_script(R"LUA(
        local project = vibe.project({projectSourcePath}, {documentation = false}):value()
        local text = project:source(projectSourcePath)
        assert(text:find("struct Item", 1, true))
        local tree = project:tree(projectSourcePath)
        assert(tree:rootNode():namedChildCount() > 0)
        local function find(wanted)
            local found
            local function visit(node)
                if node:text(text) == wanted then found = node end
                for child in node:eachNamedChild() do visit(child) end
            end
            visit(tree:rootNode())
            return assert(found, wanted)
        end
        assert(project:typeOf(find("*w")) == nil)
        project:addTypeRule({template = "lib::Wrapper", deref = "$1&", methods = {get = "$1*"}})
        assert(tostring(project:typeOf(find("*w"))) == "::Item&")
        assert(tostring(project:typeOf(find("w.get()"))) == "::Item*")
        local target = find("use(x);")
        assert(tree:rootNode():contains(target))
        assert(target:contains(target))
        assert(not find("int x = 1;"):contains(target))
        assert(find("x"):executesUnconditionallyWithin(target, text))
        assert(not find("check()"):executesUnconditionallyWithin(tree:rootNode(), text))
        local flow = project:flowOf(target)
        local seen = 0
        local verdict, gens = flow:holds(target, function(node, kind, value)
            seen = seen + 1
            if node:text(text) == "int x = 1;" then return "gen", "initialized" end
        end)
        assert(seen > 0 and verdict == "guarded", tostring(verdict))
        assert(#gens == 1 and gens[1].reason == "initialized")
        local killed = flow:holds(target, function(node)
            if node:text(text) == "int x = 1;" then return "kill" end
        end)
        assert(killed ~= "guarded")
        return true
    )LUA");
    ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
    EXPECT_TRUE(result.get<bool>());
}

TEST_F(LuaApiTest, ParallelProjectWorkersPreserveResultsAndReportFailures)
{
    lua_["sourceA"] = tempFs_.createFile("parallel/a.cpp", "int a;\n").string();
    lua_["sourceB"] = tempFs_.createFile("parallel/b.cpp", "int b;\n").string();
    lua_["modulePath"] = (std::filesystem::path(__FILE__).parent_path() / "lib/parallel_worker.lua").string();
    auto const result = lua_.safe_script(R"LUA(
        local files = {sourceA, sourceB}
        local project = vibe.project(files, {documentation = false, trees = true}):value()
        local results = project:parallel({module = modulePath, items = files})
        assert(#results == 2)
        for i, file in ipairs(files) do
            assert(results[i].file == file)
            assert(results[i].size == #project:source(file))
            assert(results[i].values[1] == 1 and results[i].values[2] == 2.5)
            assert(results[i].values[3] == true and results[i].values[4] == "text")
        end
        assert(next(project:parallel({module = modulePath, items = files, options = {mode = "nil"}})) == nil)
        local nested = project:parallel({
            module = modulePath, items = files, options = {mode = "nested", module = modulePath}
        })
        assert(nested[1][1].file == sourceA and nested[2][1].file == sourceB)
        local ok, err = pcall(project.parallel, project, {
            module = modulePath, items = files, options = {mode = "fail", failOn = sourceB}
        })
        assert(not ok and tostring(err):find(sourceB, 1, true))
        local ok2, err2 = pcall(project.parallel, project, {
            module = modulePath, items = {sourceA}, options = {mode = "userdata"}
        })
        assert(not ok2 and tostring(err2):find("userdata", 1, true))
        return true
    )LUA");
    ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
    EXPECT_TRUE(result.get<bool>());
}

TEST_F(LuaApiTest, ParallelProjectScriptRunsUnderMutationTests)
{
    auto const previous = std::filesystem::current_path();
    OnScopeExit const restore{[previous] { std::filesystem::current_path(previous); }};
    auto const root = std::filesystem::path(__FILE__).parent_path().parent_path();
    std::filesystem::current_path(root);
    lua_.open_libraries(sol::lib::math);

    try {
        auto const result = lua_.safe_script_file("tests/parallel_cases.lua");
        ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
        EXPECT_TRUE(result.get<bool>());
    } catch (std::exception const& error) {
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ProjectApiScriptRunsUnderMutationTests)
{
    auto const previous = std::filesystem::current_path();
    OnScopeExit const restore{[previous] { std::filesystem::current_path(previous); }};
    std::filesystem::current_path(std::filesystem::path(__FILE__).parent_path().parent_path());

    try {
        auto const result = lua_.safe_script_file("tests/project_api_cases.lua");
        ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
        EXPECT_TRUE(result.get<bool>());
    } catch (std::exception const& error) {
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ProjectAnalysisScriptsRunUnderMutationTests)
{
    auto const previous = std::filesystem::current_path();
    OnScopeExit const restore{[previous] { std::filesystem::current_path(previous); }};
    std::filesystem::current_path(std::filesystem::path(__FILE__).parent_path().parent_path());

    for (auto const* script : {
             "tests/context_projection_cases.lua",
             "tests/explicit_presence_cases.lua",
             "tests/optional_access_cases.lua",
             "tests/use_after_move_cases.lua",
             "tests/schema_coverage_cases.lua",
         }) {
        SCOPED_TRACE(script);
        sol::state state;
        state.open_libraries(
            sol::lib::base,
            sol::lib::package,
            sol::lib::string,
            sol::lib::os,
            sol::lib::io,
            sol::lib::table,
            sol::lib::math
        );
        vibe::lua::registerVibeApi(sol::state_view(state.lua_state()));
        try {
            auto const result = state.safe_script_file(script);
            ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
        } catch (std::exception const& error) {
            FAIL() << error.what();
        }
    }
}

TEST_F(LuaApiTest, TuiElementsArePlainTables)
{
    auto const result = lua_.script(R"(
        local tui = vibe.tui
        local text = tui.text("hello", { dim = true })
        assert(text.kind == "text" and text.text == "hello" and text.style.dim)
        assert(tui.hbox({ "a", "b" }).children[2] == "b")
        assert(tui.list({ items = {}, selected = 1 }).kind == "list")
        local quit = tui.quit({ file = "a.cpp" })
        assert(quit.value.file == "a.cpp")
        assert(tui.render(tui.hbox({ "left", tui.filler(), "right" }), 12, 1) == "left   right")
        assert(tui.render(tui.hbox({ tui.text("ab", { width = 4 }), "|" }), 8, 1) == "ab  |")
        return true
    )");
    ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
    EXPECT_TRUE(result.get<bool>());
}

TEST_F(LuaApiTest, TuiReportsMalformedViews)
{
    auto const result = lua_.script(R"(
        local tui = vibe.tui
        local ok, kind = pcall(tui.render, { kind = "table" }, 10, 1)
        assert(not ok and tostring(kind):find("unknown element kind 'table'", 1, true))
        local ok2, color = pcall(tui.render, tui.text("x", { color = "chartreuse" }), 10, 1)
        assert(not ok2 and tostring(color):find("unknown color 'chartreuse'", 1, true))
        assert(tui.render(tui.text("x", { color = "#ff8000" }), 3, 1) == "x")
        return true
    )");
    ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
    EXPECT_TRUE(result.get<bool>());
}

TEST_F(LuaApiTest, TuiRunNeedsAnInteractiveTerminal)
{
    if (vibe::output::isInteractive())
        GTEST_SKIP() << "Running in a terminal; run would start a full-screen interface";

    auto const result = lua_.script(R"(
        assert(vibe.tui.isInteractive() == false)
        local ok, err = pcall(vibe.tui.run, { model = {}, view = function() return "" end, update = function() end })
        assert(not ok and tostring(err):find("needs an interactive terminal", 1, true))
        return true
    )");
    ASSERT_TRUE(result.valid()) << result.get<sol::error>().what();
    EXPECT_TRUE(result.get<bool>());
}

TEST_F(LuaApiTest, FencedCodeInDocDescriptionKeepsItsBody)
{
    auto const result = lua_.script(R"(
        local source = [[
/** @brief A pair.
 *
 * This pair is easy to construct.
 *
 * ```cpp
 * // vibe: compile
 * Pair pair{1, 2};
 * ```
 */
struct Pair { int first; int second; };
]]
        local parsed = vibe.context.extract(source)
        assert(parsed:has_value())
        local description = parsed:value().structs[1].documentation.description
        local blocks = parsed:value().structs[1].documentation.codeBlocks
        assert(#blocks == 1)
        assert(blocks[1].code:find('Pair pair{1, 2};', 1, true))
        assert(blocks[1].location.start.line > 0)
        assert(description:find('Pair pair{1, 2};', 1, true))
        assert(description:find('Pair pair{1, 2};\n```', 1, true))
        assert(description:find('```cpp', 1, true))
        assert(description:sub(-3) == '```')
        local rendered = vibe.templates.render(
            '{{ renderDocumentation(structs.0.documentation, "description", {}) }}', parsed:value())
        assert(rendered:has_value())
        assert(rendered:value():find('<pre><code class="language-cpp">', 1, true))
        assert(rendered:value():find('Pair pair{1, 2};', 1, true))
        assert(rendered:value():find('vibe: compile', 1, true))
        local doxy = vibe.context.extract([[
/** @brief A value.
 * @code{.cpp}
 * // vibe: compile
 * int value = 2;
 * @endcode
 * @code
 * // vibe: compile
 * int other = 3;
 * @endcode
 */
struct Value {};
]])
        assert(doxy:has_value())
        local doxyBlocks = doxy:value().structs[1].documentation.codeBlocks
        assert(#doxyBlocks == 2)
        assert(doxyBlocks[1].code:find('int value = 2;', 1, true))
        assert(doxyBlocks[2].code:find('int other = 3;', 1, true))
        local verbatim = vibe.context.extract([[
/// \verbatim
/// [C11] atomic-specifier:
///   _Atomic ( type-name )
/// \endverbatim
struct Grammar {};
]])
        assert(verbatim:has_value())
        local grammar = verbatim:value().structs[1].documentation
        assert(#grammar.codeBlocks == 1 and grammar.codeBlocks[1].language == 'text')
        local renderedGrammar = vibe.templates.render(
            '{{ renderDocumentation(structs.0.documentation, "description", {}) }}', verbatim:value())
        assert(renderedGrammar:has_value())
        assert(renderedGrammar:value():find('class="language-text"', 1, true))
        assert(renderedGrammar:value():find('atomic-specifier:', 1, true))
        local escaped = vibe.context.extract([[
/// \@implementation may have private ivars.
struct Escaped {};
]])
        assert(escaped:has_value())
        local renderedEscape = vibe.templates.render(
            '{{ renderDocumentation(structs.0.documentation, "brief", {}) }}', escaped:value())
        assert(renderedEscape:has_value())
        assert(renderedEscape:value():find('@implementation', 1, true))
        assert(not renderedEscape:value():find('\\@implementation', 1, true))
        return true
    )");
    ASSERT_TRUE(result.valid());
    EXPECT_TRUE(result.get<bool>());
}

TEST_F(LuaApiTest, ScriptExecution)
{
    std::string const readContent = "Content of the file to be read.";
    fs::path const readableFile = tempFs_.createFile("readable.txt", readContent);
    fs::path const writableFile = tempFs_.root() / "writable.txt";
    fs::path const nonExistentFile = tempFs_.root() / "non_existent.txt";
    fs::path const findDir1 = tempFs_.createDir("find_dir1");
    fs::path const findDir2 = tempFs_.createDir("find_dir2");
    fs::path const file1 = tempFs_.createFile("find_dir1/a.cpp", "/** @brief Hello */ void simpleFunc();");
    fs::path const file2 = tempFs_.createFile("find_dir2/b.hpp", "// find me too");
    [[maybe_unused]] fs::path const file3 =
        tempFs_.createFile("find_dir1/c.txt", "ignore me");  // Should be ignored by pattern
    fs::path const templateFile = tempFs_.createFile("template.txt", "Hello {{ name }}!");
    std::string const cppSource = R"CPP(
        /**
         * @brief A simple function.
         * Some description.
         *
         * @param x An integer.
         * @return The integer plus one.
         */
        int simpleFunc(int x) { return x + 1; }
    )CPP";
    std::string const invalidCppSource = "int main() { return 0 ";  // Missing closing brace
    std::string const writeContent = "Content written by Lua.";
    std::string const templateContent = "Data: {{ item }}";
    std::string const renderedContent = "Data: test_value";
    std::string const reportContent = "Hello Report!";

    lua_["READABLE_FILE_PATH"] = readableFile.string();
    lua_["WRITABLE_FILE_PATH"] = writableFile.string();
    lua_["NON_EXISTENT_FILE_PATH"] = nonExistentFile.string();
    lua_["FIND_DIR1_PATH"] = findDir1.string();
    lua_["FIND_DIR2_PATH"] = findDir2.string();
    lua_["FILE1_PATH"] = fs::absolute(file1).string();  // Use absolute for comparison
    lua_["FILE2_PATH"] = fs::absolute(file2).string();
    lua_["TEMPLATE_FILE_PATH"] = templateFile.string();
    lua_["CPP_SOURCE"] = cppSource;
    lua_["INVALID_CPP_SOURCE"] = invalidCppSource;
    lua_["WRITE_CONTENT"] = writeContent;
    lua_["TEMPLATE_CONTENT"] = templateContent;
    lua_["RENDERED_CONTENT"] = renderedContent;
    lua_["REPORT_CONTENT"] = reportContent;  // Expected content from default template
    lua_["READ_CONTENT"] = readContent;

    std::string const luaScript = R"LUA(
        print('--- Starting Lua API Test Script ---')
        local vibe = vibe
        assert(vibe, "vibe table not found")

        -- Helper functions
        local function contains(text, pattern)
            return text and string.find(text, pattern, 1, true) ~= nil
        end

        local function table_contains(tbl, value)
            if type(tbl) ~= 'table' then return false end
            for _, v in ipairs(tbl) do
                if v == value then return true end
            end
            return false
        end

        local function table_length(tbl)
            local count = 0
            if type(tbl) == 'table' then
                for _ in pairs(tbl) do count = count + 1 end
            end
            return count
        end

        -- Function to check if a result is void success
        local function is_void_success(res)
            if not res:has_value() then return false end
            local ok, val = pcall(function() return res:value() end)
            -- void success throws error on value(), but has_value() is true
            return ok == false and contains(val, "attempt to call 'value' on a void success Result")
        end

        -- 1. readFile (Success)
        print('\n[Test] readFile - Success')
        local readRes1 = vibe.files.read(READABLE_FILE_PATH)
        assert(readRes1:has_value(), 'readFile(success): has_value() failed')
        assert(readRes1:value() == READ_CONTENT, 'readFile(success): value() content mismatch')
        print('readFile(success) OK')

        -- 2. readFile (Error)
        print('\n[Test] readFile - Error')
        local readRes2 = vibe.files.read(NON_EXISTENT_FILE_PATH)
        assert(readRes2:has_error(), 'readFile(error): has_error() failed')
        assert(contains(readRes2:error(), 'Failed to open file'), 'readFile(error): error() message mismatch')
        print('readFile(error) OK')

        -- 3. writeFile (Success)
        print('\n[Test] writeFile - Success')
        local writeRes1 = vibe.files.write(WRITABLE_FILE_PATH, WRITE_CONTENT)
        assert(writeRes1:has_value(), 'writeFile(success): has_value() failed')
        assert(is_void_success(writeRes1), 'writeFile(success): should be void success')
        -- Verify content using Lua io
        local f = io.open(WRITABLE_FILE_PATH, "r")
        assert(f, "writeFile(success): Could not open written file for verification")
        local written = f:read("*a")
        f:close()
        assert(written == WRITE_CONTENT, "writeFile(success): File content mismatch")
        print('writeFile(success) OK')

        -- 4. writeFile (Error - e.g., invalid path, though hard to guarantee failure cross-platform)
        -- We'll rely more on the C++ test for guaranteed error injection if needed.
        -- Let's test writing to a directory path, which should fail.
        print('\n[Test] writeFile - Error')
        local writeRes2 = vibe.files.write(FIND_DIR1_PATH, "should fail")
        assert(writeRes2:has_error(), 'writeFile(error): has_error() failed')
        assert(contains(writeRes2:error(), 'Failed to open file for writing'), 'writeFile(error): error message mismatch')
        print('writeFile(error) OK')

        -- 5. findFiles (Success)
        print('\n[Test] findFiles - Success')
        local findRes1 = vibe.files.find({FIND_DIR1_PATH, FIND_DIR2_PATH}, {".*\\.cpp$", ".*\\.hpp$"})
        assert(findRes1:has_value(), 'findFiles(success): has_value() failed')
        local files = findRes1:value()
        assert(type(files) == 'table', 'findFiles(success): value() type mismatch')
        assert(table_length(files) == 2, 'findFiles(success): expected 2 files, got ' .. table_length(files))
        assert(table_contains(files, FILE1_PATH), 'findFiles(success): missing file1')
        assert(table_contains(files, FILE2_PATH), 'findFiles(success): missing file2')
        print('findFiles(success) OK')

        -- 6. findFiles (Error - No Dirs)
        print('\n[Test] findFiles - Error (No Dirs)')
        local findRes2 = vibe.files.find({}, {".*\\.cpp$"})
        assert(findRes2:has_error(), 'findFiles(error/no dirs): has_error() failed')
        assert(contains(findRes2:error(), 'No start directories provided'), 'findFiles(error/no dirs): message mismatch')
        print('findFiles(error/no dirs) OK')

        -- 7. findFiles (Error - No Patterns)
        print('\n[Test] findFiles - Error (No Patterns)')
        local findRes3 = vibe.files.find({FIND_DIR1_PATH}, {})
        assert(findRes3:has_error(), 'findFiles(error/no patterns): has_error() failed')
        assert(contains(findRes3:error(), 'No patterns provided'), 'findFiles(error/no patterns): message mismatch')
        print('findFiles(error/no patterns) OK')

        -- 8. parseCpp (Success)
        print('\n[Test] parseCpp - Success')
        local parseRes1 = vibe.cpp.parse(CPP_SOURCE)
        assert(parseRes1:has_value(), 'parseCpp(success): has_value() failed')
        local ast = parseRes1:value()
        assert(type(ast) == 'userdata', 'parseCpp(success): value() type mismatche for real')
        -- assert(type(ast) == 'userdata' and tostring(ast):find('AST') ~= nil, 'parseCpp(success): value() type mismatch')
        -- Basic check on AST structure
        local rootNode = ast:rootNode()
        assert(type(rootNode) == 'userdata' and tostring(rootNode):find('Node') ~= nil, 'parseCpp(success): rootNode type mismatch')
        assert(rootNode:type() == 'translation_unit', 'parseCpp(success): rootNode type name mismatch')
        print('parseCpp(success) OK')

        -- 8a. Node:query
        print('\n[Test] Node:query')
        local queryRes = rootNode:query('(function_definition declarator: (_) @declarator) @definition')
        assert(queryRes:has_value(), 'query(success): ' .. (queryRes:has_error() and queryRes:error() or ''))
        local queryMatches = queryRes:value()
        assert(#queryMatches > 0, 'query(success): expected at least one match')
        assert(queryMatches[1].definition:type() == 'function_definition', 'query(success): capture by name')
        assert(queryMatches[1].declarator ~= nil, 'query(success): second capture missing')
        local again = rootNode:query('(function_definition declarator: (_) @declarator) @definition'):value()
        assert(#again == #queryMatches, 'query(cached): repeated query changed results')
        local badQuery = rootNode:query('(function_definition')
        assert(badQuery:has_error() and contains(badQuery:error(), 'offset'), 'query(error): offset missing')
        local predicate = rootNode:query('((identifier) @id (#eq? @id "main"))')
        assert(predicate:has_error() and contains(predicate:error(), 'predicates'), 'query(error): predicates')
        print('Node:query OK')

        -- 9. parseCpp (Error - Invalid Syntax)
        print('\n[Test] parseCpp - Error (Invalid Syntax)')
        local parseRes2 = vibe.cpp.parse(INVALID_CPP_SOURCE)
        assert(parseRes2:has_value(), 'parseCpp(error): has_value() should be true (AST contains errors)')
        local ast_err = parseRes2:value()
        local root_err = ast_err:rootNode()
        assert(root_err:hasError(), 'parseCpp(error): root node should indicate error')
        print('parseCpp(error/syntax) OK') -- Tree-sitter still produces a tree, but marks errors

        -- 10. parseCpp (Error - Empty String)
        print('\n[Test] parseCpp - Error (Empty String)')
        local parseRes3 = vibe.cpp.parse("")
        assert(parseRes3:has_error(), 'parseCpp(error/empty): has_error() failed')
        assert(contains(parseRes3:error(), 'Cannot parse empty source string'), 'parseCpp(error/empty): message mismatch')
        print('parseCpp(error/empty) OK')

        -- 11. extractContext (Success)
        print('\n[Test] extractContext - Success')
        local ctxRes1 = vibe.context.extract(CPP_SOURCE)
        assert(ctxRes1:has_value(), 'extractContext(success): has_value() failed')
        local ctx1 = ctxRes1:value()
        assert(type(ctx1) == 'table', 'extractContext(success): value() type mismatch')
        -- Check for expected structure (adjust based on actual Context output)
        assert(type(ctx1.functions) == 'table' and table_length(ctx1.functions) > 0, 'extractContext(success): missing functions table')
        assert(ctx1.functions[1].name == '::simpleFunc', 'extractContext(success): function name mismatch')
        assert(contains(ctx1.functions[1].documentation.brief, 'simple function'), 'extractContext(success): brief description mismatch')
        print('extractContext(success) OK')

        -- 12. extractContext (Error - Empty String)
        print('\n[Test] extractContext - Error (Empty String)')
        local ctxRes2 = vibe.context.extract("")
        assert(ctxRes2:has_error(), 'extractContext(error/empty): has_error() failed')
        assert(contains(ctxRes2:error(), 'Cannot extract context from empty source string'), 'extractContext(error/empty): message mismatch')
        print('extractContext(error/empty) OK')

        -- 13. extractContext (Error - AST Input - Currently Not Supported)
        print('\n[Test] extractContext - Error (AST Input)')
        local parseResForCtx = vibe.cpp.parse(CPP_SOURCE)
        if parseResForCtx:has_value() then
            local astForCtx = parseResForCtx:value()
            local ctxRes3 = vibe.context.extract(astForCtx)
            assert(ctxRes3:has_error(), 'extractContext(error/ast): has_error() failed')
            assert(contains(ctxRes3:error(), 'requires the source code string'), 'extractContext(error/ast): message mismatch')
            print('extractContext(error/ast) OK')
        else
            print('extractContext(error/ast) SKIPPED - prerequisite parseCpp failed')
        end

        -- 16. renderTemplate (Success)
        print('\n[Test] renderTemplate - Success')
        local renderRes1 = vibe.templates.render(TEMPLATE_CONTENT, { item = "test_value" })
        assert(renderRes1:has_value(), 'renderTemplate(success): has_value() failed')
        assert(renderRes1:value() == RENDERED_CONTENT, 'renderTemplate(success): content mismatch')
        print('renderTemplate(success) OK')

        -- 17. renderTemplate (Error - Syntax Error)
        print('\n[Test] renderTemplate - Error (Syntax)')
        local renderRes2 = vibe.templates.render("Hello {{ name", { name = "world" })
        assert(renderRes2:has_error(), 'renderTemplate(error/syntax): has_error() failed')
        assert(contains(renderRes2:error(), 'rendering template string'), 'renderTemplate(error/syntax): message mismatch')
        print('renderTemplate(error/syntax) OK')

        -- 18. renderTemplateFile (Success)
        print('\n[Test] renderTemplateFile - Success')
        local renderFileRes1 = vibe.templates.renderFile(TEMPLATE_FILE_PATH, { name = "Lua" })
        assert(renderFileRes1:has_value(), 'renderTemplateFile(success): has_value() failed')
        assert(renderFileRes1:value() == "Hello Lua!", 'renderTemplateFile(success): content mismatch')
        print('renderTemplateFile(success) OK')

        -- 19. renderTemplateFile (Error - File Not Found)
        print('\n[Test] renderTemplateFile - Error (Not Found)')
        local renderFileRes2 = vibe.templates.renderFile(NON_EXISTENT_FILE_PATH, { name = "Fail" })
        assert(renderFileRes2:has_error(), 'renderTemplateFile(error/notfound): has_error() failed')
        assert(contains(renderFileRes2:error(), 'Failed to open file'), 'renderTemplateFile(error/notfound): message mismatch')
        print('renderTemplateFile(error/notfound) OK')

        -- 20. processSources (Success)
        print('\n[Test] processSources - Success')
        local procRes1 = vibe.context.process({FILE1_PATH, FILE2_PATH})
        assert(procRes1:has_value(), 'processSources(success): has_value() failed')
        local procCtx1 = procRes1:value()
        assert(type(procCtx1) == 'table', 'processSources(success): value() type mismatch')
        -- Check if context seems merged (e.g., contains elements from both files if applicable)
        -- This depends heavily on the scanner output and merger logic.
        -- For now, just check it's a non-empty table.
        assert(table_length(procCtx1) > 0, 'processSources(success): context seems empty')
        print('processSources(success) OK')

        -- 21. processSources (Error - Includes Non-existent File)
        print('\n[Test] processSources - Error (File Not Found)')
        local procRes2 = vibe.context.process({FILE1_PATH, NON_EXISTENT_FILE_PATH})
        assert(procRes2:has_error(), 'processSources(error/notfound): has_error() failed')
        assert(contains(procRes2:error(), 'Error reading file'), 'processSources(error/notfound): message mismatch')
        print('processSources(error/notfound) OK')

        -- 22. processSources (Error - Empty List)
        print('\n[Test] processSources - Error (Empty List)')
        local procRes3 = vibe.context.process({})
        assert(procRes3:has_error(), 'processSources(error/empty): has_error() failed')
        assert(contains(procRes3:error(), 'No source files provided'), 'processSources(error/empty): message mismatch')
        print('processSources(error/empty) OK')

        print('\n--- Lua Script Completed Successfully ---')
        return true -- Indicate success
    )LUA";

    spdlog::info("Executing Lua test script...");

    // Lua causes false positives
    auto const result = [&] __attribute__((no_sanitize("address", "leak"))) {
        return lua_.safe_script(luaScript, [](lua_State*, sol::protected_function_result pfr) {
            sol::error const err = pfr;
            spdlog::error("!! Lua Script Error: {}", err.what());

            return pfr;
        });
    }();

    ASSERT_TRUE(result.valid());
    ASSERT_EQ(result.get_type(), sol::type::boolean);
    ASSERT_TRUE(result.get<bool>());

    spdlog::info("Lua test script finished successfully.");
}

// --- C++ Interaction Tests for Each API Function ---

TEST_F(LuaApiTest, CppInteraction_ReadFile)
{
    std::string const fileContent = "Content for C++ readFile test.";
    fs::path const testFile = tempFs_.createFile("cpp_read_test.txt", fileContent);
    fs::path const nonExistentFile = tempFs_.root() / "cpp_non_existent.txt";

    sol::table vibe = getVibeTable();
    sol::function const readFileFunc = vibe["files"]["read"];
    ASSERT_TRUE(readFileFunc.valid());

    sol::object const resultSuccessObj = readFileFunc(testFile.string());
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    EXPECT_EQ(getLuaValue<std::string>(resultSuccessObj), fileContent);
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    sol::object const resultErrorObj = readFileFunc(nonExistentFile.string());
    ASSERT_TRUE(isLuaError(resultErrorObj, "Failed to open file"));
    EXPECT_NE(getLuaErrorString(resultErrorObj).find("Failed to open file"), std::string::npos);
    ASSERT_THROW(getLuaValueObject(resultErrorObj), std::runtime_error);
}

TEST_F(LuaApiTest, CppInteraction_WriteFile)
{
    std::string const writeContent = "Content from C++ writeFile test.";
    fs::path const testFile = tempFs_.root() / "cpp_write_test.txt";
    fs::path const invalidPath = tempFs_.root();  // Cannot write to a directory

    sol::table vibe = getVibeTable();
    sol::function const writeFileFunc = vibe["files"]["write"];
    ASSERT_TRUE(writeFileFunc.valid());

    sol::object const resultSuccessObj = writeFileFunc(testFile.string(), writeContent);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    EXPECT_EQ(readFileContent(testFile), writeContent);

    // Check it's void success (throws on value(), has_value() is true)
    EXPECT_THROW(getLuaValueObject(resultSuccessObj), std::runtime_error);
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    // Error Case (Writing to a directory)
    sol::object const resultErrorObj = writeFileFunc(invalidPath.string(), "should fail");
    ASSERT_TRUE(isLuaError(resultErrorObj, "Failed to open file for writing"));
    EXPECT_NE(getLuaErrorString(resultErrorObj).find("Failed to open file for writing"), std::string::npos);
    ASSERT_THROW(getLuaValueObject(resultErrorObj), std::runtime_error);
}

TEST_F(LuaApiTest, ParallelTemplateRenderAndFileWrite)
{
    sol::table vibe = getVibeTable();
    sol::function const writeFiles = vibe["files"]["writeAll"];
    sol::function const renderTemplates = vibe["templates"]["renderAll"];
    auto const output = tempFs_.root() / "site";
    auto const templatePath = tempFs_.createFile("parallel-template.txt", "Hello {{ name }}!");
    sol::table data = lua_.create_table();
    data[1] = lua_.create_table_with("name", "A");
    data[2] = lua_.create_table_with("name", "B");
    auto const rendered = renderTemplates(templatePath.string(), data);
    ASSERT_TRUE(isLuaSuccess(rendered));
    auto const strings = getLuaValue<sol::table>(rendered);
    sol::table writes = lua_.create_table();
    writes[1] = lua_.create_table_with("path", (output / "a.txt").string(), "content", strings.get<std::string>(1));
    writes[2] = lua_.create_table_with("path", (output / "b.txt").string(), "content", strings.get<std::string>(2));
    ASSERT_TRUE(isLuaSuccess(writeFiles(writes)));
    EXPECT_EQ(readFileContent(output / "a.txt"), "Hello A!");
    EXPECT_EQ(readFileContent(output / "b.txt"), "Hello B!");
}

TEST_F(LuaApiTest, CppInteraction_FindFiles)
{
    fs::path const dir1 = tempFs_.createDir("ff_dir1");
    fs::path const dir2 = tempFs_.createDir("ff_dir2");
    fs::path const file1 = tempFs_.createFile("ff_dir1/a.cpp", "");
    fs::path const file2 = tempFs_.createFile("ff_dir2/b.hpp", "");
    tempFs_.createFile("ff_dir1/c.txt", "");  // Ignored file

    sol::table vibe = getVibeTable();
    sol::function const findFilesFunc = vibe["files"]["find"];
    ASSERT_TRUE(findFilesFunc.valid());

    sol::table const dirs = lua_.create_table_with(1, dir1.string(), 2, dir2.string());
    sol::table const patterns = lua_.create_table_with(1, ".*\\.cpp", 2, ".*\\.hpp");
    sol::table const emptyTable = lua_.create_table();

    sol::object const resultSuccessObj = findFilesFunc(dirs, patterns);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    std::vector<std::string> expectedFiles = {
        fs::absolute(file1).string(),
        fs::absolute(file2).string(),
    };
    std::ranges::sort(expectedFiles);
    EXPECT_EQ(getLuaValue<std::vector<std::string>>(resultSuccessObj), expectedFiles);
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    sol::object const resultErrorNoDirs = findFilesFunc(emptyTable, patterns);
    ASSERT_TRUE(isLuaError(resultErrorNoDirs, "No start directories provided"));
    ASSERT_THROW(getLuaValueObject(resultErrorNoDirs), std::runtime_error);

    sol::object const resultErrorNoPatterns = findFilesFunc(dirs, emptyTable);
    ASSERT_TRUE(isLuaError(resultErrorNoPatterns, "No patterns provided"));
    ASSERT_THROW(getLuaValueObject(resultErrorNoPatterns), std::runtime_error);
}

TEST_F(LuaApiTest, CppInteraction_ParseCpp)
{
    std::string const validSource = "int main() { return 0; }";
    std::string const invalidSource = "int main() { return 0";  // Missing brace
    std::string const emptySource;

    sol::table vibe = getVibeTable();
    sol::function const parseCppFunc = vibe["cpp"]["parse"];
    ASSERT_TRUE(parseCppFunc.valid());

    sol::object const resultSuccessObj = parseCppFunc(validSource);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    sol::object const astObj = getLuaValueObject(resultSuccessObj);
    ASSERT_TRUE(astObj.is<std::shared_ptr<ts::Tree>>());
    auto const tree = astObj.as<std::shared_ptr<ts::Tree>>();
    ASSERT_FALSE(tree->rootNode().isNull());
    ASSERT_FALSE(tree->rootNode().hasError());
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    // Success Case (Invalid Syntax - still returns an AST)
    sol::object const resultInvalidSyntaxObj = parseCppFunc(invalidSource);
    ASSERT_TRUE(isLuaSuccess(resultInvalidSyntaxObj));  // Function succeeds, returns AST
    sol::object const astErrObj = getLuaValueObject(resultInvalidSyntaxObj);
    ASSERT_TRUE(astErrObj.is<std::shared_ptr<ts::Tree>>());
    auto const treeErr = astErrObj.as<std::shared_ptr<ts::Tree>>();
    ASSERT_FALSE(treeErr->rootNode().isNull());
    ASSERT_TRUE(treeErr->rootNode().hasError());
    ASSERT_THROW(getLuaErrorString(resultInvalidSyntaxObj), std::runtime_error);

    sol::object const resultErrorObj = parseCppFunc(emptySource);
    ASSERT_TRUE(isLuaError(resultErrorObj, "Cannot parse empty source string"));
    ASSERT_THROW(getLuaValueObject(resultErrorObj), std::runtime_error);
}

TEST_F(LuaApiTest, CppInteraction_ExtractContext)
{
    std::string const source = "/// @brief Test\nvoid func();";
    std::string const emptySource;

    sol::table vibe = getVibeTable();
    sol::function const extractContextFunc = vibe["context"]["extract"];
    ASSERT_TRUE(extractContextFunc.valid());

    sol::object const resultSuccessObj = extractContextFunc(source);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    sol::object const ctxObj = getLuaValueObject(resultSuccessObj);
    ASSERT_TRUE(ctxObj.is<sol::table>());
    sol::table ctxTable = ctxObj.as<sol::table>();
    ASSERT_TRUE(ctxTable["functions"].valid());
    ASSERT_EQ(ctxTable["functions"].get_type(), sol::type::table);
    ASSERT_GT(ctxTable["functions"].get<sol::table>().size(), 0);
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    sol::object const resultErrorEmpty = extractContextFunc(emptySource);
    ASSERT_TRUE(isLuaError(resultErrorEmpty, "Cannot extract context from empty source string"));
    ASSERT_THROW(getLuaValueObject(resultErrorEmpty), std::runtime_error);

    // Error Case (AST Input - Not Supported)
    sol::function const parseCppFunc = vibe["cpp"]["parse"];
    ASSERT_TRUE(parseCppFunc.valid());
    sol::object const parseResult = parseCppFunc(source);
    ASSERT_TRUE(isLuaSuccess(parseResult));
    sol::object const astObj = getLuaValueObject(parseResult);

    sol::object const resultErrorAst = extractContextFunc(astObj);
    ASSERT_TRUE(isLuaError(resultErrorAst, "requires the source code string"));
    ASSERT_THROW(getLuaValueObject(resultErrorAst), std::runtime_error);
}

TEST_F(LuaApiTest, CppInteraction_MergeContexts)
{
    sol::table const ctx1 = lua_.create_table_with("name", "ctx1", "value", 1);
    sol::table const ctx2 = lua_.create_table_with("name", "ctx2", "value", 2);
    sol::table const contextList = lua_.create_table_with(1, ctx1, 2, ctx2);
    sol::table const emptyList = lua_.create_table();

    sol::table vibe = getVibeTable();
    sol::function const mergeContextsFunc = vibe["context"]["merge"];
    ASSERT_TRUE(mergeContextsFunc.valid());

    // Success Case (Limited - returns first context)
    sol::object const resultSuccessObj = mergeContextsFunc(contextList);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    sol::object const mergedCtxObj = getLuaValueObject(resultSuccessObj);
    ASSERT_TRUE(mergedCtxObj.is<sol::table>());
    sol::table mergedCtxTable = mergedCtxObj.as<sol::table>();

    // Check if it's the first context (current behavior)
    EXPECT_EQ(mergedCtxTable["name"].get<std::string>(), "ctx1");
    EXPECT_EQ(mergedCtxTable["value"].get<int>(), 1);
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    sol::object const resultErrorEmpty = mergeContextsFunc(emptyList);
    ASSERT_TRUE(isLuaError(resultErrorEmpty, "Input context list is empty"));
    ASSERT_THROW(getLuaValueObject(resultErrorEmpty), std::runtime_error);
}

TEST_F(LuaApiTest, CppInteraction_RenderTemplate)
{
    std::string const templateStr = "Hello {{ name }}!";
    std::string const invalidTemplateStr = "Hello {{ name";
    sol::table const data = lua_.create_table_with("name", "C++ Test");
    sol::table const emptyData = lua_.create_table();

    sol::table vibe = getVibeTable();
    sol::function const renderTemplateFunc = vibe["templates"]["render"];
    ASSERT_TRUE(renderTemplateFunc.valid());

    sol::object const resultSuccessObj = renderTemplateFunc(templateStr, data);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    EXPECT_EQ(getLuaValue<std::string>(resultSuccessObj), "Hello C++ Test!");
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    // Success Case (Missing key, renders empty string for it)
    sol::object const resultMissingKey = renderTemplateFunc(templateStr, emptyData);
    ASSERT_TRUE(isLuaError(
        resultMissingKey,
        "Error rendering template string: [inja.exception.render_error] (at 1:10) variable 'name' "
        "not found"
    ));
    ASSERT_THROW(getLuaValueObject(resultMissingKey), std::runtime_error);

    sol::object const resultErrorSyntax = renderTemplateFunc(invalidTemplateStr, data);
    ASSERT_TRUE(isLuaError(
        resultErrorSyntax,
        "Error rendering template string: [inja.exception.parser_error] (at 1:14) expected "
        "expression close, got "
        "'<eof>'"
    ));
    ASSERT_THROW(getLuaValueObject(resultErrorSyntax), std::runtime_error);
}

TEST_F(LuaApiTest, FrozenTableKeepsSnapshotUntilRefreshed)
{
    sol::table vibe = getVibeTable();
    sol::function const freeze = vibe["templates"]["freeze"];
    sol::function const render = vibe["templates"]["render"];
    sol::table sourcePages = lua_.create_table_with("original", "sources/1.html");
    sol::table data = lua_.create_table();
    data["sourcePages"] = freeze(sourcePages);

    sourcePages["later"] = "sources/2.html";
    sourcePages["original"] = "sources/3.html";
    auto const first = render("{{ sourcePages.original }}", data);
    ASSERT_TRUE(isLuaSuccess(first));
    EXPECT_EQ(getLuaValue<std::string>(first), "sources/1.html");

    data["sourcePages"] = freeze(sourcePages);
    auto const refreshed = render("{{ sourcePages.later }}", data);
    ASSERT_TRUE(isLuaSuccess(refreshed));
    EXPECT_EQ(getLuaValue<std::string>(refreshed), "sources/2.html");
    auto const updated = render("{{ sourcePages.original }}", data);
    ASSERT_TRUE(isLuaSuccess(updated));
    EXPECT_EQ(getLuaValue<std::string>(updated), "sources/3.html");
}

TEST_F(LuaApiTest, CppInteraction_RenderTemplateFile)
{
    std::string const templateContent = "File: {{ item }}.";
    fs::path const templateFile = tempFs_.createFile("cpp_template.txt", templateContent);
    fs::path const nonExistentFile = tempFs_.root() / "non_existent_template.txt";
    sol::table const data = lua_.create_table_with("item", "Success");

    sol::table vibe = getVibeTable();
    sol::function const renderFileFunc = vibe["templates"]["renderFile"];
    ASSERT_TRUE(renderFileFunc.valid());

    sol::object const resultSuccessObj = renderFileFunc(templateFile.string(), data);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    EXPECT_EQ(getLuaValue<std::string>(resultSuccessObj), "File: Success.");
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    sol::object const resultErrorNotFound = renderFileFunc(nonExistentFile.string(), data);
    ASSERT_TRUE(isLuaError(resultErrorNotFound, "Failed to open file"));
    ASSERT_THROW(getLuaValueObject(resultErrorNotFound), std::runtime_error);

    fs::path const badTemplateFile = tempFs_.createFile("cpp_bad_template.txt", "File: {{ item");
    sol::object const resultErrorSyntax = renderFileFunc(badTemplateFile.string(), data);
    ASSERT_TRUE(isLuaError(
        resultErrorSyntax,
        "Error rendering template string: [inja.exception.parser_error] (at 1:14) expected "
        "expression close, got "
        "'<eof>'"
    ));
    ASSERT_THROW(getLuaValueObject(resultErrorSyntax), std::runtime_error);
}

TEST_F(LuaApiTest, CachedTemplateFileRendersWithCurrentData)
{
    auto const path = tempFs_.createFile("cached.html", "Hello {{ name }}!");
    sol::function const render = getVibeTable()["templates"]["renderCached"];
    ASSERT_TRUE(render.valid());
    auto const first = render(path.string(), lua_.create_table_with("name", "first"));
    auto const second = render(path.string(), lua_.create_table_with("name", "second"));
    ASSERT_TRUE(isLuaSuccess(first));
    ASSERT_TRUE(isLuaSuccess(second));
    EXPECT_EQ(getLuaValue<std::string>(first), "Hello first!");
    EXPECT_EQ(getLuaValue<std::string>(second), "Hello second!");
}

TEST_F(LuaApiTest, CachedTemplateFileRefreshesFrozenData)
{
    auto const path = tempFs_.createFile("cached-frozen.html", "{{ sourcePages.original }}");
    sol::table vibe = getVibeTable();
    sol::function const render = vibe["templates"]["renderCached"];
    sol::function const freeze = vibe["templates"]["freeze"];
    sol::table pages = lua_.create_table_with("original", "first.html");
    sol::table data = lua_.create_table();
    data["sourcePages"] = freeze(pages);
    auto const first = render(path.string(), data);
    pages["original"] = "second.html";
    auto const unchanged = render(path.string(), data);
    data["sourcePages"] = freeze(pages);
    auto const refreshed = render(path.string(), data);
    ASSERT_TRUE(isLuaSuccess(first));
    ASSERT_TRUE(isLuaSuccess(unchanged));
    ASSERT_TRUE(isLuaSuccess(refreshed));
    EXPECT_EQ(getLuaValue<std::string>(first), "first.html");
    EXPECT_EQ(getLuaValue<std::string>(unchanged), "first.html");
    EXPECT_EQ(getLuaValue<std::string>(refreshed), "second.html");
}

TEST_F(LuaApiTest, CachedTemplateFileClearsAbsentFields)
{
    auto const path =
        tempFs_.createFile("cached-optional.html", "{% if exists(\"extra\") %}yes{% else %}no{% endif %}");
    sol::function const render = getVibeTable()["templates"]["renderCached"];
    auto const withField = render(path.string(), lua_.create_table_with("extra", true));
    auto const withoutField = render(path.string(), lua_.create_table());
    ASSERT_TRUE(isLuaSuccess(withField));
    ASSERT_TRUE(isLuaSuccess(withoutField));
    EXPECT_EQ(getLuaValue<std::string>(withField), "yes");
    EXPECT_EQ(getLuaValue<std::string>(withoutField), "no");
}

TEST_F(LuaApiTest, CppInteraction_ProcessSources)
{
    fs::path const file1 = tempFs_.createFile("ps_file1.cpp", "/// @brief F1\nvoid f1();");
    fs::path const file2 = tempFs_.createFile("ps_file2.hpp", "/// @brief F2\nvoid f2();");
    fs::path const nonExistentFile = tempFs_.root() / "ps_non_existent.cpp";
    fs::path const emptyFile = tempFs_.createFile("ps_empty.cpp", "");

    sol::table vibe = getVibeTable();
    sol::function const processSourcesFunc = vibe["context"]["process"];
    ASSERT_TRUE(processSourcesFunc.valid());

    sol::table const filesOk = lua_.create_table_with(1, file1.string(), 2, file2.string());
    sol::table const filesWithError = lua_.create_table_with(1, file1.string(), 2, nonExistentFile.string());
    sol::table const filesWithEmpty = lua_.create_table_with(1, file1.string(), 2, emptyFile.string());
    sol::table const emptyList = lua_.create_table();

    sol::object const resultSuccessObj = processSourcesFunc(filesOk);
    ASSERT_TRUE(isLuaSuccess(resultSuccessObj));
    sol::object const ctxObj = getLuaValueObject(resultSuccessObj);
    ASSERT_TRUE(ctxObj.is<sol::table>());
    sol::table ctxTable = ctxObj.as<sol::table>();

    // Check if context seems merged (e.g., contains functions from both files)
    ASSERT_TRUE(ctxTable["functions"].valid() && ctxTable["functions"].is<sol::table>());
    ASSERT_EQ(ctxTable["functions"].get<sol::table>().size(), 2);  // Expecting f1 and f2
    ASSERT_THROW(getLuaErrorString(resultSuccessObj), std::runtime_error);

    // Success Case (Includes empty file, should be skipped)
    sol::object const resultWithEmpty = processSourcesFunc(filesWithEmpty);
    ASSERT_TRUE(isLuaSuccess(resultWithEmpty));
    sol::object const ctxEmptyObj = getLuaValueObject(resultWithEmpty);
    ASSERT_TRUE(ctxEmptyObj.is<sol::table>());
    sol::table ctxEmptyTable = ctxEmptyObj.as<sol::table>();
    ASSERT_TRUE(ctxEmptyTable["functions"].valid() && ctxEmptyTable["functions"].is<sol::table>());
    ASSERT_EQ(ctxEmptyTable["functions"].get<sol::table>().size(), 1);  // Only f1
    ASSERT_THROW(getLuaErrorString(resultWithEmpty), std::runtime_error);

    sol::object const resultErrorNotFound = processSourcesFunc(filesWithError);
    ASSERT_TRUE(isLuaError(resultErrorNotFound, "Error reading file"));
    ASSERT_THROW(getLuaValueObject(resultErrorNotFound), std::runtime_error);

    sol::object const resultErrorEmptyList = processSourcesFunc(emptyList);
    ASSERT_TRUE(isLuaError(resultErrorEmptyList, "No source files provided"));
    ASSERT_THROW(getLuaValueObject(resultErrorEmptyList), std::runtime_error);
}

TEST_F(LuaApiTest, SourceLocations)
{
    std::string const comment = "/** @brief Adds one. */";
    std::string const declaration = "int addOne(int x);";
    std::string const definition = "int addOne(int x) { return x + 1; }";
    std::string const headerSource = std::format("\r\n  {}\r\n  {}", comment, declaration);
    auto const header = tempFs_.createFile("location.hpp", headerSource);
    auto const implementation = tempFs_.createFile("location.cpp", definition);
    lua_["header"] = header.string();
    lua_["implementation"] = implementation.string();
    lua_["headerSource"] = headerSource;
    lua_["commentText"] = comment;
    lua_["declaration"] = declaration;
    lua_["definition"] = definition;

    auto const result = lua_.safe_script(
        R"LUA(
        local vibe = vibe
        local context = vibe.context.process({implementation, header}):value()
        assert(#context.functions == 1)
        local fn = context.functions[1]
        assert(#fn.locations == 2)
        local def, decl = fn.locations[1], fn.locations[2]
        assert(def.file == implementation and decl.file == header)
        assert(def.start.byte == 0 and def["end"].byte == #definition)
        assert(def.start.line == 1 and def.start.column == 1)
        assert(decl.start.line == 3 and decl.start.column == 3)
        assert(headerSource:sub(decl.start.byte + 1, decl["end"].byte) == declaration)

        local doc = fn.documentation.location
        assert(doc.file == header and doc.start.line == 2 and doc.start.column == 3)
        assert(headerSource:sub(doc.start.byte + 1, doc["end"].byte) == commentText)
        local comment = context.comments[1].location
        assert(comment.file == doc.file and comment.start.byte == doc.start.byte)
        assert(comment["end"].byte == doc["end"].byte)
        local owner = context.comments[1].ownerLocation
        assert(owner.file == header and owner.start.byte == decl.start.byte)
        assert(owner["end"].byte == decl["end"].byte)

        local snippet = vibe.context.extract(headerSource):value()
        assert(snippet.functions[1].locations[1].file == nil)
        assert(snippet.functions[1].documentation.location.file == nil)
        local brief = fn.documentation.briefLocation
        assert(brief.file == header and brief.start.line == 2 and brief.start.column == 14)
        assert(headerSource:sub(brief.start.byte + 1, brief["end"].byte) == "Adds one. ")

        local documentedTemplate = "\n    /** @brief Identity.\n"
            .. "     * A description.\n"
            .. "     * @tparam T Value type\n"
            .. "     * @param x Input value\n"
            .. "     * @code{.cpp}\n"
            .. "     * identity(1);\n"
            .. "     * @endcode\n"
            .. "     */\n"
            .. "    template <typename T> T identity(T x) { return x; }"
        local templateDoc = vibe.context.extract(documentedTemplate):value().functions[1].documentation
        local function checkStart(location, line, column, text)
            assert(location.start.line == line and location.start.column == column,
                "unexpected position " .. location.start.line .. ":" .. location.start.column .. " for " .. text)
            assert(documentedTemplate:sub(location.start.byte + 1, location.start.byte + #text) == text)
        end
        checkStart(templateDoc.descriptionLocation, 3, 8, "A description.")
        checkStart(templateDoc.templateParameters[1].location, 4, 8, "@tparam")
        checkStart(templateDoc.parameters[1].location, 5, 8, "@param")
        checkStart(templateDoc.exampleLocations[1], 6, 8, "@code")

        local templated = "template <typename T> T identity(T x) { return x; }"
        local templateContext = vibe.context.extract(templated):value()
        local location = templateContext.functions[1].locations[1]
        assert(templated:sub(location.start.byte + 1, location["end"].byte) == templated)

        local reopened = vibe.context.extract("namespace sample {}\nnamespace sample {}"):value()
        assert(#reopened.namespaces == 1)
        assert(#reopened.namespaces[1].locations == 2)
        assert(reopened.namespaces[1].locations[2].start.line == 2)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, SourceLinkCallbacksPointAtSourceLines)
{
    auto const first =
        tempFs_.createFile("sources/one/shared.hpp", "\r\n/** @brief First. */\r\nint first();\r\n// <script>&\r\n");
    auto const second = tempFs_.createFile("sources/two/shared.hpp", "/** @brief Second. */\nint second();");
    lua_["files"] = lua_.create_table_with(1, first.string(), 2, second.string());
    lua_["sourcePages"] = lua_.create_table_with(first.string(), "one shared.html", second.string(), "two.html");
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process(files):value()
        local html = vibe.templates.render([[
{% for fn in functions %}
{{ sourceLink(fn.locations, sourcePages, fn.name) }}
{{ sourceLinks(fn.documentation.briefLocation, sourcePages, "Brief") }}
{% endfor %}
]], { functions = context.functions, sourcePages = sourcePages }):value()
        assert(html:find('href="one shared.html#L3">::first</a>', 1, true), html)
        assert(html:find('href="two.html#L2">::second</a>', 1, true), html)
        assert(html:find('href="one shared.html#L2">Brief line 2', 1, true), html)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, IncludeDirectivesAreAvailableToScripts)
{
    auto const header = tempFs_.createFile("includes/lib/api.hpp", "int api();\n");
    auto const main = tempFs_.createFile("includes/main.cpp", "#include <vector>\n#include \"lib/api.hpp\"\n");
    lua_["headerFile"] = header.string();
    lua_["mainFile"] = main.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({headerFile, mainFile}):value()
        local scanned
        for _, file in ipairs(context.files) do
            if file.name == mainFile then scanned = file end
        end
        assert(scanned and #scanned.includes == 2)
        local system, project = scanned.includes[1], scanned.includes[2]
        assert(system.path == "vector" and system.isSystem and system.resolved == nil)
        assert(project.path == "lib/api.hpp" and not project.isSystem and project.resolved == headerFile)
        assert(project.location.file == mainFile and project.location.start.line == 2)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ModulesAndCoroutineSignaturesAreAvailableToScripts)
{
    auto const primary = tempFs_.createFile("api.cpp", R"CPP(module;
/** @brief The API interface. */
export module api.net;
export import :client;
import <vector>;
export { struct Request {}; Task fetch() { co_return 1; } }
module :private;
int hidden();
)CPP");
    auto const partition = tempFs_.createFile("client.cpp", "export module api.net:client; import dependency;");
    lua_["primaryFile"] = primary.string();
    lua_["partitionFile"] = partition.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({primaryFile, partitionFile}):value()
        assert(#context.modules == 2 and context.statistics.moduleCount == 2)
        local unit = context.modules[1]
        assert(unit.name == "api.net" and unit.isInterface)
        assert(unit.documentation.brief:find("The API interface.", 1, true))
        assert(unit.locations[1].file == primaryFile and unit.locations[1].start.line == 3)
        assert(unit.globalFragment.start.line == 1 and unit.privateFragment.start.line == 7)
        assert(unit.imports[1].partition == "client" and unit.imports[1].isExported)
        assert(unit.imports[2].header == "<vector>" and unit.imports[2].location.file == primaryFile)
        assert(#unit.exports == 2 and unit.exports[1].declaration:find("struct Request", 1, true))
        assert(unit.exports[2].location.start.line == 6 and unit.exports[2].location.file == primaryFile)
        assert(context.modules[2].partition == "client" and context.modules[2].locations[1].file == partitionFile)
        assert(context.functions[1].name == "::fetch" and context.functions[1].isCoroutine)
        assert(context.functions[1].returnType == "Task" and not context.functions[2].isCoroutine)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, FileDocumentationAndMacrosKeepSourceIdentity)
{
    auto const docs = tempFs_.createFile("overview.hpp", R"CPP(/**
 * @file api.hpp
 * @brief Public API file.
 */
)CPP");
    auto const api = tempFs_.createFile("api.hpp", R"CPP(/** @brief API version. */
#define VERSION 42
#define FEATURE
#define SUM(a, b) ((a) + (b))
#define LOG(fmt, ...) write(fmt, __VA_ARGS__)
)CPP");
    auto const other = tempFs_.createFile("other.hpp", "#define VERSION 42\n");
    lua_["docsFile"] = docs.string();
    lua_["apiFile"] = api.string();
    lua_["otherFile"] = other.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({docsFile, apiFile, otherFile}):value()
        assert(#context.files == 3 and #context.macros == 5)
        local function find(list, matches)
            for _, item in ipairs(list) do
                if matches(item) then return item end
            end
        end
        local file = find(context.files, function(f) return f.name == apiFile end)
        assert(file and file.locations[1].file == apiFile)
        assert(file.documentation.brief == "Public API file.")
        assert(file.documentation.location.file == docsFile)
        local comment = find(context.comments, function(c) return c.fileTarget ~= nil end)
        assert(comment.ownerLocation.file == apiFile and comment.fileTarget == "api.hpp")
        local function macro(name, path)
            return find(context.macros, function(m) return m.name == name and m.locations[1].file == path end)
        end
        local version = macro("VERSION", apiFile)
        assert(version.replacement == "42" and version.locations[1].start.line == 2)
        assert(version.documentation.brief:find("API version.", 1, true))
        assert(macro("VERSION", otherFile).replacement == "42")
        assert(macro("FEATURE", apiFile).replacement == "")
        local sum = macro("SUM", apiFile)
        assert(sum.isFunctionLike and sum.parameters[2] == "b")
        assert(macro("LOG", apiFile).parameters[2] == "...")
        assert(context.statistics.fileCount == 3 and context.statistics.macroCount == 5)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, DirectiveOnlyFileAndTodoCommentsArePreserved)
{
    auto const file = tempFs_.createFile("todo.hpp", R"CPP(/** @file */
struct Record {
    /** @todo Use a domain-specific type instead. */
    int value;
};
)CPP");
    lua_["todoFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({todoFile}):value()
        assert(#context.files == 1 and context.files[1].documentation)
        assert(#context.variables == 1)
        local tags = context.variables[1].documentation.tags
        assert(#tags == 1 and tags[1].kind == "todo")
        assert(tags[1].description == "Use a domain-specific type instead.")
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, NodesKeepTheirTreeAliveAfterTheAstIsCollected)
{
    auto const result = lua_.safe_script(
        R"LUA(
        local source = 'namespace n { struct S { int a; void f(int x) { if (x) { g(x); } } }; }'
        -- Keep only nodes: the AST and its Result are garbage as soon as this line ends.
        local root = vibe.cpp.parse(source):value():rootNode()
        local field = root:query('(field_declaration) @field'):value()[1].field
        local call = root:query('(call_expression) @call'):value()[1].call
        collectgarbage('collect')
        -- Allocate other trees so that freed memory would be reused.
        local churn = {}
        for i = 1, 2000 do churn[i] = vibe.cpp.parse('int v' .. i .. ';'):value() end
        churn = nil
        collectgarbage('collect')

        assert(root:type() == 'translation_unit')
        assert(field:text(source) == 'int a;')
        assert(call:text(source) == 'g(x)')
        assert(field:parent():type() == 'field_declaration_list')
        local depth, node = 0, call
        while node do
            depth = depth + 1
            node = node:parent()
        end
        assert(depth > 5 and depth < 20, 'parent chain should end at the root, got ' .. depth)
        assert(root:namedChild(0):parent() == root, 'nodes from the same tree compare equal')
        assert(root:namedChild(0):nextSibling() == nil)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, TemplateParametersSpecializationsAndGuides)
{
    auto const file = tempFs_.createFile(
        "templates.hpp",
        R"CPP(template<class T, typename = void, int N = 4, class... Ts> struct Pack {};
template<template<class> class Container, int... N> struct Uses {};
template<class T> struct Box {};
template<> struct Box<int> {};
template<class T> struct Box<T*> {};
template struct Box<double>;
template<class T> Box(T) -> Box<T>;
template<class T> T id(T);
template int id<int>(int);
template<Small T> void inspect(T);
template<Large T> void inspect(T);)CPP"
    );
    lua_["templateFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({templateFile}):value()
        assert(#context.structs == 6 and #context.functions == 5)
        local pack = context.structs[1].templateParameters
        assert(#pack == 4 and pack[2].name == "" and pack[2].defaultValue == "void")
        assert(pack[3].defaultValue == "4" and pack[4].name == "Ts" and pack[4].isPack)
        local uses = context.structs[2].templateParameters
        assert(uses[1].kind == "template" and #uses[1].templateParameters == 1)
        assert(uses[2].type == "int" and uses[2].isPack)
        assert(context.structs[3].templateKind == "primary")
        assert(context.structs[4].templateKind == "explicit-specialization")
        assert(context.structs[5].templateKind == "partial-specialization")
        assert(context.structs[6].templateKind == "explicit-instantiation")
        assert(context.structs[6].locations[1].start.line == 6)
        local guide = context.functions[1]
        assert(guide.isDeductionGuide and guide.returnType == "Box<T>")
        assert(guide.locations[1].file == templateFile and guide.locations[1].start.line == 7)
        assert(context.functions[3].templateKind == "explicit-instantiation")
        assert(context.functions[4].templateParameters[1].type == "Small")
        assert(context.functions[5].templateParameters[1].type == "Large")
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, OutOfClassDefinitionsFriendsLabelsAndInternalDocumentation)
{
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.extract([[
namespace n { struct I {}; struct A { friend bool operator==(I const&, I const&) { return true; } }; }
/**
 * @brief Uses @ref n::A "the A" and @ref n::A.
 * @internal Notes for maintainers.
 */
int n::B::f() const { return 1; }
]]):value()
        local friend, definition = context.functions[1], context.functions[2]
        assert(friend.name == "::n::operator==" and friend.declaringRecord == "::n::A")
        assert(friend.qualifiedOwner == "" and not friend.isConst)
        assert(definition.name == "::n::B::f" and definition.qualifiedOwner == "::n::B" and definition.isConst)
        local doc = definition.documentation
        assert(doc.isInternal and not doc.description and doc.brief:find("Uses", 1, true))
        assert(doc.briefReferences[1].label == "the A" and doc.briefReferences[1].hasExplicitLabel)
        assert(doc.briefReferences[2].label == "n::A" and doc.briefReferences[2].hasExplicitLabel == nil)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, CallableSpecifiersAndComplexDeclarators)
{
    auto const file = tempFs_.createFile("callables.hpp", R"CPP(struct Value {
    [[nodiscard]] explicit operator bool() const noexcept;
    explicit(false) constexpr Value(int x);
    Value() = delete;
    Value(Value&&) noexcept = default;
    consteval int compile(int x) { return x; }
};
[[nodiscard, deprecated("old")]] int format(int count, ...);
int format(int count);
template<class... Ts> void visit(Ts&&... args);
int (*factory())(int);
int (*callback)(int);)CPP");
    lua_["callableFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({callableFile}):value()
        local conversion, deleted, defaulted, constexpr, consteval
        for _, member in ipairs(context.memberFunctions) do
            if member.isConversion then conversion = member end
            if member.isDeleted then deleted = member end
            if member.isDefaulted then defaulted = member end
            if member.isConstexpr then constexpr = member end
            if member.isConsteval then consteval = member end
        end
        assert(conversion.name == "operator bool" and conversion.returnType == "bool")
        assert(conversion.isConst and conversion.exceptionSpecification == "noexcept")
        assert(conversion.explicitSpecifier == "explicit" and conversion.attributes[1] == "[[nodiscard]]")
        assert(conversion.locations[1].file == callableFile and conversion.locations[1].start.line == 2)
        assert(deleted.isConstructor and defaulted.isConstructor)
        assert(constexpr.explicitSpecifier == "explicit(false)" and consteval.returnType == "int")
        assert(#context.functions == 4 and context.functions[1].isVariadic)
        assert(context.functions[1].attributes[1]:find("deprecated", 1, true))
        assert(not context.functions[2].isVariadic)
        assert(context.functions[3].parameters[1].type == "Ts&&...")
        assert(context.functions[4].returnType == "int(*)(int)")
        assert(#context.variables == 1 and context.variables[1].name == "::callback")
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ContractTagsExposeDirectionsDescriptionsAndLocations)
{
    std::string const source =
        "/// @brief Reads the input.\n"
        "/// @param[in] input The input.\n"
        "/// @returns The read value.\n"
        "/// @retval 0 No input.\n"
        "/// \\throws Failure Input is invalid.\n"
        "///   The original value is preserved.\n"
        "/// @warning May be slow.\n"
        "int read(int input);\n";
    auto const file = tempFs_.createFile("contract.hpp", source);
    lua_["contractFile"] = file.string();
    lua_["contractSource"] = source;
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({contractFile}):value()
        local doc = context.functions[1].documentation
        assert(doc.parameters[1].name == "input" and doc.parameters[1].direction == "in")
        assert(doc.parameters[1].location.file == contractFile and doc.parameters[1].location.start.line == 2)
        assert(#doc.tags == 4)
        assert(doc.tags[1].kind == "return" and doc.tags[1].description == "The read value.")
        assert(doc.tags[2].kind == "retval" and doc.tags[2].name == "0")
        local exception = doc.tags[3]
        assert(exception.kind == "throws" and exception.name == "Failure")
        assert(exception.description == "Input is invalid.\nThe original value is preserved.")
        assert(exception.location.file == contractFile and exception.location.start.line == 5)
        assert(exception.location.start.column == 5 and exception.location["end"].line == 6)
        assert(contractSource:sub(exception.location.start.byte + 1, exception.location.start.byte + 7) == "\\throws")
        assert(doc.tags[4].kind == "warning")
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, LineAndBangDocumentationPreserveHostCoordinates)
{
    std::string const source =
        "  /// @brief Reads a value.\r\n"
        "  //! Additional details.\r\n"
        "  ///\r\n"
        "  /// @param value The input.\r\n"
        "  int read(int value);\r\n"
        "  /*! @brief Block documentation. */\r\n"
        "  int configured;\r\n"
        "  int state; /*!< @brief Current state. */\r\n"
        "  enum Mode { fast, ///< @brief Fast.\r\n"
        "              slow  //!< @brief Slow.\r\n"
        "  };\r\n";
    auto const file = tempFs_.createFile("comment-forms.hpp", source);
    lua_["commentFile"] = file.string();
    lua_["commentSource"] = source;
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({commentFile}):value()
        assert(#context.comments == 5 and #context.functions == 1)
        local group = context.comments[1]
        assert(group.location.file == commentFile and group.location.start.column == 3)
        assert(group.location["end"].line == 4 and group.ownerLocation.start.line == 5)
        assert(commentSource:sub(group.location.start.byte + 1, group.location["end"].byte) == group.text)
        local documentation = context.functions[1].documentation
        local parameter = documentation.parameters[1].location
        assert(parameter.file == commentFile and parameter.start.line == 4 and parameter.start.column == 7)
        assert(commentSource:sub(parameter.start.byte + 1, parameter.start.byte + 6) == "@param")
        assert(documentation.briefLocation.start.line == 1 and documentation.briefLocation.start.column == 14)
        assert(context.variables[1].documentation.briefLocation.start.line == 6)
        assert(context.variables[2].documentation.briefLocation.start.line == 8)
        local enumerators = context.enums[1].enumerators
        assert(enumerators[1].documentation.briefLocation.start.line == 9)
        assert(enumerators[2].documentation.briefLocation.start.line == 10)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, AnonymousUnionFieldsKeepTheirExposedNamesAndOwnerRanges)
{
    auto const file = tempFs_.createFile("anonymous.hpp", R"CPP(class Owner {
/** @brief Raw storage. */
union { int number; float real; };
public:
union { char byte; };
};)CPP");
    lua_["unionFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({unionFile}):value()
        assert(#context.unions == 2 and context.statistics.unionCount == 2)
        local un = context.unions[1]
        assert(un.isAnonymous and un.name == "" and un.enclosingRecord == "::Owner")
        assert(un.access == "private" and un.locations[1].start.line == 3)
        assert(un.documentation.brief:find("Raw storage.", 1, true))
        local number = context.variables[1]
        assert(number.name == "::Owner::number" and number.access == "private")
        assert(number.anonymousUnion.file == unionFile and number.anonymousUnion.start.line == 3)
        assert(number.anonymousUnion.start.byte == un.locations[1].start.byte)
        local byte = context.variables[3]
        assert(byte.name == "::Owner::byte" and byte.access == "public")
        assert(byte.anonymousUnion.start.line == 5)
        assert(context.typeDeclarations[""] == nil)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, NestedEnumsAndAliasesExposeMemberAccess)
{
    auto const file = tempFs_.createFile("member-types.hpp", R"CPP(class Owner {
    enum class Hidden { value };
    using Secret = int;
public:
    enum class Visible { value };
    using Public = int;
};)CPP");
    lua_["memberTypesFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({memberTypesFile}):value()
        assert(#context.enums == 2 and #context.typeAliases == 2)
        assert(context.enums[1].access == "private" and context.enums[2].access == "public")
        assert(context.typeAliases[1].access == "private" and context.typeAliases[2].access == "public")
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, RecordsExposeInheritanceFriendsAndUnionMembers)
{
    auto const base =
        tempFs_.createFile("interface.hpp", "namespace api { struct Interface { virtual void run() = 0; }; }");
    auto const derived = tempFs_.createFile("derived.hpp", R"CPP(namespace api {
    using InterfaceAlias = Interface;
    using PublicInterface = InterfaceAlias;
    class Pending : public virtual PublicInterface {
        /** @brief Inspects this record. */
        friend class Inspector;
        struct Hidden {};
    protected:
        void prepare();
    public:
        union Value { int number; };
    };
    struct Ready : Pending { void run() override; };
})CPP");
    lua_["interfaceFile"] = base.string();
    lua_["derivedFile"] = derived.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({derivedFile, interfaceFile}):value()
        local structs = {}
        for _, record in ipairs(context.structs) do structs[record.name] = record end
        local pending = context.classes[1]
        local base = pending.bases[1]
        assert(base.qualifiedName == "::api::Interface" and base.isVirtual and base.access == "public")
        assert(base.type == "PublicInterface" and base.location.file == derivedFile and base.location.start.line == 4)
        assert(pending.isAbstract and not structs["::api::Ready"].isAbstract)
        assert(structs["::api::Interface"].derivedRecords[1] == "::api::Pending")
        assert(structs["::api::Pending::Hidden"].enclosingRecord == "::api::Pending")
        assert(structs["::api::Pending::Hidden"].access == "private")
        local friend = pending.friends[1]
        assert(friend.declaration == "friend class Inspector;" and friend.location.start.line == 6)
        assert(friend.documentation.brief:find("Inspects this record.", 1, true))
        assert(context.memberFunctions[1].access == "protected")
        local un = context.unions[1]
        assert(un.name == "::api::Pending::Value" and un.access == "public")
        assert(context.variables[1].className == un.name and context.variables[1].access == "public")
        assert(context.typeDeclarations[un.name].file == derivedFile)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, VariablesExposeFieldAccessInitializersAndLocations)
{
    auto const declaration = tempFs_.createFile("variables.hpp", R"CPP(namespace api {
/** @brief A limit. */
inline constexpr int limit = 7;
struct Widget {
    /** @brief The active state. */
    int state = 1;
private:
    unsigned bits : 3;
public:
    static int count;
};
})CPP");
    auto const definition = tempFs_.createFile("variables.cpp", "int api::Widget::count = 4;");
    lua_["declaration"] = declaration.string();
    lua_["definition"] = definition.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({definition, declaration}):value()
        assert(context.statistics.variableCount == 4)
        local variables = {}
        for _, variable in ipairs(context.variables) do variables[variable.name] = variable end
        local limit = variables["::api::limit"]
        assert(limit.type == "int" and limit.initializer == "7" and limit.isConstexpr)
        assert(limit.documentation.location.file == declaration and limit.access == "")
        local state = variables["::api::Widget::state"]
        assert(state.className == "::api::Widget" and state.access == "public" and state.initializer == "1")
        assert(state.locations[1].file == declaration and state.locations[1].start.line == 6)
        local bits = variables["::api::Widget::bits"]
        assert(bits.access == "private" and bits.bitWidth == "3" and bits.type == "unsigned")
        local count = variables["::api::Widget::count"]
        assert(count.isStatic and count.access == "public" and count.initializer == "4")
        assert(#count.locations == 2 and count.locations[1].file == definition)
        assert(count.locations[2].file == declaration)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, EnumsAndAliasesExposeDocsAndSourceLinks)
{
    auto const source = tempFs_.createFile("inventory.hpp", R"CPP(namespace api {
/** @brief An execution mode. */
enum class Mode : unsigned {
    fast = 1u, /**< @brief Runs quickly. */
    slow = fast + 1
};
enum Color { red };
/** @brief A pointer type. */
template<class T> using Ptr = T*;
typedef int Count, *CountPtr;
typedef void (*Handler)(int);
enum { sentinel = 8 };
})CPP");
    lua_["inventoryFile"] = source.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({inventoryFile}):value()
        assert(#context.enums == 3 and #context.typeAliases == 4)
        local definition = context.enums[1]
        assert(definition.name == "::api::Mode" and definition.isScoped and definition.underlyingType == "unsigned")
        assert(definition.locations[1].start.line == 3 and definition.locations[1].file == inventoryFile)
        assert(definition.enumerators[1].initializer == "1u")
        assert(definition.enumerators[1].documentation.brief:find("Runs quickly.", 1, true))
        assert(definition.enumerators[1].documentation.location.start.line == 4)
        assert(definition.enumerators[2].initializer == "fast + 1")
        assert(not context.enums[2].isScoped)
        local alias = context.typeAliases[1]
        assert(alias.name == "::api::Ptr" and alias.templateParameters[1].name == "T")
        assert(alias.targetType == "T*" and alias.documentation.location.start.line == 8)
        assert(context.typeAliases[3].targetType == "int*")
        assert(context.typeAliases[4].isTypedef and context.typeAliases[4].targetType == "void(*)(int)")
        assert(context.enums[3].name == "" and context.enums[3].enumerators[1].initializer == "8")
        assert(context.statistics.enumCount == 3 and context.statistics.enumeratorCount == 4)

        context.sourcePages = {[inventoryFile] = "source.html"}
        local html = vibe.templates.render([[
            {{ linkedType("Mode", "::api", typeDeclarations, sourcePages, []) }}
            {{ linkedType("Ptr<int>", "::api", typeDeclarations, sourcePages, []) }}
        ]], context):value()
        assert(html:find('href="source.html#L3">Mode</a>', 1, true), html)
        assert(html:find('href="source.html#L9">Ptr</a>', 1, true), html)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ConceptsExposeLocationsAndLinkFromConstraints)
{
    std::string const source =
        "namespace api {\n"
        "/** @brief Supports addition. */\n"
        "template<class T>\n"
        "concept Addable = requires(T t) { t + t; };\n"
        "/** @brief Adds a pair. */\n"
        "template<class T> T add(T a, T b) requires Addable<T>;\n"
        "}\n";
    auto const file = tempFs_.createFile("concepts.hpp", source);
    lua_["conceptFile"] = file.string();
    lua_["conceptSource"] = source;

    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({conceptFile}):value()
        assert(#context.concepts == 1)
        local definition = context.concepts[1]
        assert(definition.name == "::api::Addable")
        assert(definition.templateParameters[1].name == "T")
        assert(definition.documentation.brief:find("Supports addition.", 1, true))
        assert(definition.locations[1].file == conceptFile and definition.locations[1].start.line == 3)
        local constraint = definition.constraintLocation
        assert(constraint.file == conceptFile and constraint.start.line == 4)
        assert(conceptSource:sub(constraint.start.byte + 1, constraint["end"].byte) == definition.constraint)
        assert(context.statistics.conceptCount == 1 and context.statistics.documentedConceptCount == 1)
        assert(context.typeDeclarations[definition.name].start.line == 3)

        context.sourcePages = {[conceptFile] = "source.html"}
        local html = vibe.templates.render([[
            {% for definition in concepts %}
            {{ sourceLink(definition.locations, sourcePages, definition.name) }}
            {% endfor %}
            {% for function in functions %}
            {% for clause in function.requiresClauses %}
            {{ linkedType(clause, function.name, typeDeclarations, sourcePages, function.templateParameters) }}
            {% endfor %}
            {% endfor %}
        ]], context):value()
        assert(html:find('href="source.html#L3">::api::Addable</a>', 1, true), html)
        assert(html:find('href="source.html#L3">Addable</a>&lt;T&gt;', 1, true), html)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, JavadocBriefWithoutPunctuationRendersWithItsSourceLink)
{
    std::string const source = R"CPP(/**
 * Log successful finish of RPC call with @ref Logger
 *
 * This paragraph remains in the details.
 * @param method RPC command
 */
void rpcFinish(int method);
struct Logger {};
)CPP";
    auto const header = tempFs_.createFile("perf.hpp", source);
    lua_["header"] = header.string();
    lua_["headerSource"] = source;
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({header}):value()
        local doc = context.functions[1].documentation
        assert(doc.brief == "Log successful finish of RPC call with @ref Logger")
        assert(doc.description == "This paragraph remains in the details.")
        local location = doc.briefLocation
        assert(location.file == header and location.start.line == 2 and location.start.column == 4)
        assert(headerSource:sub(location.start.byte + 1, location["end"].byte) == doc.brief)
        assert(doc.briefReferences[1].targetLocation.start.line == 8)
        assert(doc.parameters[1].description == "RPC command")
        context.sourcePages = {[header] = "source.html"}
        local html = vibe.templates.render([[
          <strong>{{ renderDocumentation(functions.0.documentation, "brief", sourcePages) }}</strong>
          <p>{{ renderDocumentation(functions.0.documentation, "description", sourcePages) }}</p>
        ]], context):value()
        assert(html:find('href="source.html#L8">Logger</a></strong>', 1, true))
        assert(html:find('<p>This paragraph remains in the details.</p>', 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, CopiedDocumentationRendersWithOriginalLocations)
{
    auto const api = tempFs_.createFile("api.hpp", R"CPP(namespace api {
struct Target {};
/**
 * @brief The source brief.
 *
 * See @ref Target.
 * @param value Original value.
 */
void original(int value);
})CPP");
    auto const wrapper = tempFs_.createFile("wrapper.hpp", R"CPP(/// @copydoc api::original(int)
/// Adds details locally.
void wrapper(int value);
/// @copydoc missing()
void broken();
)CPP");
    lua_["apiFile"] = api.string();
    lua_["wrapperFile"] = wrapper.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({wrapperFile, apiFile}):value()
        local doc
        for _, fn in ipairs(context.functions) do
            if fn.name == "::wrapper" then doc = fn.documentation end
        end
        assert(doc.location.file == wrapperFile)
        assert(doc.brief:find("The source brief.", 1, true))
        assert(doc.description:find("Adds details locally.", 1, true))
        assert(doc.briefLocation.file == apiFile and doc.briefLocation.start.line == 4)
        assert(doc.parameters[1].location.file == apiFile)
        local copy = doc.copyDirectives[1]
        assert(copy.kind == "copydoc" and copy.target == "api::original(int)")
        assert(copy.location.file == wrapperFile and copy.location.start.line == 1)
        assert(copy.targetLocation.file == apiFile and copy.targetLocation.start.line == 3)
        assert(#context.documentationDiagnostics == 1)
        assert(context.documentationDiagnostics[1].location.start.line == 4)
        context.sourcePages = {[apiFile] = "api.html"}
        context.wrapperDocumentation = doc
        local html = vibe.templates.render([[
            {{ renderDocumentation(wrapperDocumentation, "description", sourcePages) }}
            {{ sourceIcon(wrapperDocumentation.briefLocation, sourcePages) }}
        ]], context):value()
        assert(html:find('href="api.html#L2">Target</a>', 1, true))
        assert(html:find('href="api.html#L4"', 1, true))
        assert(not html:find("@copydoc", 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST(DocumentationResolverTest, MatchesIncludesAndFileTargetsByPathSuffix)
{
    TempDirectory const tempFs("documentation_resolver_tmp");
    auto const api = tempFs.createFile(
        "api.hpp",
        "/** @file \"b.cpp\"\n"
        " * The b file. */\n"
        "/** @def MAX(a, b)\n"
        " * Larger value. */\n"
        "#define MAX(a, b) ((a) > (b) ? (a) : (b))\n"
        "/** @brief Api.\n"
        " * @include \"b.cpp\"\n"
        " * @include \"whole.cpp\"\n"
        " * @include \"line.cpp\"\n"
        " * @snippet{trimleft} \"b.cpp\" block\n"
        " */\n"
        "void api();\n"
    );
    std::string const b =
        "int before;\n// [first] [block]\n    int kept;\n\n  \n      int nested;\n// [block]\nint after;\n";
    std::vector<SourceFile> const files{
        SourceFile{api},
        SourceFile{tempFs.createFile("x/ab.cpp", "int ab;\n")},
        SourceFile{tempFs.createFile("x/b.cpp", b)},
        SourceFile{tempFs.createFile("whole.cpp", "a\nbc")},
        SourceFile{tempFs.createFile("line.cpp", "abc")},
    };
    auto const context = parse::processSourceFiles(files).value();

    auto const file =
        std::ranges::find_if(context.files, [](auto const& info) { return info.name.ends_with("x/b.cpp"); });
    ASSERT_NE(file, context.files.end());
    ASSERT_TRUE(file->doc.has_value());
    EXPECT_EQ(file->doc->brief, "The b file.");

    ASSERT_EQ(context.macros.size(), 1);
    ASSERT_TRUE(context.macros[0].doc.has_value());
    EXPECT_EQ(context.macros[0].doc->brief, "Larger value.");

    ASSERT_EQ(context.functions.size(), 1);
    ASSERT_TRUE(context.functions[0].doc.has_value());
    auto const& includes = context.functions[0].doc->includedCode;
    ASSERT_EQ(includes.size(), 4);
    EXPECT_EQ(includes[0].code, b);
    EXPECT_FALSE(includes[0].diagnostic.has_value());
    auto const end = [](IncludedCode const& include) {
        if (!include.targetLocation.has_value())
            return std::string("<none>");

        auto const& position = include.targetLocation->end;

        return std::format("{}:{}@{}", position.line, position.column, position.byte);
    };
    EXPECT_EQ(end(includes[1]), "2:3@4");
    EXPECT_EQ(end(includes[2]), "1:4@3");
    EXPECT_EQ(includes[3].code, "int kept;\n\n\n  int nested;\n");
}

TEST(DocumentationResolverTest, RejectsAmbiguousFileSuffixes)
{
    TempDirectory const tempFs("documentation_ambiguous_file_tmp");
    std::vector<SourceFile> const files{
        SourceFile{tempFs.createFile("api.hpp", "/** @file \"b.cpp\"\n * Ambiguous. */\n")},
        SourceFile{tempFs.createFile("x/b.cpp", "int x;\n")},
        SourceFile{tempFs.createFile("y/b.cpp", "int y;\n")},
    };
    auto const context = parse::processSourceFiles(files).value();
    for (auto const& file : context.files) {
        if (file.name.ends_with("/b.cpp"))
            EXPECT_FALSE(file.doc.has_value()) << file.name;
    }
}

TEST_F(LuaApiTest, CodeIncludesUseScannedFilesAndRenderExactSourceRanges)
{
    auto const doc = tempFs_.createFile("input/guide.hpp", R"CPP(/** @page Guide User guide
 * Before the snippet.
 * @snippet{lineno,trimleft} "demo file.cpp" build a widget
 * After the snippet.
 */
/** @brief Example API.
 * \include{lineno} "demo file.cpp"
 * @snippet this local
 * @snippet "demo file.cpp" absent
 */
void api();
// [local]
void example();
// [local]
)CPP");
    std::string const example =
        "int before;\r\n//! [build a widget]\r\n    auto value = \"<widget>\";\r\n      "
        "nested();\r\n"
        "//! [build a widget]\r\nint after;\r\n";
    auto const demo = tempFs_.createFile("input/examples/demo file.cpp", example);
    lua_["doc"] = doc.string();
    lua_["demo"] = demo.string();
    lua_["exampleSource"] = example;
    lua_["template"] =
        (fs::path(__FILE__).parent_path().parent_path() / "tests" / "fixtures" / "html_site_harness.html").string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({doc, demo}):value()
        local snippet = context.pages[1].documentation.includedCode[1]
        assert(snippet.code == 'auto value = "<widget>";\r\n  nested();\r\n')
        assert(snippet.lineNumbers and snippet.trimLeft)
        assert(snippet.location.file == doc and snippet.location.start.line == 3)
        assert(snippet.targetLocation.file == demo and snippet.targetLocation.start.line == 3)
        local location = snippet.targetLocation
        assert(exampleSource:sub(location.start.byte + 1, location["end"].byte)
            == '    auto value = "<widget>";\r\n      nested();\r\n')
        local includes = context.functions[1].documentation.includedCode
        assert(includes[1].code == exampleSource and includes[1].targetLocation.start.line == 1)
        assert(includes[1].lineNumbers and not includes[1].trimLeft)
        assert(includes[2].code == "void example();\n" and includes[2].targetLocation.start.line == 13)
        assert(includes[3].diagnostic:find("needs two markers", 1, true))
        assert(#context.documentationDiagnostics == 1)
        context.sourcePages = {[doc] = "guide.html", [demo] = "demo.html"}
        local report = vibe.templates.renderFile(template, context)
        assert(report:has_value(), report:has_error() and report:error())
        local html = report:value()
        local article = html:match('id="page%-Guide"(.-)</article>')
        local start = article:find("Before the snippet.", 1, true)
        local sample = article:find("&lt;widget&gt;", 1, true)
        assert(start < sample and sample < article:find("After the snippet.", 1, true))
        assert(article:find('<pre class="documentation-code">', 1, true))
        assert(article:find('  nested();', 1, true))
        assert(not article:find("int before;", 1, true) and not article:find("@snippet", 1, true))
        assert(article:find('demo.html#L3', 1, true))
        assert(article:find('documentation-line-number">3</span>', 1, true))
        assert(article:find('documentation-line-number">4</span>', 1, true))
        assert(html:find('documentation-line-number">1</span>', 1, true))
        assert(html:find("needs two markers", 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, TemplatesRenderImageCommandsInApiDocsAndAuthoredPages)
{
    auto const document = tempFs_.createFile("docs/guide.hpp", R"CPP(/** @page Guide User guide
 * Before the image.
 * @image html "images/diagram one.svg" "A & B" width=50% height=120
 * @image latex only-print.svg "print only"
 * After the image.
 */
/** @brief Draw it.
 * \image html "images/diagram one.svg" "API caption"
 */
void draw();
/** @brief A copy.
 * @copydetails Guide
 */
void copy();
)CPP");
    std::string const svg = R"SVG(<svg xmlns="http://www.w3.org/2000/svg"><circle r="1"/></svg>)SVG";
    tempFs_.createFile("docs/images/diagram one.svg", svg);
    lua_["document"] = document.string();
    lua_["template"] =
        (fs::path(__FILE__).parent_path().parent_path() / "tests" / "fixtures" / "html_site_harness.html").string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({document}):value()
        assert(context.pages[1].documentation.images[1].caption == "A & B")
        assert(context.pages[1].documentation.images[1].location.start.line == 3)
        assert(context.functions[1].documentation.images[1].location.start.line == 8)
        context.documentationImageUrls = {[document] = {["images/diagram one.svg"] = "Guide-assets/1.svg"}}
        local report = vibe.templates.renderFile(template, context)
        assert(report:has_value(), report:has_error() and report:error())
        local html = report:value()
        local bundled = 'src="Guide-assets/1.svg"'
        local image = html:find(bundled .. ' alt="A &amp; B" style="width:50%;height:120px;"', 1, true)
        assert(image and html:find("Before the image.", 1, true) < image and image < html:find("After the image.", 1, true))
        assert(html:find(bundled .. ' alt="API caption"', 1, true))
        local copied = html:match('id="function%-::copy"(.*)')
        assert(copied and copied:find(bundled .. ' alt="A &amp; B"', 1, true))
        assert(html:find('<span class="image-caption">API caption</span>', 1, true))
        assert(not html:find("only-print.svg", 1, true))
        assert(not html:find("@image", 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, MarkdownPagesRenderImagesThroughTheirUrlMap)
{
    auto const document = tempFs_.createFile("docs/manual.md", R"MD(# Manual

![Diagram](images/diagram%20one.svg?raw=true "Title")
![Again](images/diagram%20one.svg#triangle)
![Remote](https://example.com/diagram.png)
![Missing](missing.png)
![Outside](../private.svg)
)MD");
    std::string const svg =
        R"SVG(<svg xmlns="http://www.w3.org/2000/svg"><path id="triangle" d="M0 0L1 1L1 0Z"/></svg>)SVG";
    tempFs_.createFile("docs/images/diagram one.svg", svg);
    tempFs_.createFile("private.svg", svg);
    lua_["document"] = document.string();
    lua_["template"] =
        (fs::path(__FILE__).parent_path().parent_path() / "tests" / "fixtures" / "html_site_harness.html").string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({document}):value()
        local images = context.pages[1].images
        assert(#images == 5 and images[1].location.file == document and images[1].location.start.line == 3)
        context.documentationImageUrls = {[document] = {
            ["images/diagram%20one.svg?raw=true"] = "assets/1.svg",
            ["images/diagram%20one.svg#triangle"] = "assets/1.svg#triangle",
        }}
        local report = vibe.templates.renderFile(template, context)
        assert(report:has_value(), report:has_error() and report:error())
        local html = report:value()
        assert(html:find('src="assets/1.svg" alt="Diagram" title="Title"', 1, true), html)
        assert(html:find('src="assets/1.svg#triangle" alt="Again"', 1, true), html)
        assert(html:find('src="https://example.com/diagram.png"', 1, true), html)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, StandaloneMarkdownRendersCommonMarkAndLinksBetweenScannedPages)
{
    auto const guide = tempFs_.createFile("Guide.md", R"MD(# Project *Guide*

See [more](More.md#Next-Step), or [jump](#examples).

## Examples

- **Item**
- `Token`

```cpp
int value = 1;
```

<script>untrusted()</script>
)MD");
    auto const more =
        tempFs_.createFile("More.md", "# More\n\n## Next thing ## {#next-step}\n\nRead [the guide](Guide.md).\n");
    auto const api = tempFs_.createFile("api.hpp", "/** @brief Read @ref Guide.md. */\nvoid open();");
    lua_["guideFile"] = guide.string();
    lua_["moreFile"] = more.string();
    lua_["apiFile"] = api.string();
    lua_["reportTemplate"] =
        (fs::path(__FILE__).parent_path().parent_path() / "tests" / "fixtures" / "html_site_harness.html").string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({guideFile, moreFile, apiFile}):value()
        assert(#context.pages == 2 and #context.functions == 1)
        local guide, more = table.unpack(context.pages)
        assert(guide.isMarkdown and guide.title == "Project Guide")
        assert(guide.location.file == guideFile and guide.location.start.line == 1)
        assert(context.functions[1].documentation.briefReferences[1].targetPage == guide.id)
        local report = vibe.templates.renderFile(reportTemplate, context)
        assert(report:has_value(), report:has_error() and report:error())
        local html = report:value()
        assert(html:find('href="#page-' .. more.id .. '-heading-next-step">more</a>', 1, true))
        assert(html:find('href="#page-' .. guide.id .. '-heading-examples">jump</a>', 1, true))
        assert(html:find('id="page-' .. guide.id .. '-heading-examples"', 1, true))
        assert(html:find('id="page-' .. more.id .. '-heading-next-step"></span>Next thing</h4>', 1, true))
        assert(html:find('<em>Guide</em>', 1, true) and html:find('<strong>Item</strong>', 1, true))
        assert(html:find('class="language-cpp"', 1, true) and html:find('<code>Token</code>', 1, true))
        assert(not html:find('<script>untrusted()', 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ProjectMarkdownRootKeepsPageIdsRelativeToTheProject)
{
    auto const guide = tempFs_.createFile("docs/guide.md", "# Guide\n");
    lua_["guideFile"] = guide.string();
    lua_["markdownRoot"] = tempFs_.root().string();
    auto const result = lua_.safe_script(
        R"LUA(
        local project = vibe.project({guideFile}, {markdownRoot = markdownRoot}):value()
        assert(project:context().pages[1].id == "md_docs_2fguide_2emd")
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, AuthoredPageLinksRenderWithHostFileLocations)
{
    auto const page = tempFs_.createFile("guide.hpp", R"CPP(/** @page Guide <API guide>
 *
 * Read @ref index "the index".
 * @section start Setup <steps>
 * Details are at @ref point.
 * @anchor point
 * Text below the anchor.
 * See @ref "extra header.hpp" "an example".
 */
void unrelated();)CPP");
    auto const index = tempFs_.createFile("index.hpp", R"CPP(/// \mainpage Manual
/// Start with @subpage Guide "the guide".
/// Jump to @ref start.
)CPP");
    auto const extra = tempFs_.createFile("extra header.hpp", "void extra();");
    auto const templatePath =
        fs::path(__FILE__).parent_path().parent_path() / "tests" / "fixtures" / "html_site_harness.html";
    lua_["pageFile"] = page.string();
    lua_["indexFile"] = index.string();
    lua_["extraFile"] = extra.string();
    lua_["reportTemplate"] = templatePath.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({pageFile, indexFile, extraFile}):value()
        assert(#context.pages == 2 and not context.functions[1].hasDocumentation)
        local page = context.pages[1]
        assert(page.id == "Guide" and page.title == "<API guide>")
        assert(page.location.file == pageFile and page.location.start.line == 1)
        assert(page.parentPage == "index")
        assert(#page.anchors == 2 and page.anchors[1].id == "start")
        assert(page.anchors[1].location.file == pageFile and page.anchors[1].location.start.line == 4)
        local index = context.pages[2]
        assert(index.isMainPage and index.id == "index")
        local link = page.documentation.descriptionReferences[1]
        assert(link.location.file == pageFile and link.location.start.line == 3)
        assert(link.targetPage == "index" and link.targetLocation.file == indexFile)
        local section = index.documentation.descriptionReferences[2]
        assert(section.targetPage == "Guide" and section.targetAnchor == "start" and section.targetLocation.start.line == 4)
        local rendered = vibe.templates.renderFile(reportTemplate, context)
        assert(rendered:has_value(), rendered:has_error() and rendered:error())
        local html = rendered:value()
        assert(html:find('id="page-index"', 1, true) < html:find('id="page-Guide"', 1, true))
        assert(html:find('&lt;API guide&gt;', 1, true))
        assert(html:find('href="#page-index">the index</a>', 1, true))
        assert(html:find('href="#page-Guide">the guide</a>', 1, true))
        assert(html:find('href="#page%-index"%s*>%s*Parent page%s*</a%s*>'))
        assert(html:find('<h4 id="anchor-start">Setup &lt;steps&gt;</h4>', 1, true))
        assert(html:find('href="#anchor-start">Setup &lt;steps&gt;</a>', 1, true))
        assert(html:find('<span id="anchor-point"></span>', 1, true))
        assert(html:find('href="#anchor-point">point</a>', 1, true))
        local fileLink = page.documentation.descriptionReferences[3]
        assert(fileLink.targetLocation.file == extraFile and fileLink.targetLocation.start.line == 1)
        local sources = {[extraFile] = "source.html"}
        local fileHtml = vibe.templates.render("{{ renderAuthoredPage(pages.0, sources) }}",
            {pages = context.pages, sources = sources}):value()
        assert(fileHtml:find('href="source.html#L1">an example</a>', 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, HtmlSiteBlocksRenderMembersOfEachRecord)
{
    auto const templatePath =
        fs::path(__FILE__).parent_path().parent_path() / "tests" / "fixtures" / "html_site_harness.html";
    lua_["reportTemplate"] = templatePath.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local source = [[
            /** @brief A class. */
            class First {
            public:
                /** @brief First documented method. */
                void first();
                friend auto inspect(First const&) noexcept -> int { return 424242; }
                /** @{ */
                void grouped();
                /** @} */
                void hidden();
            };
            /** @brief A struct. */
            struct Second {
                friend struct Inspector;
                /** @brief Second documented method. */
                void second();
            };
            /** @brief An empty struct. */
            struct Empty {};
            union Third {
                int raw;
                void reset();
            };
        ]]
        local context = vibe.context.extract(source):value()
        local friend = context.classes[1].friends[1]
        assert(friend.signature == "friend auto inspect(First const&) noexcept -> int;")
        assert(friend.declaration:find("return 424242;", 1, true))
        local rendered = vibe.templates.renderFile(reportTemplate, context)
        assert(rendered:has_value(), rendered:has_error() and rendered:error())
        local html = rendered:value()
        local first = html:match('id="class%-::First"(.-)id="struct%-::Second"')
        local second = html:match('id="struct%-::Second"(.-)id="struct%-::Empty"')
        local empty = html:match('id="struct%-::Empty"(.-)id="union%-::Third"')
        local third = html:match('id="union%-::Third"(.*)')
        assert(first and first:find('First documented method.', 1, true))
        assert(first:find('grouped', 1, true) and first:find('>hidden</a%s*>%s*%('))
        assert(first:find('friend auto inspect(First const&amp;) noexcept -&gt; int;', 1, true))
        assert(not html:find('return 424242;', 1, true))
        assert(second and second:find('Second documented method.', 1, true))
        assert(second:find('friend struct Inspector;', 1, true))
        assert(not second:find('First documented method.', 1, true))
        assert(empty and not empty:find('Member Functions', 1, true))
        assert(third and third:find('>reset</a%s*>%s*%('))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ReturnDocumentationWithInlineCodeRendersOnlyAsReturnText)
{
    auto const result = lua_.safe_script(
        R"LUA(
        local source = [[/**
 * Determine if a system file is associated with the log.
 * @return `true` if a system file is associated and opened for
 * writing.
 */
bool isOpen();]]
        local context = vibe.context.extract(source):value()
        local doc = context.functions[1].documentation
        assert(doc.brief == "Determine if a system file is associated with the log.")
        assert(not doc.description and not doc.descriptionLocation)
        local tag = doc.tags[1]
        assert(#doc.tags == 1 and tag.kind == "return")
        assert(tag.description == "`true` if a system file is associated and opened for\nwriting.")
        assert(source:sub(tag.location.start.byte + 1, tag.location["end"].byte) ==
            "@return `true` if a system file is associated and opened for\n * writing.")
        local html = vibe.templates.render([[
            {{ renderDocumentation(functions.0.documentation, "brief", {}) }}
            {{ renderDocumentation(functions.0.documentation, "description", {}) }}
            <dt>Returns</dt><dd>{{ escapeHtml(functions.0.documentation.tags.0.description) }}</dd>
        ]], context):value()
        local _, occurrences = html:gsub("associated and opened for", "")
        assert(occurrences == 1, html)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, MemberGroupsExposeOverloadsAndImplicitBriefLocations)
{
    std::string const source = R"CPP(struct Buffer {
/** Return a pointer to beginning of the storage.
 * @note Pointer arithmetic is supported.
 */
/// @{
const unsigned char* data() const noexcept;
unsigned char* data() noexcept;
/// @}
void outside();
};)CPP";
    auto const header = tempFs_.createFile("buffer.hpp", source);
    auto const implementation = tempFs_.createFile("buffer.cpp", R"CPP(
const unsigned char* Buffer::data() const noexcept { return nullptr; }
unsigned char* Buffer::data() noexcept { return nullptr; }
)CPP");
    lua_["bufferHeader"] = header.string();
    lua_["bufferImplementation"] = implementation.string();
    lua_["bufferSource"] = source;
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({bufferImplementation, bufferHeader}):value()
        assert(#context.memberFunctions == 3)
        local first, second, outside = table.unpack(context.memberFunctions)
        assert(first.isConst and not second.isConst)
        assert(first.documentation.brief == "Return a pointer to beginning of the storage.")
        local brief = first.documentation.briefLocation
        assert(brief.file == bufferHeader and brief.start.line == 2 and brief.start.column == 5)
        assert(bufferSource:sub(brief.start.byte + 1, brief["end"].byte) == first.documentation.brief)
        assert(first.documentation.tags[1].kind == "note")
        assert(not second.hasDocumentation and not second.documentation)
        for _, overload in ipairs({first, second}) do
            local group = overload.memberGroupLocation
            assert(group.file == bufferHeader and group.start.line == 5 and group["end"].line == 8)
        end
        assert(outside.name == "outside" and not outside.memberGroupLocation)

        local shared = vibe.context.process({bufferImplementation, bufferHeader}, true):value()
        local original, inherited = table.unpack(shared.memberFunctions)
        assert(not original.documentation.inheritedFromMemberGroup)
        assert(inherited.hasDocumentation and inherited.documentation.inheritedFromMemberGroup)
        assert(inherited.documentation.brief == original.documentation.brief)
        assert(inherited.documentation.briefLocation.file == bufferHeader)
        assert(inherited.documentation.briefLocation.start.byte == brief.start.byte)
        assert(inherited.documentation.tags[1].location.start.line == 3)
        assert(inherited.locations[1].file == bufferImplementation)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, SeeReferencesRenderSymbolicOperatorLinks)
{
    auto const reader = tempFs_.createFile("reader.hpp", R"CPP(namespace json {
struct Value {};
std::istream& operator>>(std::istream&, Value&);
})CPP");
    auto const writer = tempFs_.createFile("writer.hpp", R"CPP(namespace json {
/**
 * @brief Output using the writer.
 * @see json::operator>>(std::istream&, json::Value&)
 * @see json::operator>>()
 */
std::ostream& operator<<(std::ostream&, Value const&);
})CPP");
    lua_["reader"] = reader.string();
    lua_["writer"] = writer.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({writer, reader}):value()
        for _, fn in ipairs(context.functions) do
            if fn.name == "::json::operator<<" then context.writerDocumentation = fn.documentation end
        end
        local links = context.writerDocumentation.seeAlso
        assert(#links == 2 and #context.documentationDiagnostics == 0)
        for i, link in ipairs(links) do
            assert(link.location.file == writer and link.location.start.line == i + 3)
            assert(link.targetLocation.file == reader and link.targetLocation.start.line == 3)
        end
        context.sourcePages = {[reader] = "reader.html"}
        local html = vibe.templates.render([[
            {{ renderDocumentation(writerDocumentation, "description", sourcePages) }}
        ]], context):value()
        assert(html:find('href="reader.html#L3">json::operator&gt;&gt;(std::istream&amp;, json::Value&amp;)</a>', 1, true))
        assert(html:find('href="reader.html#L3">json::operator&gt;&gt;()</a>', 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, InlineCodeCommandsRenderWithoutSymbolLookup)
{
    auto const file = tempFs_.createFile("inline-code.hpp", R"CPP(/**
 * @brief Use @p value and @c int with @b care for @a x, @e y, and @em z.
 * @param value The @p value input; @b required.
 * @tparam T The @c T type.
 * @return @c true on @b success.
 */
template<class T> T use(T value);
)CPP");
    lua_["inlineCodeFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({inlineCodeFile}):value()
        local doc = context.functions[1].documentation
        assert(#doc.briefReferences == 6 and #context.documentationDiagnostics == 0)
        assert(doc.briefReferences[1].isCode and doc.briefReferences[1].target == "value")
        assert(doc.briefReferences[2].isCode and doc.briefReferences[2].target == "int")
        assert(doc.briefReferences[3].isBold and doc.briefReferences[3].target == "care")
        assert(doc.briefReferences[4].isEmphasis and doc.briefReferences[4].target == "x")
        assert(doc.briefReferences[5].isEmphasis and doc.briefReferences[5].target == "y")
        assert(doc.briefReferences[6].isEmphasis and doc.briefReferences[6].target == "z")
        assert(doc.parameters[1].name == "value")
        assert(doc.templateParameters[1].name == "T")
        local html = vibe.templates.render([[
            {{ renderDocumentation(functions.0.documentation, "brief", {}) }}
        ]], context):value()
        assert(html:find("<code>value</code>", 1, true))
        assert(html:find("<code>int</code>", 1, true))
        assert(html:find("<strong>care</strong>", 1, true))
        assert(html:find("<em>x</em>", 1, true))
        assert(html:find("<em>y</em>", 1, true))
        assert(html:find("<em>z</em>", 1, true))
        local details = vibe.templates.render([[
            {{ renderDocText(functions.0.documentation.parameters.0.description) }}
            {{ renderDocText(functions.0.documentation.templateParameters.0.description) }}
            {{ renderDocText(functions.0.documentation.tags.0.description) }}
        ]], context):value()
        assert(details:find("<code>value</code>", 1, true))
        assert(details:find("<code>T</code>", 1, true))
        assert(details:find("<code>true</code>", 1, true))
        assert(details:find("<strong>required</strong>", 1, true))
        assert(details:find("<strong>success</strong>", 1, true))
        local extra = vibe.templates.render([[
            {{ renderDocText("A @c std::optional, then \\p value, then @em emphasis.") }}
        ]], context):value()
        assert(extra:find("<code>std::optional</code>, then <code>value</code>, then <em>emphasis</em>.", 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ApiCommentAnchorsResolveAndRender)
{
    auto const file = tempFs_.createFile("api-anchor.hpp", R"CPP(/**
 * @brief Opens the API.
 *
 * Use @anchor api_note the note here.
 */
void open();
/** @brief See @ref api_note. */
void use();
)CPP");
    auto const duplicate = tempFs_.createFile("duplicate-anchor.hpp", R"CPP(/** @brief @anchor api_note Another note. */
void duplicate();
)CPP");
    lua_["apiAnchorFile"] = file.string();
    lua_["duplicateAnchorFile"] = duplicate.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({apiAnchorFile}):value()
        local anchor = context.functions[1].documentation.descriptionAnchors[1]
        assert(anchor.id == "api_note" and anchor.location.file == apiAnchorFile and anchor.location.start.line == 4)
        local link = context.functions[2].documentation.briefReferences[1]
        assert(link.targetAnchor == "api_note" and link.targetLocation.start.line == 4)
        assert(#context.documentationDiagnostics == 0)
        local description = vibe.templates.render([[
            {{ renderDocumentation(functions.0.documentation, "description", {}) }}
        ]], context):value()
        local brief = vibe.templates.render([[
            {{ renderDocumentation(functions.1.documentation, "brief", {}) }}
        ]], context):value()
        assert(description:find('id="anchor-api_note"', 1, true))
        assert(brief:find('href="#anchor-api_note"', 1, true))
        local ambiguous = vibe.context.process({apiAnchorFile, duplicateAnchorFile}):value()
        local duplicatedLink = ambiguous.functions[2].documentation.briefReferences[1]
        assert(duplicatedLink.targetAnchor == nil and duplicatedLink.diagnostic:find("Ambiguous", 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, MarkdownInlineFormattingWorksAcrossDocumentationFields)
{
    auto const file = tempFs_.createFile("markdown-inline.hpp", R"CPP(struct Helper {};
/**
 * @brief Use `value`, _care_, **bold**, **@ref Helper**, [helper](@ref Helper), [class](#Helper), and [guide](https://example.com/guide).
 * @param value A `value` with _emphasis_.
 * @return **ready** or `false`.
 */
int use(int value);
)CPP");
    lua_["markdownInlineFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({markdownInlineFile}):value()
        context.sourcePages = {[markdownInlineFile] = "source.html"}
        local html = vibe.templates.render([[
            {{ renderDocumentation(functions.0.documentation, "brief", sourcePages) }}
            {{ renderDocText(functions.0.documentation.parameters.0.description) }}
            {{ renderDocText(functions.0.documentation.tags.0.description) }}
        ]], context):value()
        assert(html:find("<code>value</code>", 1, true))
        assert(html:find("<em>care</em>", 1, true))
        assert(html:find("<strong>bold</strong>", 1, true))
        assert(html:find('<strong><a class="source-link" href="source.html#L1">Helper</a></strong>', 1, true))
        assert(html:find('<a class="source-link" href="source.html#L1">helper</a>', 1, true))
        assert(html:find('<a class="source-link" href="source.html#L1">class</a>', 1, true))
        assert(html:find('<a href="https://example.com/guide">guide</a>', 1, true))
        assert(not html:find("[helper](", 1, true))
        assert(html:find("<em>emphasis</em>", 1, true))
        assert(html:find("<strong>ready</strong>", 1, true))
        assert(html:find("<code>false</code>", 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ResolvesReferencesInParameterAndTagDescriptions)
{
    auto const file = tempFs_.createFile("inline-fields.hpp", R"CPP(namespace api {
struct Box {};
void add(int);
/** @brief Create a value.
 * @tparam T See @ref api::Box.
 * @param value Largest value accepted by @ref api::add.
 * @return See @ref api::Box.
 */
template<class T> T make(int value);
})CPP");
    lua_["inlineFieldsFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({inlineFieldsFile}):value()
        local doc = context.functions[2].documentation
        assert(doc.parameters[1].references[1].targetLocation,
            tostring(context.functions[2].name) .. ': ' .. tostring(doc.parameters[1].references[1].target)
            .. ': ' .. tostring(doc.parameters[1].references[1].diagnostic))
        assert(doc.templateParameters[1].references[1].targetLocation)
        assert(doc.tags[1].references[1].targetLocation)
        local pages = {[inlineFieldsFile] = "source.html"}
        local html = vibe.templates.render([[
            {{ renderDocumentationFragment(functions.1.documentation.parameters.0, pages) }}
            {{ renderDocumentationFragment(functions.1.documentation.templateParameters.0, pages) }}
            {{ renderDocumentationFragment(functions.1.documentation.tags.0, pages) }}
        ]], {functions = context.functions, pages = pages}):value()
        assert(html:find('href="source.html#L3"', 1, true))
        assert(html:find('href="source.html#L2"', 1, true))
        assert(not html:find('@ref', 1, true))
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, SeeReferencesLinkRecordNamesAndOverloads)
{
    auto const file = tempFs_.createFile("issue.hpp", R"CPP(namespace api {
void apply(int);
void apply(double);
void apply();
/** @see Issue, Issue(), apply, apply(), apply(double) */
struct Issue {
    Issue(int);
    Issue();
};
})CPP");
    lua_["issueFile"] = file.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({issueFile}):value()
        local links = context.structs[1].documentation.seeAlso
        assert(#links == 5 and #context.documentationDiagnostics == 1)
        local lines = {6, 8, 2, 4, 3}
        for i, link in ipairs(links) do
            if i == 3 then
                assert(link.targetLocation == nil and link.diagnostic:find('Ambiguous', 1, true))
            else
                assert(link.targetLocation.file == issueFile and link.targetLocation.start.line == lines[i])
            end
        end
        context.sourcePages = {[issueFile] = "issue.html"}
        local html = vibe.templates.render([[
            {{ renderDocumentation(structs.0.documentation, "description", sourcePages) }}
        ]], context):value()
        for i, link in ipairs(links) do
            if i ~= 3 then
                assert(html:find('href="issue.html#L' .. lines[i] .. '">' .. link.label .. '</a>', 1, true), html)
            end
        end
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, CrossReferencesExposeBothLocationsAndRenderResolvedLabels)
{
    std::string const source = R"CPP(namespace api {
/**
 * @brief Uses @ref Alias "a box" and @ref read(int).
 *
 * Call @link read(double) the floating overload @endlink.
 * @see Mode::ready, read, Missing
 */
void use();
})CPP";
    auto const docs = tempFs_.createFile("reference-docs.hpp", source);
    auto const api = tempFs_.createFile("reference-targets.hpp", R"CPP(namespace api {
struct Box {};
using Alias = Box;
enum class Mode { ready };
void read(int);
void read(double);
})CPP");
    lua_["referenceDocs"] = docs.string();
    lua_["referenceTargets"] = api.string();
    lua_["referenceSource"] = source;
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({referenceDocs, referenceTargets}):value()
        local doc = context.functions[1].documentation
        assert(#doc.briefReferences == 2 and #doc.descriptionReferences == 1)
        local alias = doc.briefReferences[1]
        assert(alias.label == "a box" and alias.targetLocation.file == referenceTargets and alias.targetLocation.start.line == 3)
        assert(alias.location.file == referenceDocs and alias.location.start.line == 3 and alias.location.start.column == 16)
        assert(alias.targetLocation.start.column == 1)
        assert(referenceSource:sub(alias.location.start.byte + 1, alias.location["end"].byte) == '@ref Alias "a box"')
        assert(doc.briefReferences[2].targetLocation.start.line == 5)
        assert(doc.descriptionReferences[1].targetLocation.start.line == 6)
        assert(#doc.seeAlso == 3 and doc.seeAlso[1].targetLocation.start.line == 4)
        assert(doc.seeAlso[2].targetLocation == nil and doc.seeAlso[2].diagnostic:find('Ambiguous', 1, true))
        assert(doc.seeAlso[3].diagnostic:find("not found", 1, true))
        assert(#context.documentationDiagnostics == 2)
        assert(context.documentationDiagnostics[1].location.file == referenceDocs)

        context.sourcePages = {[referenceTargets] = "targets.html"}
        local html = vibe.templates.render([[
            {{ renderDocumentation(functions.0.documentation, "brief", sourcePages) }}
            {{ renderDocumentation(functions.0.documentation, "description", sourcePages) }}
        ]], context):value()
        assert(html:find('href="targets.html#L3">a box</a>', 1, true), html)
        assert(html:find('href="targets.html#L5">read(int)</a>', 1, true), html)
        assert(html:find('href="targets.html#L6">the floating overload</a>', 1, true), html)
        assert(html:find('href="targets.html#L4">Mode::ready</a>', 1, true), html)
        assert(html:find('See also', 1, true) and not html:find('@endlink', 1, true), html)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, DetachedSelectorsResolveAcrossFilesAndPreserveDiagnostics)
{
    auto const docs = tempFs_.createFile("symbol-docs.hpp", R"CPP(
namespace api {
/** @class Record
 * @brief A record.
 */
/** @var int count
 * @brief A count.
 */
/** @enum Mode
 * @brief A mode.
 */
/** @def API_VERSION
 * @brief The version.
 */
/** @fn read(int)
 * @brief Reads an integer.
 */
/** @fn int Record::value() const &
 * @brief Reads a const lvalue.
 */
/** @fn read
 * @brief Ambiguous overload.
 */
/** @fn neverDeclared(int)
 * @brief Missing overload.
 */
void read(double);
}
)CPP");
    auto const api = tempFs_.createFile("symbols.hpp", R"CPP(
#define API_VERSION 2
namespace api {
    struct Record { int value() const &; int value() &&; };
    int count;
    enum Mode { on };
    void read(int);
}
)CPP");
    lua_["docsFile"] = docs.string();
    lua_["apiFile"] = api.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({docsFile, apiFile}):value()
        local targets = {context.structs[1], context.variables[1], context.enums[1], context.macros[1]}
        for i, target in ipairs(targets) do
            assert(target.documentation.location.file == docsFile)
            assert(context.comments[i].ownerLocation.file == apiFile)
        end
        local overloads = {}
        for _, fn in ipairs(context.functions) do overloads[fn.parameters[1].type] = fn end
        assert(overloads.int.documentation.brief == "Reads an integer.")
        assert(overloads.double.documentation == nil)
        local member = context.memberFunctions[1]
        assert(member.isConst and member.refQualifier == "&")
        assert(member.documentation.brief == "Reads a const lvalue.")
        assert(context.memberFunctions[2].documentation == nil)
        assert(context.comments[5].ownerLocation.file == apiFile)
        assert(context.comments[6].ownerLocation.file == apiFile)
        assert(not context.comments[7].isAssigned and context.comments[7].ownerLocation == nil)
        assert(context.comments[7].attachmentDiagnostic:find("Ambiguous", 1, true))
        assert(#context.documentationDiagnostics == 2)
        assert(context.documentationDiagnostics[2].message:find("not found", 1, true))
        assert(context.documentationDiagnostics[2].location.file == docsFile)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ExplicitConceptDocumentationKeepsBothFileLocations)
{
    auto const declaration = tempFs_.createFile(
        "explicit-concept.hpp", "namespace api { template<class T> concept Addable = requires(T t) { t + t; }; }"
    );
    std::string const source =
        "/**\n"
        " * \\concept ::api::Addable\n"
        " * @brief Supports addition.\n"
        " * Values of this type can be added.\n"
        " *\n"
        " * @tparam T Operand type.\n"
        " */\n"
        "void unrelated();\n";
    auto const documentation = tempFs_.createFile("explicit-concept-docs.hpp", source);
    lua_["declaration"] = declaration.string();
    lua_["documentation"] = documentation.string();
    lua_["documentationSource"] = source;
    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({documentation, declaration}):value()
        assert(#context.concepts == 1 and #context.comments == 1)
        assert(not context.functions[1].hasDocumentation)
        local definition = context.concepts[1]
        assert(definition.locations[1].file == declaration)
        assert(definition.documentation.templateParameters[1].name == "T")
        local brief = definition.documentation.briefLocation
        assert(brief.file == documentation and brief.start.line == 3)
        assert(documentationSource:sub(brief.start.byte + 1, brief["end"].byte) == "Supports addition.")
        local comment = context.comments[1]
        assert(comment.conceptTarget == "::api::Addable")
        assert(comment.ownerLocation.file == declaration and comment.isAssigned)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, HtmlTypeLinksResolveInScope)
{
    auto const file = tempFs_.createFile(
        "type-links.hpp",
        "namespace first { struct Item {}; }\n"
        "namespace second {\n"
        "struct Item;\n"
        "struct Item {};\n"
        "using Alias = Item;\n"
        "enum class Mode { active };\n"
        "void inspect(std::vector<Item>, first::Item, Alias, Mode, foreign::Item);\n"
        "}"
    );
    lua_["typeFile"] = file.string();

    auto const result = lua_.safe_script(
        R"LUA(
        local context = vibe.context.process({typeFile}):value()
        context.sourcePages = {[typeFile] = "source.html"}
        local html = vibe.templates.render([[
            {% for fn in functions %}
            {% for param in fn.parameters %}
            {{ linkedType(param.type, fn.name, typeDeclarations, sourcePages, fn.templateParameters) }}
            {% endfor %}
            {% endfor %}
        ]], context):value()
        assert(html:find('href="source.html#L4">Item</a>', 1, true), html)
        assert(html:find('href="source.html#L1">first::Item</a>', 1, true), html)
        assert(html:find('href="source.html#L5">Alias</a>', 1, true), html)
        assert(html:find('href="source.html#L6">Mode</a>', 1, true), html)
        assert(html:find('std::vector&lt;<a', 1, true), html)
        assert(not html:find('>foreign::Item</a', 1, true), html)
    )LUA",
        sol::script_pass_on_error
    );
    if (!result.valid()) {
        sol::error const error = result;
        FAIL() << error.what();
    }
}

TEST_F(LuaApiTest, ScriptRunnerSeparatesFindingsFromExecutionFailure)
{
    auto const success = tempFs_.createFile("success.lua", "return true\n");
    auto const findings = tempFs_.createFile("findings.lua", "return false\n");
    auto const invalid = tempFs_.createFile("invalid.lua", "return { status = 'findings' }\n");
    auto const failure = tempFs_.createFile("failure.lua", "error('spell misfired')\n");
    auto const syntaxError = tempFs_.createFile("syntax-error.lua", "return (\n");

    auto successResult = lua::LuaScriptRunner(ScriptPath(success)).execute();
    ASSERT_TRUE(successResult.has_value());
    EXPECT_EQ(*successResult, lua::ScriptOutcome::Passed);

    auto findingsResult = lua::LuaScriptRunner(ScriptPath(findings)).execute();
    ASSERT_TRUE(findingsResult.has_value());
    EXPECT_EQ(*findingsResult, lua::ScriptOutcome::Failed);

    auto invalidResult = lua::LuaScriptRunner(ScriptPath(invalid)).execute();
    EXPECT_FALSE(invalidResult.has_value());
    EXPECT_EQ(invalidResult.error(), "Lua script did not return a boolean");

    auto failureResult = lua::LuaScriptRunner(ScriptPath(failure)).execute();
    EXPECT_FALSE(failureResult.has_value());
    EXPECT_NE(failureResult.error().find("failure.lua:1: spell misfired"), std::string::npos);
    EXPECT_EQ(failureResult.error().find("lua: error:"), std::string::npos);

    auto syntaxResult = lua::LuaScriptRunner(ScriptPath(syntaxError)).execute();
    EXPECT_FALSE(syntaxResult.has_value());
    EXPECT_NE(syntaxResult.error().find("syntax-error.lua"), std::string::npos);
}

TEST_F(LuaApiTest, FatalReportsAnErrorAndStopsTheSpell)
{
    auto const script = tempFs_.createFile(
        "fatal.lua",
        "vibe.log.fatal(\"invalid paths\")\n"
        "vibe.log.info(\"unreachable\")\n"
        "return true\n"
    );

    ::testing::internal::CaptureStderr();
    auto const result = lua::LuaScriptRunner(ScriptPath(script)).execute();
    vibe::output::finish();
    auto const stderrText = ::testing::internal::GetCapturedStderr();

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, lua::ScriptOutcome::Failed);
    EXPECT_TRUE(stderrText.contains("invalid paths")) << stderrText;
    EXPECT_FALSE(stderrText.contains("unreachable")) << stderrText;
    EXPECT_FALSE(stderrText.contains("VIBE_FATAL")) << stderrText;
}

TEST_F(LuaApiTest, SavesRelicsForTheCurrentDirectoryUnlessAProjectRootIsNamed)
{
    auto const project = tempFs_.createDir("project");
    auto const spellRoot = tempFs_.createDir("spell-root");
    auto const own = tempFs_.createFile("project/own.cpp", "int own();\n");
    auto const other = tempFs_.createFile("spell-root/other.cpp", "int other();\n");
    auto const previous = fs::current_path();
    OnScopeExit const restore{[previous] { fs::current_path(previous); }};
    fs::current_path(project);

    // Counts the relics of both directories, then removes them.
    auto const takeRelics = [&] {
        auto const take = [](fs::path const& root) {
            return vibe::relic::Store::open(root).value().purge().value().count;
        };

        return std::pair{take(project), take(spellRoot)};
    };
    auto const cast = [&](fs::path const& file, std::string const& call) {
        auto const script = tempFs_.createFile(
            "scan.lua",
            std::format("local files = {{ '{}' }}\nassert(not {}:has_error())\nreturn true\n", file.string(), call)
        );
        auto const outcome = lua::LuaScriptRunner(ScriptPath(script), {}, spellRoot).execute();
        EXPECT_TRUE(outcome.has_value() && *outcome == lua::ScriptOutcome::Passed) << call;
    };

    using Counts = std::pair<std::size_t, std::size_t>;
    cast(own, "vibe.context.process(files)");
    EXPECT_EQ(takeRelics(), Counts(1, 0));
    cast(own, "vibe.project(files)");
    EXPECT_EQ(takeRelics(), Counts(1, 0));
    cast(other, "vibe.project(files)");
    EXPECT_EQ(takeRelics(), Counts(0, 0));
    cast(other, "vibe.project(files, { root = vibe.root })");
    EXPECT_EQ(takeRelics(), Counts(0, 1));
    cast(own, "vibe.project(files, { root = '/no/such/directory' })");
    EXPECT_EQ(takeRelics(), Counts(0, 0));

    auto const script = tempFs_.createFile(
        "root.lua", std::format("return vibe.project({{ '{}' }}, {{ root = 1 }}):has_error()\n", own.string())
    );
    auto const outcome = lua::LuaScriptRunner(ScriptPath(script), {}, spellRoot).execute();
    EXPECT_TRUE(outcome.has_value() && *outcome == lua::ScriptOutcome::Passed);
}

TEST_F(LuaApiTest, SelectsEntitiesByFile)
{
    lua_["apiFile"] = tempFs_.createFile("api.hpp", "enum class Mode { ready };\nint add(int a);\n").string();
    lua_["moduleFile"] = tempFs_.createFile("net.cpp", "import dependency;\nint pick();\n").string();
    auto const docs = tempFs_.createFile("docs.hpp", R"CPP(
/** @fn int add(int a)
 * @brief Adds.
 * @see missing::thing */
/** @fn int gone()
 * @brief Documents nothing. */
/** @page guide Guide
 * @ref missing::page */
/** @page guide Again */
)CPP");
    lua_["docsFile"] = docs.string();
    auto const result = lua_.safe_script(
        R"LUA(
        local project = vibe.project({ apiFile, docsFile, moduleFile }):value()
        local names = { "enums", "functions", "imports", "comments", "documentationDiagnostics" }
        local function select(file)
            local context = project:context({ categories = names, files = { file } })
            local counts = {}
            for index, name in ipairs(names) do counts[index] = #context[name] end
            return table.concat(counts, " "), context
        end

        -- The function is declared in one file and documented in another, so both select it.
        assert(select(apiFile) == "1 1 0 0 0", select(apiFile))
        assert(select(moduleFile) == "0 1 1 0 0", select(moduleFile))
        local counts, context = select(docsFile)
        assert(counts:match("^0 1 0 "), counts)
        assert(context.functions[1].name == "::add")

        local text = {}
        for _, item in ipairs(context.documentationDiagnostics) do
            assert(item.location.file == docsFile)
            text[#text + 1] = item.message
        end
        text = table.concat(text, "\n")
        for _, expected in ipairs({ "missing::thing", "int gone()", "missing::page", "guide" }) do
            assert(text:find(expected, 1, true), expected .. " is not in:\n" .. text)
        end

        local everywhere = project:context({ categories = { "documentationDiagnostics" } })
        assert(#everywhere.documentationDiagnostics == #context.documentationDiagnostics)
        assert(#project:context().documentationDiagnostics == #context.documentationDiagnostics)
        )LUA",
        sol::script_pass_on_error
    );
    ASSERT_TRUE(result.valid()) << sol::error(result).what();
}

TEST_F(LuaApiTest, WaitsForChangedFiles)
{
    auto const watched = tempFs_.createDir("watched");
    lua_["watched"] = watched.string();
    lua_["changes"] = live::EventSource(std::nullopt, testing::watchCpp(watched), std::chrono::milliseconds(5));
    lua_["added"] = (watched / "added.hpp").string();
    auto const result = lua_.safe_script(
        R"LUA(
        local function fails(options, message)
            local events = vibe.events(options)
            assert(events:has_error() and events:error():find(message, 1, true), message)
        end
        fails({}, "needs input = true or paths")
        fails({ paths = watched, patterns = {} }, "must be lists of strings")
        fails({ paths = { watched } }, "must be lists of strings")
        fails({ paths = { watched }, patterns = { {} } }, "must be lists of strings")
        fails({ paths = { watched .. "/missing" }, patterns = { ".*" } }, "missing")

        local events = vibe.events({ paths = { watched }, patterns = { ".*\\.hpp$" } }):value()
        assert(events:next(0) == nil)
        assert(not vibe.files.write(added, "int added();"):has_error())
        assert(events:next(0) == nil)
        local event = changes:next(10)
        assert(event.kind == "changed" and #event.files == 1 and event.files[1]:match("added%.hpp$"))
        assert(changes:next(0) == nil)
        )LUA",
        sol::script_pass_on_error
    );
    ASSERT_TRUE(result.valid()) << sol::error(result).what();
}

TEST_F(LuaApiTest, ScriptRunnerExposesNamedArguments)
{
    auto const script = tempFs_.createFile(
        "arguments.lua",
        "assert(vibe.args.paths == '../proj/src:../proj/tests')\n"
        "assert(vibe.args.root == '../proj')\n"
        "assert(vibe.args.empty == '')\n"
        "assert(vibe.args.option == 'a=b')\n"
        "return true\n"
    );
    auto result =
        lua::LuaScriptRunner(
            ScriptPath(script),
            {
                {"paths", "../proj/src:../proj/tests"},
                {"root", "../proj"},
                {"empty", ""},
                {"option", "a=b"},
            }
        )
            .execute();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, lua::ScriptOutcome::Passed);
}

}  // namespace vibe::testing
