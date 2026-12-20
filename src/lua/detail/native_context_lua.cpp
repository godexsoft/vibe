#include "lua/detail/native_context_lua.hpp"

#include "analysis/project.hpp"
#include "core/types.hpp"
#include "lua/detail/lua_value.hpp"
#include "render/context_schema.hpp"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

namespace vibe::lua::detail {

#define VIBE_DEFINE_TO_LUA(Type)                     \
    void toLua(LuaValue& output, Type const& value)  \
    {                                                \
        serialization::detail::write(output, value); \
    }
VIBE_SERIALIZED_MODEL_TYPES(VIBE_DEFINE_TO_LUA)
#undef VIBE_DEFINE_TO_LUA

std::expected<sol::table, std::string>
contextToLuaDirect(sol::state_view lua, Context const& context, ContextSelection const& selection)
{
    static constexpr auto kNamespaces = "namespaces";
    static constexpr auto kClasses = "classes";
    static constexpr auto kStructs = "structs";
    static constexpr auto kUnions = "unions";
    static constexpr auto kConcepts = "concepts";
    static constexpr auto kEnums = "enums";
    static constexpr auto kTypeAliases = "typeAliases";
    static constexpr auto kVariables = "variables";
    static constexpr auto kFiles = "files";
    static constexpr auto kMacros = "macros";
    static constexpr auto kModules = "modules";
    static constexpr auto kImports = "imports";
    static constexpr auto kCompileTimeConstructs = "compileTimeConstructs";
    static constexpr auto kFunctions = "functions";
    static constexpr auto kMemberFunctions = "memberFunctions";
    static constexpr auto kComments = "comments";
    static constexpr auto kUnknownContextCategory = "Unknown context category: ";

    auto* previous = luaValueState();
    setLuaValueState(lua.lua_state());
    try {
        LuaValue value = LuaValue::object();
        if (selection.categories.empty()) {
            toLua(value, context);
        } else {
            auto const emit = [&](std::string const& category, auto const& entities) {
                LuaValue array = LuaValue::array();
                auto const found = selection.fields.find(category);
                auto const* fields = found == selection.fields.end() ? nullptr : &found->second;
                for (auto const& entity : entities) {
                    if (selection.filterByFiles) {
                        auto const inFile = [&](auto const& range) {
                            return selection.files.contains(analysis::fileKey(range.file));
                        };
                        if constexpr (requires { entity.locations; }) {
                            if (!std::ranges::any_of(entity.locations, inFile))
                                continue;
                        } else if constexpr (requires { entity.location; }) {
                            if (!inFile(entity.location))
                                continue;
                        }
                    }

                    LuaValue item;
                    item.setAllowedFields(fields);
                    toLua(item, entity);
                    array.pushBack(std::move(item));
                }

                value[category] = std::move(array);
            };
            for (auto const& category : selection.categories) {
#define VIBE_CATEGORY(name, member)     \
    if (category == (name)) {           \
        emit(category, context.member); \
        continue;                       \
    }
                VIBE_CATEGORY(kNamespaces, namespaces)
                VIBE_CATEGORY(kClasses, classes)
                VIBE_CATEGORY(kStructs, structs)
                VIBE_CATEGORY(kUnions, unions)
                VIBE_CATEGORY(kConcepts, concepts)
                VIBE_CATEGORY(kEnums, enums)
                VIBE_CATEGORY(kTypeAliases, typeAliases)
                VIBE_CATEGORY(kVariables, variables)
                VIBE_CATEGORY(kFiles, files)
                VIBE_CATEGORY(kMacros, macros)
                VIBE_CATEGORY(kModules, modules)
                VIBE_CATEGORY(kImports, imports)
                VIBE_CATEGORY(kCompileTimeConstructs, compileTimeConstructs)
                VIBE_CATEGORY(kFunctions, functions)
                VIBE_CATEGORY(kMemberFunctions, memberFunctions)
                VIBE_CATEGORY(kComments, comments)
#undef VIBE_CATEGORY
                setLuaValueState(previous);
                return std::unexpected(kUnknownContextCategory + category);
            }
        }

        auto result = value.get().as<sol::table>();
        setLuaValueState(previous);
        return result;
    } catch (std::exception const& error) {
        setLuaValueState(previous);
        return std::unexpected(error.what());
    }
}

}  // namespace vibe::lua::detail
