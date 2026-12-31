#include "lua/detail/treesitter_bindings.hpp"

#include "analysis/syntax.hpp"
#include "lua/detail/conversions.hpp"
#include "lua/lua_types.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_query.hpp"
#include "util/treesitter_views.hpp"

#include <fn/inspect.hpp>
#include <fn/transform.hpp>
#include <fn/transform_error.hpp>
#include <sol/object.hpp>
#include <sol/property.hpp>
#include <sol/protected_function.hpp>
#include <sol/protected_function_result.hpp>
#include <sol/state_view.hpp>
#include <sol/types.hpp>
#include <sol/usertype.hpp>
#include <spdlog/spdlog.h>
#include <tree_sitter/api.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::lua::detail {
namespace {

/**
 * @brief A stateful iterator handed to a Lua generic `for`, returning nil when exhausted.
 *
 * Iterators are returned as this one named type, never as bare lambdas: sol2 keys a callable's
 * metatable by its demangled type name, and GCC gives every lambda with the same signature in the
 * same function the same name, so two lambda iterators would share one `__call` and run each other's
 * code on the wrong captures.
 */
using LuaIterator = std::function<sol::object(sol::this_state)>;

constexpr auto kAlreadyRegisteredLog = "Tree-sitter types already registered.";
constexpr auto kRegisteringTypesLog = "Registering Tree-sitter types in Lua";
constexpr auto kTypeMethod = "type";
constexpr auto kSymbolMethod = "symbol_id";
constexpr auto kTextMethod = "text";
constexpr auto kTextSourceRequiredLog = "{}:text() requires the source string as an argument.";
constexpr auto kChildMethod = "child";
constexpr auto kNamedChildMethod = "namedChild";
constexpr auto kChildCountMethod = "childCount";
constexpr auto kNamedChildCountMethod = "namedChildCount";
constexpr auto kParentMethod = "parent";
constexpr auto kNextSiblingMethod = "nextSibling";
constexpr auto kPrevSiblingMethod = "prevSibling";
constexpr auto kNextNamedSiblingMethod = "nextNamedSibling";
constexpr auto kPrevNamedSiblingMethod = "prevNamedSibling";
constexpr auto kStartByteMethod = "startByte";
constexpr auto kEndByteMethod = "endByte";
constexpr auto kStartPointMethod = "startPoint";
constexpr auto kEndPointMethod = "endPoint";
constexpr auto kIsNullMethod = "isNull";
constexpr auto kIsNamedMethod = "isNamed";
constexpr auto kIsMissingMethod = "isMissing";
constexpr auto kHasErrorMethod = "hasError";
constexpr auto kQueryMethod = "query";
constexpr auto kChildByFieldNameMethod = "childByFieldName";
constexpr auto kChildrenMethod = "children";
constexpr auto kNamedChildrenMethod = "namedChildren";
constexpr auto kSexpMethod = "sexp";
constexpr auto kRowProperty = "row";
constexpr auto kColumnProperty = "column";
constexpr auto kRootNodeMethod = "rootNode";
constexpr auto kNodeTypeName = "Node";
constexpr auto kPointTypeName = "Point";
constexpr auto kAstTypeName = "AST";
constexpr auto kRegisteredTypesLog = "Registered Tree-sitter Node, Point, and AST types in Lua";

constexpr auto kQueryCacheLimit = 64uz;

namespace ranges = vibe::util::ranges;

/**
 * Spells run queries in loops, so compiled patterns are cached per thread and language.
 */
std::expected<std::shared_ptr<ts::Query const>, ts::QueryError>
compiledQuery(ts::Language const& language, std::string const& pattern)
{
    using Key = std::pair<TSLanguage const*, std::string>;
    thread_local std::map<Key, std::shared_ptr<ts::Query const>> cache;

    auto key = Key{language.raw(), pattern};
    if (auto const found = cache.find(key); found != cache.end())
        return found->second;

    if (cache.size() >= kQueryCacheLimit)
        cache.clear();

    auto share = [](ts::Query&& query) { return std::make_shared<ts::Query const>(std::move(query)); };
    auto remember = [&](std::shared_ptr<ts::Query const> const& query) { cache.emplace(std::move(key), query); };

    return ts::Query::compile(language, pattern) | fn::transform(share) | fn::inspect(remember);
}

/**
 * @brief Wraps a node from the same tree as @p owner, or returns nil when there is none.
 */
sol::object
relative(sol::this_state state, LuaNode const& owner, std::optional<ts::Node> const& node)
{
    if (not node.has_value())
        return sol::make_object(state, sol::lua_nil);

    return sol::make_object(state, LuaNode{.node = *node, .tree = owner.tree});
}

/**
 * @brief Collects nodes from the same tree as @p owner into a 1-based Lua array.
 */
template <std::ranges::input_range Nodes>
sol::table
nodeList(sol::this_state state, LuaNode const& owner, Nodes&& nodes)
{
    auto list = sol::state_view(state).create_table();
    for (ts::Node const& node : std::forward<Nodes>(nodes))
        list.add(LuaNode{.node = node, .tree = owner.tree});

    return list;
}

}  // namespace

void
registerTreeSitterTypes(sol::state_view lua)
{
    static constexpr auto kId = "id";
    static constexpr auto kUnparen = "unparen";
    static constexpr auto kKey = "key";
    static constexpr auto kOperator = "operator";
    static constexpr auto kConjuncts = "conjuncts";
    static constexpr auto kImpliesWhen = "impliesWhen";
    static constexpr auto kContains = "contains";
    static constexpr auto kDeclaredIdentifier = "declaredIdentifier";
    static constexpr auto kExecutesUnconditionallyWithin = "executesUnconditionallyWithin";
    static constexpr auto kConditionalExpression = "conditional_expression";
    static constexpr auto kLambdaExpression = "lambda_expression";
    static constexpr auto kBinaryExpression = "binary_expression";
    static constexpr auto kLogicalAndOperator = "&&";
    static constexpr auto kLogicalOrOperator = "||";
    static constexpr auto kAnd = "and";
    static constexpr auto kOr = "or";
    static constexpr auto kEachNamedChild = "eachNamedChild";
    static constexpr auto kEachAncestor = "eachAncestor";

    if (lua[kNodeTypeName].valid()) {
        spdlog::trace(kAlreadyRegisteredLog);
        return;
    }

    spdlog::trace(kRegisteringTypesLog);

    lua.new_usertype<LuaNode>(
        kNodeTypeName,
        sol::no_constructor,
        kTypeMethod,
        [](LuaNode const& self) { return self.node.type(); },
        kSymbolMethod,
        [](LuaNode const& self) { return self.node.symbol(); },
        kTextMethod,
        [](LuaNode const& self, sol::object const& sourceObj, sol::this_state state) -> sol::object {
            if (sourceObj.is<std::string>())
                return sol::make_object(state, self.node.text(sourceObj.as<std::string_view>()));

            spdlog::warn(kTextSourceRequiredLog, kNodeTypeName);

            return sol::make_object(state, sol::lua_nil);
        },
        kChildMethod,
        [](LuaNode const& self, std::size_t index, sol::this_state state) {
            return relative(state, self, self.node.child(index));
        },
        kNamedChildMethod,
        [](LuaNode const& self, std::size_t index, sol::this_state state) {
            return relative(state, self, self.node.namedChild(index));
        },
        kChildCountMethod,
        [](LuaNode const& self) { return self.node.childCount(); },
        kNamedChildCountMethod,
        [](LuaNode const& self) { return self.node.namedChildCount(); },
        kParentMethod,
        [](LuaNode const& self, sol::this_state state) { return relative(state, self, self.node.parent()); },
        kNextSiblingMethod,
        [](LuaNode const& self, sol::this_state state) { return relative(state, self, self.node.nextSibling()); },
        kPrevSiblingMethod,
        [](LuaNode const& self, sol::this_state state) { return relative(state, self, self.node.prevSibling()); },
        kNextNamedSiblingMethod,
        [](LuaNode const& self, sol::this_state state) { return relative(state, self, self.node.nextNamedSibling()); },
        kPrevNamedSiblingMethod,
        [](LuaNode const& self, sol::this_state state) { return relative(state, self, self.node.prevNamedSibling()); },
        kStartByteMethod,
        [](LuaNode const& self) { return self.node.startByte(); },
        kEndByteMethod,
        [](LuaNode const& self) { return self.node.endByte(); },
        kStartPointMethod,
        [](LuaNode const& self) { return self.node.startPoint(); },
        kEndPointMethod,
        [](LuaNode const& self) { return self.node.endPoint(); },
        kIsNullMethod,
        [](LuaNode const& self) { return self.node.isNull(); },
        kIsNamedMethod,
        [](LuaNode const& self) { return self.node.isNamed(); },
        kIsMissingMethod,
        [](LuaNode const& self) { return self.node.isMissing(); },
        kHasErrorMethod,
        [](LuaNode const& self) { return self.node.hasError(); },
        kChildByFieldNameMethod,
        [](LuaNode const& self, std::string const& field, sol::this_state state) {
            return relative(state, self, self.node.childByFieldName(field));
        },
        kChildrenMethod,
        [](LuaNode const& self, sol::this_state state) {
            return nodeList(state, self, ts::views::children(self.node));
        },
        kNamedChildrenMethod,
        [](LuaNode const& self, sol::this_state state) {
            return nodeList(state, self, ts::views::namedChildren(self.node));
        },
        kSexpMethod,
        [](LuaNode const& self) { return self.node.string(); },
        kQueryMethod,
        [](LuaNode const& self, std::string const& pattern, sol::this_state state) -> vibe::lua::LuaResult {
            auto lua = sol::state_view(state);
            auto runQuery = [&](std::shared_ptr<ts::Query const> const& query) {
                auto toCaptures = [&](ts::QueryMatch const& match) {
                    return match.captures()
                        | ranges::fold(lua.create_table(), [&](sol::table captures, auto const& capture) {
                               captures[query->captureName(capture.index)] =
                                   LuaNode{.node = capture.node, .tree = self.tree};

                               return captures;
                           });
                };
                auto const append = [](sol::table matches, sol::table captures) {
                    matches.add(std::move(captures));
                    return matches;
                };

                return self.node
                    | ts::views::matches(*query)
                    | std::views::transform(toCaptures)
                    | ranges::fold(lua.create_table(), append);
            };

            return expectedToLuaResult(
                lua,
                compiledQuery(self.node.language(), pattern)
                    | fn::transform(runQuery)
                    | fn::transform_error([](ts::QueryError error) { return std::move(error.message); })
            );
        }
    );

    // Conveniences that keep the hottest spell loops on the C++ side of the boundary.
    sol::usertype<LuaNode> node = lua[kNodeTypeName];
    node[kId] = [](LuaNode const& self) { return reinterpret_cast<std::uintptr_t>(self.node.raw().id); };
    node[kUnparen] = [](LuaNode const& self) {
        return LuaNode{.node = analysis::syntax::unparen(self.node), .tree = self.tree};
    };
    node[kKey] = [](LuaNode const& self, std::string_view source) { return analysis::syntax::key(self.node, source); };
    node[kOperator] = [](LuaNode const& self, std::string_view source) {
        return analysis::syntax::operatorOf(self.node, source);
    };
    node[kConjuncts] = [](LuaNode const& self, std::string_view source, sol::this_state state) {
        return nodeList(state, self, analysis::syntax::conjuncts(self.node, source));
    };
    node[kImpliesWhen] =
        [](
            LuaNode const& self, bool value, sol::protected_function const& predicate, std::string_view source
        ) -> std::optional<std::string> {
        return analysis::syntax::impliesWhen(
            self.node, value, source, [&](ts::Node const& atom, bool truth) -> std::optional<std::string> {
                sol::protected_function_result const result =
                    predicate(LuaNode{.node = atom, .tree = self.tree}, truth);
                if (!result.valid()) {
                    // sol::error comes from sol2 and its copy constructor may throw; nothing here can change that.
                    throw result.get<sol::error>();  // NOLINT(bugprone-exception-copy-constructor-throws)
                }

                if (result.return_count() > 0 && result.get_type(0) == sol::type::string)
                    return result.get<std::string>(0);

                return std::nullopt;
            }
        );
    };
    node[kContains] = [](LuaNode const& self, LuaNode const& other) {
        return self.node.startByte() <= other.node.startByte() && other.node.endByte() <= self.node.endByte();
    };
    node[kDeclaredIdentifier] = [](LuaNode const& self, sol::this_state state) -> sol::object {
        auto identifier = analysis::syntax::declaredIdentifier(self.node);
        if (not identifier.has_value())
            return sol::make_object(state, sol::lua_nil);

        return sol::make_object(state, LuaNode{.node = *identifier, .tree = self.tree});
    };
    node[kExecutesUnconditionallyWithin] = [](LuaNode const& self, LuaNode const& statement, std::string_view source) {
        if (self.tree != statement.tree
            || self.node.startByte() < statement.node.startByte()
            || self.node.endByte() > statement.node.endByte())
            return false;

        for (auto parent = self.node.parent(); parent; parent = parent->parent()) {
            if (parent->raw().id == statement.node.raw().id)
                return true;

            if (parent->type() == kConditionalExpression || parent->type() == kLambdaExpression)
                return false;

            if (parent->type() == kBinaryExpression) {
                auto const op = analysis::syntax::operatorOf(*parent, source);
                if (op == kLogicalAndOperator || op == kLogicalOrOperator || op == kAnd || op == kOr)
                    return false;
            }
        }

        return false;
    };
    node[kEachNamedChild] = [](LuaNode const& self) {
        auto const children = std::make_shared<std::vector<ts::Node>>(
            ts::views::namedChildren(self.node) | std::ranges::to<std::vector>()
        );

        auto const index = std::make_shared<std::size_t>(0);

        return LuaIterator{[self, children, index](sol::this_state state) -> sol::object {
            if (*index >= children->size())
                return sol::make_object(state, sol::lua_nil);

            return sol::make_object(state, LuaNode{.node = (*children)[(*index)++], .tree = self.tree});
        }};
    };
    node[kEachAncestor] = [](LuaNode const& self) {
        auto const ancestors = std::make_shared<std::vector<ts::Node>>(self.node.ancestors());
        auto const index = std::make_shared<std::size_t>(0);

        return LuaIterator{[self, ancestors, index](sol::this_state state) -> sol::object {
            if (*index >= ancestors->size())
                return sol::make_object(state, sol::lua_nil);

            return sol::make_object(state, LuaNode{.node = (*ancestors)[(*index)++], .tree = self.tree});
        }};
    };

    lua.new_usertype<ts::Point>(
        kPointTypeName,
        sol::constructors<ts::Point(), ts::Point(TSPoint)>(),
        kRowProperty,
        sol::property([](ts::Point const& p) { return p.row; }),
        kColumnProperty,
        sol::property([](ts::Point const& p) { return p.column; })
    );

    // Lua holds every AST through a shared_ptr, so its nodes can share ownership of it.
    lua.new_usertype<ts::Tree>(
        kAstTypeName, sol::no_constructor, kRootNodeMethod, [](std::shared_ptr<ts::Tree> const& self) {
            return LuaNode{.node = self->rootNode(), .tree = self};
        }
    );

    spdlog::debug(kRegisteredTypesLog);
}

}  // namespace vibe::lua::detail
