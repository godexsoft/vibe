#include "lua/detail/project_bindings.hpp"

#include "analysis/clean_files.hpp"
#include "analysis/discovery.hpp"
#include "analysis/flow.hpp"
#include "analysis/model_index.hpp"
#include "analysis/project.hpp"
#include "analysis/resolver.hpp"
#include "analysis/syntax.hpp"
#include "analysis/type_ref.hpp"
#include "core/execution.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "lua/detail/conversions.hpp"
#include "lua/detail/native_context_lua.hpp"
#include "lua/detail/plain_value.hpp"
#include "lua/detail/project_bindings_types.hpp"
#include "lua/detail/treesitter_bindings.hpp"
#include "lua/lua_api.hpp"
#include "lua/lua_types.hpp"
#include "relic/store.hpp"
#include "util/output.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_query.hpp"
#include "util/treesitter_views.hpp"

#include <sol/error.hpp>
#include <sol/function.hpp>
#include <sol/object.hpp>
#include <sol/optional.hpp>
#include <sol/property.hpp>
#include <sol/protected_function.hpp>
#include <sol/protected_function_result.hpp>
#include <sol/state.hpp>
#include <sol/state_view.hpp>
#include <sol/table.hpp>
#include <sol/types.hpp>
#include <sol/usertype.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::lua::detail {
namespace {

using analysis::Flow;
using analysis::Project;
using analysis::TypeRef;

// Lua API names, values, diagnostics, and profiling labels.
constexpr auto kAddTypeRuleKey = "addTypeRule";

constexpr auto kAliasKey = "alias";
constexpr auto kAmbiguousKey = "ambiguous";
constexpr auto kArgsKey = "args";
constexpr auto kArgumentKey = "argument";
constexpr auto kArrowKey = "arrow";
constexpr auto kBasesKey = "bases";
constexpr auto kBeforeKey = "before";
constexpr auto kBetweenKey = "between";
constexpr auto kByNameKey = "byName";
constexpr auto kCallExpressionNodeType = "call_expression";
constexpr auto kCallTargetsKey = "callTargets";
constexpr auto kIdentityKey = "identityKey";
constexpr auto kSpecializationOfKey = "specializationOf";
constexpr auto kSpellArgsKey = "args";
constexpr auto kSpellDirKey = "spellDir";
constexpr auto kCandidatesKey = "candidates";
constexpr auto kCaptureKey = "capture";
constexpr auto kCheckKey = "check";
constexpr auto kCheckedFilesTypeError = "a check needs a 'check' string and a list of 'files'";
constexpr auto kCategoriesKey = "categories";
constexpr auto kChangedKey = "changed";
constexpr auto kConditionElementKind = "condition";
constexpr auto kConstructsKey = "constructs";
constexpr auto kConditionsAtKey = "conditionsAt";
constexpr auto kContextFieldSelectionError = "context field selection requires categories";
constexpr auto kContextKey = "context";
constexpr auto kDeclarationsKey = "declarations";
constexpr auto kDeclarationsChangedKey = "declarationsChanged";
constexpr auto kDeclarationOfKey = "declarationOf";
constexpr auto kDerefKey = "deref";
constexpr auto kDiscoverKey = "discover";
constexpr auto kDistributeGroupDocsKey = "distributeGroupDocs";
constexpr auto kDocumentationKey = "documentation";
constexpr auto kMarkdownRootKey = "markdownRoot";
constexpr auto kElementKey = "element";
constexpr auto kElementOfKey = "elementOf";
constexpr auto kOrderKey = "order";
constexpr auto kOptionsKey = "options";
constexpr auto kLatestBeforeKey = "latestBefore";
constexpr auto kLatestKey = "latest";
constexpr auto kEndByteKey = "endByte";
constexpr auto kEmptyString = "";
constexpr auto kEntryKey = "entry";
constexpr auto kEntryStatus = "entry";
constexpr auto kExceptionsKey = "exceptions";
constexpr auto kExitsKey = "exits";
constexpr auto kFieldExpressionNodeType = "field_expression";
constexpr auto kFieldKey = "field";
constexpr auto kFileKey = "file";
constexpr auto kFieldsKey = "fields";
constexpr auto kFileOfKey = "fileOf";
constexpr auto kFilesKey = "files";
constexpr auto kFilesTableTypeError = "Lua table 'filesTable' must contain only strings.";
constexpr auto kFlowArgumentError = "project:flow needs a function definition or lambda expression";
constexpr auto kFindUncheckedKey = "findUnchecked";
constexpr auto kFlowKey = "flow";
constexpr auto kFlowOfKey = "flowOf";
constexpr auto kFlowUsertypeName = "Flow";
constexpr auto kForeignNodeError = "the node is not from this project; get trees with project:tree(path)";
constexpr auto kFunctionKey = "function";
constexpr auto kFunctionNodeKey = "functionNode";
constexpr auto kGenVerdict = "gen";
constexpr auto kGensKey = "gens";
constexpr auto kGlobalKey = "global";
constexpr auto kGlobalQualifier = "::";
constexpr auto kGuardedStatus = "guarded";
constexpr auto kHoldsKey = "holds";
constexpr auto kIdentifierNodeType = "identifier";
constexpr auto kIncludesDiscoveryMode = "includes";
constexpr auto kIndexedGetKey = "indexedGet";
constexpr auto kInitializerKey = "initializer";
constexpr auto kIsAutoKey = "isAuto";
constexpr auto kIsConstKey = "isConst";
constexpr auto kIsConstructorKey = "isConstructor";
constexpr auto kIsKey = "is";
constexpr auto kIsNoreturnKey = "isNoreturn";
constexpr auto kIsStaticKey = "isStatic";
constexpr auto kIsTemplateKey = "isTemplate";
constexpr auto kIsValueKey = "isValue";
constexpr auto kItemsKey = "items";
constexpr auto kKillVerdict = "kill";
constexpr auto kKindKey = "kind";
constexpr auto kLValueReference = "&";
constexpr auto kLocalKey = "local";
constexpr auto kLocationsKey = "locations";
constexpr auto kLimitKey = "limit";
constexpr auto kQueryLimitError = "project:query limit must be nonnegative";
constexpr auto kLoopsAroundKey = "loopsAround";
constexpr auto kMaxArgsKey = "maxArgs";
constexpr auto kMemberKey = "member";
constexpr auto kMethodsKey = "methods";
constexpr auto kMinArgsKey = "minArgs";
constexpr auto kModuleKey = "module";
constexpr auto kMutatesThisKey = "mutatesThis";
constexpr auto kNameKey = "name";
constexpr auto kNestedKey = "nested";
constexpr auto kNodeKey = "node";
constexpr auto kParameterKey = "parameter";
constexpr auto kParallelErrorPrefix = "project:parallel: ";
constexpr auto kParallelItemError = "project:parallel: {}: {}";
constexpr auto kParseKey = "parse";
constexpr auto kRememberCleanKey = "rememberClean";
constexpr auto kParallelKey = "parallel";
constexpr auto kParallelModuleError = "a module path";
constexpr auto kParallelProgress = "{}/{} {}";
constexpr auto kParallelWorkerError = "the module must return a table with a worker(project, options) function";
constexpr auto kParameterTypesKey = "parameterTypes";
constexpr auto kPatternKey = "pattern";
constexpr auto kPointersKey = "pointers";
constexpr auto kProcessSourcesProfileTitle = "processSources";
constexpr auto kProcessSourcesWallProfileStage = "processSources (wall)";
constexpr auto kProjectFilesTypeError = "vibe.project: files must be strings";
constexpr auto kProjectRootTypeError = "vibe.project: root must be a string";
constexpr auto kProjectProfileTitle = "vibe.project";
constexpr auto kProjectUsertypeName = "Project";
constexpr auto kProjectWallProfileStage = "vibe.project (wall)";
constexpr auto kQualifiedNameKey = "qualifiedName";
constexpr auto kQueryKey = "query";
constexpr auto kRValueReference = "&&";
constexpr auto kReachingKey = "reaching";
constexpr auto kReasonKey = "reason";
constexpr auto kRecordKey = "record";
constexpr auto kRemovedKey = "removed";
constexpr auto kReferenceKey = "reference";
constexpr auto kResolveTypeKey = "resolveType";
constexpr auto kReturnTypeKey = "returnType";
constexpr auto kRootKey = "root";
constexpr auto kSaveKey = "save";
constexpr auto kScopeKey = "scope";
constexpr auto kSetAssertCallsKey = "setAssertCalls";
constexpr auto kSetExitCallsKey = "setExitCalls";
constexpr auto kReplaceFlowPolicyKey = "replaceFlowPolicy";
constexpr auto kStartByteKey = "startByte";
constexpr auto kShortNameKey = "shortName";
constexpr auto kSourceKey = "source";
constexpr auto kStatementElementKind = "statement";
constexpr auto kStatusKey = "status";
constexpr auto kSubscriptKey = "subscript";
constexpr auto kTargetsKey = "targets";
constexpr auto kTemplateKey = "template";
constexpr auto kTemplateParamsKey = "templateParams";
constexpr auto kTextKey = "text";
constexpr auto kThisNodeType = "this";
constexpr auto kTreeKey = "tree";
constexpr auto kTreesKey = "trees";
constexpr auto kTypeKey = "type";
constexpr auto kTypeOfKey = "typeOf";
constexpr auto kTypeRuleNameError = "a type rule needs a 'template' name";
constexpr auto kTypeUsertypeName = "Type";
constexpr auto kTypesKey = "types";
constexpr auto kUnguardedStatus = "unguarded";
constexpr auto kUnknownDeclarationKind = "unknown";
constexpr auto kUnknownDiscoveryModeError = "vibe.project: unknown discover mode: ";
constexpr auto kUpdateKey = "update";
constexpr auto kUpdateProfileStage = "project:update (wall)";
constexpr auto kUpdateProfileTitle = "project:update";
constexpr auto kUpdateFilesTypeError = "project:update: files must be a list of paths";
constexpr auto kUnreachableKey = "unreachable";
constexpr auto kUnreachableStatus = "unreachable";
constexpr auto kValueKey = "value";
constexpr auto kVibeKey = "vibe";
constexpr auto kWorkerKey = "worker";

std::optional<relic::Store>
relicsOf(std::filesystem::path const& projectRoot)
{
    // Without a place for relics, a project is scanned every time.
    auto store = relic::Store::open(projectRoot);

    return store.has_value() ? std::optional(std::move(*store)) : std::nullopt;
}

Project::File&
fileFor(LuaProject const& self, LuaNode const& node)
{
    auto* file = self.project->fileOf(node.tree.get());
    if (file == nullptr)
        throw sol::error(kForeignNodeError);

    return *file;
}

Flow const&
flowFor(LuaFlow const& self)
{
    // Callers hold the file lock. A policy change clears cached flows, so resolve
    // the function again rather than retaining a pointer into that cache.
    return self.project->flow(*self.file, self.function);
}

ts::Node
flowNode(LuaFlow const& self, LuaNode const& node)
{
    if (node.tree.get() != self.tree.get())
        throw sol::error(kForeignNodeError);

    return node.node;
}

Project::File&
fileAt(LuaProject const& self, std::string const& path)
{
    auto file = self.project->file(path);
    if (not file.has_value())
        throw sol::error(file.error());

    return **file;
}

/**
 * @brief Holds a file's lock for queries that use its resolver or flows, which other threads may share.
 */
std::unique_lock<std::recursive_mutex>
lockFile(Project::File& file)
{
    return std::unique_lock(file.mutex);
}

/**
 * @brief Copies the string values of a Lua table, in iteration order.
 *
 * Table iterators hold a place on the Lua stack, so they work in range-for but not in range adaptors, which copy them.
 */
std::vector<std::string>
stringsOf(sol::table const& table)
{
    std::vector<std::string> strings;
    for (auto const& [key, value] : table)
        strings.push_back(value.as<std::string>());

    return strings;
}

/**
 * @brief Copies the nodes of a Lua sequence of nodes.
 */
std::vector<ts::Node>
nodesOf(LuaFlow const& flow, sol::table const& sequence)
{
    return std::views::iota(1uz, sequence.size() + 1)
        | std::views::transform([&](std::size_t index) { return flowNode(flow, sequence.get<LuaNode>(index)); })
        | std::ranges::to<std::vector>();
}

sol::object
typeObject(sol::this_state state, std::optional<TypeRef> type)
{
    if (not type.has_value())
        return sol::make_object(state, sol::lua_nil);

    return sol::make_object(state, std::move(*type));
}

sol::object
nodeObject(sol::this_state state, std::optional<ts::Node> const& node, std::shared_ptr<ts::Tree const> const& tree)
{
    if (not node.has_value())
        return sol::make_object(state, sol::lua_nil);

    return sol::make_object(state, LuaNode{.node = *node, .tree = tree});
}

sol::table
nodeTable(sol::this_state state, std::vector<ts::Node> const& nodes, std::shared_ptr<ts::Tree const> const& tree)
{
    auto table = sol::state_view(state).create_table(static_cast<int>(nodes.size()), 0);
    for (auto const& node : nodes)
        table.add(LuaNode{.node = node, .tree = tree});

    return table;
}

std::string
declarationKind(analysis::Declaration::Kind kind)
{
    switch (kind) {
        case analysis::Declaration::Kind::Local:
            return kLocalKey;
        case analysis::Declaration::Kind::Parameter:
            return kParameterKey;
        case analysis::Declaration::Kind::Capture:
            return kCaptureKey;
        case analysis::Declaration::Kind::Field:
            return kFieldKey;
        case analysis::Declaration::Kind::Global:
            return kGlobalKey;
        case analysis::Declaration::Kind::Function:
            return kFunctionKey;
    }

    return kUnknownDeclarationKind;
}

sol::table
callableTable(sol::state_view lua, analysis::Callable const& callable)
{
    auto table = lua.create_table();
    table[kNameKey] = callable.name;
    table[kIdentityKey] = callable.identityKey;
    if (!callable.specializationOf.empty())
        table[kSpecializationOfKey] = callable.specializationOf;

    table[kRecordKey] = callable.record;
    table[kScopeKey] = callable.scope;
    table[kReturnTypeKey] = callable.returnType;
    table[kMinArgsKey] = callable.minArgs;
    table[kMaxArgsKey] =
        callable.maxArgs == static_cast<std::size_t>(-1) ? -1 : static_cast<long long>(callable.maxArgs);
    table[kParameterTypesKey] = sol::as_table(callable.parameterTypes);
    table[kIsTemplateKey] = callable.isTemplate;
    table[kIsConstKey] = callable.isConst;
    table[kIsStaticKey] = callable.isStatic;
    table[kIsNoreturnKey] = callable.isNoreturn;
    table[kIsConstructorKey] = callable.isConstructor;
    table[kQualifiedNameKey] = callable.record.empty()
        ? (callable.scope.empty() ? kGlobalQualifier : callable.scope + kGlobalQualifier) + callable.name
        : callable.record + kGlobalQualifier + callable.name;
    auto locations = lua.create_table();
    for (auto const& location : callable.locations) {
        auto range = lua.create_table();
        range[kFileKey] = location.file.string();
        range[kStartByteKey] = location.start.byte;
        range[kEndByteKey] = location.end.byte;
        locations.add(range);
    }

    table[kLocationsKey] = locations;

    return table;
}

std::shared_ptr<ts::Query const>
compiled(std::string const& pattern)
{
    thread_local std::map<std::string, std::shared_ptr<ts::Query const>> cache;
    if (auto const found = cache.find(pattern); found != cache.end())
        return found->second;

    auto query = ts::Query::compile(ts::Language(tree_sitter_cpp()), pattern);
    if (not query.has_value())
        throw sol::error(query.error().message);

    auto shared = std::make_shared<ts::Query const>(std::move(*query));
    cache.emplace(pattern, shared);

    return shared;
}

bool
matchesHead(TypeRef const& type, std::unordered_set<std::string> const& names)
{
    auto const head = type.head();
    return names.contains(head) || names.contains(kGlobalQualifier + head);
}

std::string
verdictText(Flow::Holds::Status status)
{
    switch (status) {
        case Flow::Holds::Status::Guarded:
            return kGuardedStatus;
        case Flow::Holds::Status::Unguarded:
            return kUnguardedStatus;
        case Flow::Holds::Status::Entry:
            return kEntryStatus;
        case Flow::Holds::Status::Unreachable:
            return kUnreachableStatus;
    }

    return kEntryStatus;
}

/**
 * @brief Adapts a Lua `classify(node, kind[, value])` to the flow engine's classifier.
 *
 * The Lua function returns `"gen"` or `"kill"` and an optional reason, or nothing. An error it raises
 * propagates out of the flow query.
 */
Flow::Classifier
luaClassifier(sol::protected_function const& classify, std::shared_ptr<ts::Tree const> const& tree)
{
    return [classify, tree](ts::Node const& element, Flow::Kind kind, std::optional<bool> value) {
        auto const kindName = kind == Flow::Kind::Condition ? kConditionElementKind : kStatementElementKind;
        sol::protected_function_result const result = value
            ? classify(LuaNode{.node = element, .tree = tree}, kindName, *value)
            : classify(LuaNode{.node = element, .tree = tree}, kindName);
        if (!result.valid()) {
            // sol::error comes from sol2 and its copy constructor may throw; nothing here can change that.
            throw result.get<sol::error>();  // NOLINT(bugprone-exception-copy-constructor-throws)
        }

        Flow::Classification classification;
        if (result.return_count() > 0 && result.get_type(0) == sol::type::string) {
            auto const verdict = result.get<std::string>(0);
            if (verdict == kGenVerdict) {
                classification.verdict = Flow::Verdict::Gen;
            } else if (verdict == kKillVerdict) {
                classification.verdict = Flow::Verdict::Kill;
            }
        }

        if (result.return_count() > 1 && result.get_type(1) == sol::type::string)
            classification.reason = result.get<std::string>(1);

        return classification;
    };
}

/**
 * @brief The gens of a flow answer as Lua tables `{ node, reason, value }`.
 */
sol::table
gensTable(sol::this_state state, std::vector<Flow::Gen> const& gens, std::shared_ptr<ts::Tree const> const& tree)
{
    auto table = sol::state_view(state).create_table(static_cast<int>(gens.size()), 0);
    for (auto const& gen : gens) {
        auto entry = sol::state_view(state).create_table();
        entry[kNodeKey] = LuaNode{.node = gen.node, .tree = tree};
        entry[kReasonKey] = gen.reason;
        if (gen.value.has_value())
            entry[kValueKey] = *gen.value;

        table.add(entry);
    }

    return table;
}

analysis::TypeRule
ruleFromTable(sol::table const& table)
{
    analysis::TypeRule rule;
    rule.name = table.get<sol::optional<std::string>>(kTemplateKey)
                    .value_or(table.get<sol::optional<std::string>>(kNameKey).value_or(kEmptyString));
    if (rule.name.empty())
        throw sol::error(kTypeRuleNameError);

    auto const text = [&](std::string_view key) {
        return table.get<sol::optional<std::string>>(key).value_or(kEmptyString);
    };
    rule.deref = text(kDerefKey);
    rule.arrow = text(kArrowKey);
    rule.subscript = text(kSubscriptKey);
    rule.element = text(kElementKey);
    rule.indexedGet = table.get_or(kIndexedGetKey, false);
    auto const copy = [&](std::string_view key, auto& target) {
        if (auto const entries = table.get<sol::optional<sol::table>>(key)) {
            for (auto const& [name, value] : *entries)
                target[name.as<std::string>()] = value.as<std::string>();
        }
    };
    copy(kMethodsKey, rule.methods);
    copy(kFieldsKey, rule.fields);
    copy(kNestedKey, rule.nested);

    return rule;
}

std::string
errorText(sol::protected_function_result const& result)
{
    sol::error const error = result;
    return error.what();
}

/**
 * @brief Loads a parallel module in @p lua and returns the function its `worker(project, options)` makes.
 */
sol::protected_function
makeWorker(
    sol::state_view lua,
    std::string const& module,
    std::shared_ptr<Project> const& project,
    PlainValue const& options
)
{
    sol::protected_function const load = lua["dofile"];
    auto const loaded = load(module);
    if (!loaded.valid())
        throw sol::error(kParallelErrorPrefix + errorText(loaded));

    sol::object const table = loaded;
    sol::object const factory =
        table.get_type() == sol::type::table ? table.as<sol::table>()[kWorkerKey] : sol::object{};
    if (factory.get_type() != sol::type::function)
        throw sol::error(std::string(kParallelErrorPrefix) + kParallelWorkerError);

    auto const made = factory.as<sol::protected_function>()(LuaProject{.project = project}, fromPlain(lua, options));
    if (!made.valid())
        throw sol::error(kParallelErrorPrefix + errorText(made));

    sol::object const run = made;
    if (run.get_type() != sol::type::function)
        throw sol::error(std::string(kParallelErrorPrefix) + kParallelWorkerError);

    return run.as<sol::protected_function>();
}

std::unique_ptr<WorkerState>
makeWorkerState(
    std::string const& module,
    std::shared_ptr<Project> const& project,
    PlainValue const& options,
    PlainValue const& spellArgs,
    sol::optional<std::string> const& spellDir
)
{
    auto worker = std::make_unique<WorkerState>();
    openSpellLibraries(worker->lua);
    sol::state_view const view(worker->lua.lua_state());
    registerVibeApi(view);
    sol::table api = view[kVibeKey];
    api[kSpellArgsKey] = fromPlain(view, spellArgs);
    if (spellDir.has_value())
        api[kSpellDirKey] = *spellDir;

    worker->run = makeWorker(view, module, project, options);

    return worker;
}

/**
 * @brief `project:parallel{ module, items, options, status }`: runs a module's worker on each item on the shared
 * pool, with one Lua state per worker, and returns the results in item order.
 */
sol::table
runParallel(std::shared_ptr<Project> const& project, sol::table const& spec, sol::state_view lua)
{
    auto const module = spec.get<sol::optional<std::string>>(kModuleKey);
    if (not module.has_value())
        throw sol::error(std::string(kParallelErrorPrefix) + kParallelModuleError);

    auto const items =
        spec.get<sol::optional<std::vector<std::string>>>(kItemsKey).value_or(std::vector<std::string>{});
    auto const options = toPlain(spec.get<sol::object>(kOptionsKey));
    if (not options.has_value())
        throw sol::error(kParallelErrorPrefix + options.error());

    sol::table const api = lua[kVibeKey];
    auto const spellArgs = toPlain(api.get<sol::object>(kSpellArgsKey));
    if (not spellArgs.has_value())
        throw sol::error(kParallelErrorPrefix + spellArgs.error());

    auto const spellDir = api.get<sol::optional<std::string>>(kSpellDirKey);
    auto const status = spec.get<sol::optional<std::string>>(kStatusKey);

    // Setup that configures the project, such as its flow policy, takes effect here, before any worker starts.
    std::ignore = makeWorker(lua, *module, project, *options);

    std::vector<std::unique_ptr<WorkerState>> workers(core::parallelWorkerCount(items.size()));
    std::vector<std::expected<PlainValue, std::string>> results(items.size());
    std::atomic<bool> failed{false};
    std::atomic<std::size_t> done{0};
    {
        Project::Concurrent const concurrent(*project);
        core::parallelForWorkers(items.size(), [&](std::size_t worker, std::size_t index) {
            if (failed)
                return;

            results[index] = [&] -> std::expected<PlainValue, std::string> {
                try {
                    auto& state = workers[worker];
                    if (!state)
                        state = makeWorkerState(*module, project, *options, *spellArgs, spellDir);

                    auto const returned = state->run(items[index]);
                    if (!returned.valid())
                        return std::unexpected(errorText(returned));

                    return toPlain(returned.get<sol::object>());
                } catch (std::exception const& error) {
                    return std::unexpected(error.what());
                }
            }();
            if (not results[index].has_value())
                failed = true;

            if (status.has_value()) {
                auto const progress = std::format(kParallelProgress, ++done, items.size(), items[index]);
                output::status(output::StatusSection{*status}, output::StatusText{progress});
            }
        });
        core::parallelFor(workers.size(), [&](std::size_t worker) { workers[worker].reset(); });
    }

    auto const failure = std::ranges::find_if(results, [](auto const& result) { return not result.has_value(); });
    if (failure != results.end()) {
        auto const& item = items[static_cast<std::size_t>(failure - results.begin())];
        throw sol::error(std::format(kParallelItemError, item, failure->error()));
    }

    auto table = lua.create_table(static_cast<int>(results.size()), 0);
    for (auto const [index, result] : std::views::enumerate(results))
        table[index + 1] = fromPlain(lua, *result);

    return table;
}

sol::table
pathTable(sol::state_view lua, std::vector<std::filesystem::path> const& paths)
{
    auto table = lua.create_table(static_cast<int>(paths.size()), 0);
    for (auto const& path : paths)
        table.add(path.string());

    return table;
}

/**
 * @brief Reads a Lua sequence of `{ check, files, declarations }` tables.
 */
std::vector<analysis::CheckedFiles>
checkedFilesOf(sol::table const& checks)
{
    std::vector<analysis::CheckedFiles> result;
    for (auto const& check : checks.as<std::vector<sol::table>>()) {
        auto const name = check.get<sol::optional<std::string>>(kCheckKey);
        auto const files = check.get<sol::optional<std::vector<std::string>>>(kFilesKey);
        if (!name || !files)
            throw sol::error(kCheckedFilesTypeError);

        result.push_back({
            .check = *name,
            .files = std::vector<std::filesystem::path>(std::from_range, *files),
            .usesDeclarations = check.get_or(kDeclarationsKey, false),
        });
    }

    return result;
}

LuaResult
updateProject(LuaProject& self, sol::table const& files, sol::this_state state)
{
    sol::state_view lua(state);
    std::vector<std::filesystem::path> paths;
    for (auto const& [key, value] : files) {
        if (!value.is<std::string>())
            return LuaResult(lua, std::string(kUpdateFilesTypeError));

        paths.emplace_back(value.as<std::string>());
    }

    auto update = [&] {
        core::profile::Timer const timer(kUpdateProfileStage);
        return self.project->update(paths);
    }();
    core::profile::report(kUpdateProfileTitle);
    if (!update.has_value())
        return LuaResult(lua, std::move(update).error());

    if (update->project != nullptr) {
        // Nodes and flows that the spell holds keep the old project alive.
        self.project = std::move(update->project);
        self.context = sol::reference();
    }

    auto result = lua.create_table_with(
        kChangedKey,
        pathTable(lua, update->changed),
        kRemovedKey,
        pathTable(lua, update->removed),
        kDeclarationsChangedKey,
        update->declarationsChanged
    );

    return LuaResult(lua, sol::object(std::move(result)));
}

}  // namespace

void
registerProjectTypes(sol::state_view lua)
{
    if (lua[kProjectUsertypeName].valid())
        return;

    lua.new_usertype<TypeRef>(
        kTypeUsertypeName,
        sol::no_constructor,
        kNameKey,
        sol::property([](TypeRef const& self) { return self.global ? kGlobalQualifier + self.head() : self.head(); }),
        kShortNameKey,
        sol::property([](TypeRef const& self) { return self.shortName(); }),
        kTextKey,
        sol::property([](TypeRef const& self) { return self.text(); }),
        kArgsKey,
        sol::property([](TypeRef const& self, sol::this_state state) {
            auto table = sol::state_view(state).create_table();
            for (auto const& arg : self.args())
                table.add(arg);

            return table;
        }),
        kIsConstKey,
        sol::property([](TypeRef const& self) { return self.isConst(); }),
        kReferenceKey,
        sol::property([](TypeRef const& self) -> std::string {
            switch (self.reference) {
                case TypeRef::Reference::LValue:
                    return kLValueReference;
                case TypeRef::Reference::RValue:
                    return kRValueReference;
                case TypeRef::Reference::None:
                    break;
            }

            return {};
        }),
        kPointersKey,
        sol::property([](TypeRef const& self) { return self.pointers.size(); }),
        kIsAutoKey,
        sol::property([](TypeRef const& self) { return self.isAuto(); }),
        kIsValueKey,
        sol::property([](TypeRef const& self) { return self.isValue; }),
        kByNameKey,
        sol::property([](TypeRef const& self) { return self.byName; }),
        kAliasKey,
        sol::property([](TypeRef const& self, sol::this_state state) {
            return self.alias ? sol::make_object(state, *self.alias) : sol::make_object(state, sol::lua_nil);
        }),
        kIsKey,
        [](TypeRef const& self, std::string_view name) {
            auto const head = self.head();
            if (name.starts_with(kGlobalQualifier))
                return self.global && name.substr(2) == head;

            return head == name;
        },
        sol::meta_function::to_string,
        [](TypeRef const& self) { return self.text(); }
    );

    lua.new_usertype<LuaFlow>(
        kFlowUsertypeName,
        sol::no_constructor,
        kFunctionNodeKey,
        [](LuaFlow const& self) { return LuaNode{.node = self.function, .tree = self.tree}; },
        kElementOfKey,
        [](LuaFlow const& self, LuaNode const& node, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            auto const& flow = flowFor(self);
            auto const element = flow.elementOf(flowNode(self, node));

            return element ? nodeObject(state, flow.elements()[*element].node, self.tree)
                           : sol::make_object(state, sol::lua_nil);
        },
        kOrderKey,
        [](LuaFlow const& self, LuaNode const& first, LuaNode const& second) {
            auto const lock = lockFile(*self.file);
            return flowFor(self).order(flowNode(self, first), flowNode(self, second));
        },
        kLatestBeforeKey,
        [](LuaFlow const& self, LuaNode const& target, sol::table const& events, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            auto result = sol::state_view(state).create_table();
            for (auto const index : flowFor(self).latestBefore(flowNode(self, target), nodesOf(self, events)))
                result.add(index + 1);

            return result;
        },
        kLatestKey,
        [](LuaFlow const& self, sol::table const& events, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            auto result = sol::state_view(state).create_table();
            for (auto const index : flowFor(self).latest(nodesOf(self, events)))
                result.add(index + 1);

            return result;
        },
        kHoldsKey,
        [](LuaFlow const& self, LuaNode const& node, sol::protected_function const& classify, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            Project::Concurrent const activeQuery(*self.project);
            auto const answer = flowFor(self).holds(flowNode(self, node), luaClassifier(classify, self.tree));

            return std::make_tuple(verdictText(answer.status), gensTable(state, answer.gens, self.tree));
        },
        kReachingKey,
        [](LuaFlow const& self,
           LuaNode const& node,
           sol::protected_function const& classify,
           sol::optional<sol::table> const& options,
           sol::this_state state) {
            auto const lock = lockFile(*self.file);
            Flow::Paths paths;
            if (options.has_value())
                paths.exceptions = options->get_or(kExceptionsKey, true);

            Project::Concurrent const activeQuery(*self.project);
            auto const answer = flowFor(self).reaching(flowNode(self, node), luaClassifier(classify, self.tree), paths);
            auto table = sol::state_view(state).create_table();
            table[kGensKey] = gensTable(state, answer.gens, self.tree);
            table[kEntryKey] = answer.entry;
            table[kUnreachableKey] = answer.unreachable;

            return table;
        },
        kConditionsAtKey,
        [](LuaFlow const& self, LuaNode const& node, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            auto table = sol::state_view(state).create_table();
            for (auto const& condition : flowFor(self).conditionsAt(flowNode(self, node))) {
                auto entry = sol::state_view(state).create_table();
                entry[kNodeKey] = LuaNode{.node = condition.node, .tree = self.tree};
                entry[kValueKey] = condition.value;
                entry[kKindKey] = condition.kind;
                table.add(entry);
            }

            return table;
        },
        kBeforeKey,
        [](LuaFlow const& self, LuaNode const& node, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            return nodeTable(state, flowFor(self).before(flowNode(self, node)), self.tree);
        },
        kBetweenKey,
        [](LuaFlow const& self, LuaNode const& from, LuaNode const& to, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            return nodeTable(state, flowFor(self).between(flowNode(self, from), flowNode(self, to)), self.tree);
        },
        kExitsKey,
        [](LuaFlow const& self, LuaNode const& statement) {
            auto const lock = lockFile(*self.file);
            return !flowFor(self).canFallThrough(flowNode(self, statement));
        },
        kLoopsAroundKey,
        [](LuaFlow const& self, LuaNode const& node, sol::this_state state) {
            auto const lock = lockFile(*self.file);
            return nodeTable(state, flowFor(self).loopsAround(flowNode(self, node)), self.tree);
        }
    );

    lua.new_usertype<LuaProject>(
        kProjectUsertypeName,
        sol::no_constructor,
        kContextKey,
        [](LuaProject& self, sol::optional<sol::table> options, sol::this_state state) -> sol::object {
            if (options) {
                ContextSelection selection;
                if (auto categories = options->get<sol::optional<sol::table>>(kCategoriesKey))
                    selection.categories = stringsOf(*categories);

                if (auto fields = options->get<sol::optional<sol::table>>(kFieldsKey)) {
                    for (auto const& [category, values] : *fields)
                        selection.fields[category.as<std::string>()].insert_range(stringsOf(values.as<sol::table>()));
                }

                if (auto files = options->get<sol::optional<sol::table>>(kFilesKey)) {
                    selection.filterByFiles = true;
                    for (auto const& path : stringsOf(*files))
                        selection.files.insert(analysis::fileKey(path));
                }

                if (selection.categories.empty() && (!selection.fields.empty() || selection.filterByFiles))
                    throw sol::error(kContextFieldSelectionError);

                auto table = contextToLuaDirect(sol::state_view(state), self.project->context(), selection);
                if (not table.has_value())
                    throw sol::error(table.error());

                return sol::make_object(state, *table);
            }

            if (!self.context.valid()) {
                auto table = contextToLua(sol::state_view(state), self.project->context());
                if (not table.has_value())
                    throw sol::error(table.error());

                self.context = sol::reference(state, *table);
            }

            return sol::object(self.context);
        },
        kUpdateKey,
        updateProject,
        kSaveKey,
        [](LuaProject const& self, sol::this_state state) {
            return expectedToLuaResult(sol::state_view(state), self.project->save());
        },
        kFilesKey,
        [](LuaProject const& self, sol::this_state state) {
            auto table = sol::state_view(state).create_table();
            for (auto const& path : self.project->inputs())
                table.add(path.string());

            return table;
        },
        kTreeKey,
        [](LuaProject const& self, std::string const& path) { return fileAt(self, path).tree; },
        kSourceKey,
        [](LuaProject const& self, std::string const& path) {
            auto const source = self.project->source(path);
            if (!source.has_value())
                throw sol::error(source.error());

            return source->get();
        },
        kParseKey,
        [](LuaProject const& self, sol::table const& files) {
            self.project->parse(std::vector<std::filesystem::path>(std::from_range, stringsOf(files)));
        },
        kFindUncheckedKey,
        [](LuaProject const& self, sol::table const& checks, sol::this_state state) -> sol::object {
            auto lua = sol::state_view(state);
            auto const unchecked = analysis::findUnchecked(*self.project, checkedFilesOf(checks));
            if (!unchecked.has_value())
                return sol::make_object(lua, sol::lua_nil);

            auto result = lua.create_table();
            for (auto const& files : *unchecked)
                result.add(pathTable(lua, files));

            return result;
        },
        kRememberCleanKey,
        [](LuaProject const& self, sol::table const& checks, sol::this_state state) {
            return expectedToLuaResult(
                sol::state_view(state), analysis::rememberClean(*self.project, checkedFilesOf(checks))
            );
        },
        kFileOfKey,
        [](LuaProject const& self, LuaNode const& node) { return fileFor(self, node).path.string(); },
        kTypeOfKey,
        [](LuaProject const& self, LuaNode const& node, sol::optional<sol::table> options, sol::this_state state) {
            auto& file = fileFor(self, node);
            auto const lock = lockFile(file);
            auto const byName = options && options->get_or(kByNameKey, false);

            return typeObject(state, self.project->resolver(file).typeOf(node.node, byName));
        },
        kDeclarationOfKey,
        [](LuaProject const& self, LuaNode const& node, sol::this_state state) -> sol::object {
            auto& file = fileFor(self, node);
            auto const lock = lockFile(file);
            auto const declaration = self.project->resolver(file).declarationOf(node.node);
            if (not declaration.has_value())
                return sol::make_object(state, sol::lua_nil);

            auto table = sol::state_view(state).create_table();
            table[kKindKey] = declarationKind(declaration->kind);
            table[kNameKey] = declaration->name;
            if (!declaration->identityKey.empty())
                table[kIdentityKey] = declaration->identityKey;

            if (!declaration->specializationOf.empty())
                table[kSpecializationOfKey] = declaration->specializationOf;

            if (!declaration->record.empty())
                table[kRecordKey] = declaration->record;

            if (declaration->node.has_value())
                table[kNodeKey] = LuaNode{.node = *declaration->node, .tree = node.tree};

            if (declaration->initializer.has_value())
                table[kInitializerKey] = LuaNode{.node = *declaration->initializer, .tree = node.tree};

            if (declaration->type.has_value())
                table[kTypeKey] = *declaration->type;

            return table;
        },
        kCallTargetsKey,
        [](LuaProject const& self, LuaNode const& call, sol::optional<sol::table> options, sol::this_state state) {
            auto& file = fileFor(self, call);
            auto const lock = lockFile(file);
            auto const byName = options && options->get_or(kByNameKey, false);
            auto const targets = self.project->resolver(file).callTargets(call.node, byName);
            auto lua = sol::state_view(state);
            auto table = lua.create_table();
            auto candidates = lua.create_table();
            for (auto const* candidate : targets.candidates)
                candidates.add(callableTable(lua, *candidate));

            table[kCandidatesKey] = candidates;
            table[kAmbiguousKey] = targets.ambiguous;
            table[kMemberKey] = targets.member;
            table[kConstructsKey] = targets.constructs;

            return table;
        },
        kMutatesThisKey,
        [](LuaProject const& self, LuaNode const& statement) {
            auto& file = fileFor(self, statement);
            auto const lock = lockFile(file);
            auto& resolver = self.project->resolver(file);
            auto const visit = [&](auto&& recurse, ts::Node const& node) -> bool {
                if (node.type() == kCallExpressionNodeType) {
                    auto const function = analysis::syntax::field(node, kFunctionKey);
                    if (function.has_value()) {
                        auto const receiver = analysis::syntax::field(*function, kArgumentKey);
                        bool const viaThis = function->type() == kIdentifierNodeType
                            || (function->type() == kFieldExpressionNodeType
                                && receiver
                                && analysis::syntax::unparen(*receiver).type() == kThisNodeType);
                        if (viaThis) {
                            auto const targets = resolver.callTargets(node);
                            auto const isMutating = [](analysis::Callable const* candidate) {
                                return !candidate->isConst && !candidate->isStatic;
                            };
                            if (targets.member && std::ranges::any_of(targets.candidates, isMutating))
                                return true;
                        }
                    }
                }

                return std::ranges::any_of(ts::views::namedChildren(node), [&](ts::Node const& child) {
                    return recurse(recurse, child);
                });
            };

            return visit(visit, statement.node);
        },
        kRecordKey,
        [](LuaProject const& self, std::string const& name, sol::this_state state) -> sol::object {
            auto const* record = self.project->index().record(name);
            if (record == nullptr)
                return sol::make_object(state, sol::lua_nil);

            auto lua = sol::state_view(state);
            auto table = lua.create_table();
            table[kNameKey] = record->name;
            auto bases = lua.create_table();
            for (auto const& base : record->bases)
                bases.add(base.qualified.empty() ? base.type : base.qualified);

            table[kBasesKey] = bases;
            auto params = lua.create_table();
            for (auto const& param : record->templateParams)
                params.add(param);

            table[kTemplateParamsKey] = params;
            auto fields = lua.create_table();
            for (auto const& [fieldName, variable] : record->fields)
                fields[fieldName] = variable->type;

            table[kFieldsKey] = fields;
            auto methods = lua.create_table();
            for (auto const& [methodName, overloads] : record->methods) {
                auto list = lua.create_table();
                for (auto const& overload : overloads)
                    list.add(callableTable(lua, overload));

                methods[methodName] = list;
            }

            table[kMethodsKey] = methods;

            return table;
        },
        kResolveTypeKey,
        [](LuaProject const& self, sol::object const& type, sol::optional<LuaNode> at, sol::this_state state) {
            std::optional<TypeRef> written;
            if (type.is<TypeRef>()) {
                written = type.as<TypeRef>();
            } else if (type.is<std::string>()) {
                written = analysis::parseType(type.as<std::string>());
            }

            if (not written.has_value())
                return sol::make_object(state, sol::lua_nil);

            if (at) {
                auto& file = fileFor(self, *at);
                auto const lock = lockFile(file);
                auto& resolver = self.project->resolver(file);
                return typeObject(state, resolver.resolve(*written, resolver.scopeAt(at->node)));
            }

            auto const& inputs = self.project->inputs();
            if (inputs.empty())
                return typeObject(state, written);

            auto& file = fileAt(self, inputs.front().string());
            auto const lock = lockFile(file);
            auto& resolver = self.project->resolver(file);

            return typeObject(state, resolver.resolve(*written, resolver.scopeOf(kEmptyString)));
        },
        kAddTypeRuleKey,
        [](LuaProject const& self, sol::table const& rule) { self.project->addTypeRule(ruleFromTable(rule)); },
        kSetExitCallsKey,
        [](LuaProject const& self, sol::table const& names) {
            self.project->setExitCalls(analysis::ExitCalls{stringsOf(names)});
        },
        kSetAssertCallsKey,
        [](LuaProject const& self, sol::table const& names) {
            self.project->setAssertCalls(analysis::AssertCalls{stringsOf(names)});
        },
        kReplaceFlowPolicyKey,
        [](LuaProject const& self, sol::table const& exits, sol::table const& assertions) {
            self.project->replaceFlowPolicy(
                analysis::ExitCalls{stringsOf(exits)}, analysis::AssertCalls{stringsOf(assertions)}
            );
        },
        kFlowOfKey,
        [](LuaProject const& self, LuaNode const& node, sol::this_state state) -> sol::object {
            auto& file = fileFor(self, node);
            auto const lock = lockFile(file);
            auto const function = analysis::syntax::enclosingFunction(node.node);
            if (not function.has_value())
                return sol::make_object(state, sol::lua_nil);

            return sol::make_object(
                state, LuaFlow{.project = self.project, .file = &file, .function = *function, .tree = node.tree}
            );
        },
        kFlowKey,
        [](LuaProject const& self, LuaNode const& function, sol::this_state state) -> sol::object {
            if (!analysis::syntax::isFunctionLike(function.node))
                throw sol::error(kFlowArgumentError);

            auto& file = fileFor(self, function);
            auto const lock = lockFile(file);

            return sol::make_object(
                state, LuaFlow{.project = self.project, .file = &file, .function = function.node, .tree = function.tree}
            );
        },
        kQueryKey,
        [](LuaProject const& self,
           std::string const& path,
           std::string const& pattern,
           sol::optional<sol::table> options,
           sol::this_state state) {
            auto& file = fileAt(self, path);
            auto const query = compiled(pattern);
            auto lua = sol::state_view(state);
            std::optional<std::string> capture;
            std::unordered_set<std::string> types;
            bool byName = false;
            std::optional<int> limit;
            if (options) {
                capture = options->get<sol::optional<std::string>>(kCaptureKey).value_or(kEmptyString);
                if (capture->empty())
                    capture.reset();

                if (auto const list = options->get<sol::optional<sol::table>>(kTypesKey))
                    types.insert_range(stringsOf(*list));

                byName = options->get_or(kByNameKey, false);
                if (auto requested = options->get<sol::optional<int>>(kLimitKey))
                    limit = *requested;
            }

            if (limit && *limit < 0)
                throw sol::error(kQueryLimitError);

            auto const lock = lockFile(file);
            std::shared_ptr<ts::Tree const> const tree = file.tree;
            auto matches = lua.create_table();
            if (limit == 0)
                return matches;

            for (auto const& match : file.tree->rootNode() | ts::views::matches(*query)) {
                std::optional<TypeRef> type;
                if (capture.has_value()) {
                    std::optional<ts::Node> target;
                    for (auto const& item : match.captures()) {
                        if (query->captureName(item.index) == *capture)
                            target = item.node;
                    }

                    if (not target.has_value())
                        continue;

                    type = self.project->resolver(file).typeOf(*target, byName);
                    if (!types.empty() && (!type || !matchesHead(type->decayed(), types)))
                        continue;
                }

                auto captures = lua.create_table();
                for (auto const& item : match.captures())
                    captures[query->captureName(item.index)] = LuaNode{.node = item.node, .tree = tree};

                captures[kPatternKey] = match.patternIndex() + 1;
                if (type.has_value())
                    captures[kTypeKey] = *type;

                matches.add(captures);
                if (limit && matches.size() >= static_cast<std::size_t>(*limit))
                    break;
            }

            return matches;
        },
        kParallelKey,
        [](LuaProject const& self, sol::table const& spec, sol::this_state state) {
            return runParallel(self.project, spec, sol::state_view(state));
        }
    );
}

LuaResult
openProject(sol::this_state state, sol::table const& files, sol::optional<sol::table> options)
{
    sol::state_view const lua(state);
    std::vector<SourceFile> paths;
    auto const targets = files.get<sol::optional<sol::table>>(kTargetsKey);
    auto const& input = targets ? *targets : files;
    for (auto const& [key, value] : input) {
        if (!value.is<std::string>())
            return LuaResult(lua, std::string(kProjectFilesTypeError));

        paths.emplace_back(value.as<std::string>());
    }

    if (targets) {
        auto const discover = files.get_or(kDiscoverKey, std::string{});
        if (discover == kIncludesDiscoveryMode) {
            paths = analysis::discoverIncludes(paths, std::filesystem::current_path());
        } else if (!discover.empty()) {
            return LuaResult(lua, std::string(kUnknownDiscoveryModeError) + discover);
        }
    }

    Project::Options settings;
    std::string projectRoot = relic::kDefaultProjectRoot;
    if (options) {
        sol::object const explicitRoot = (*options)[kRootKey];
        if (explicitRoot.get_type() != sol::type::nil) {
            if (!explicitRoot.is<std::string>())
                return LuaResult(lua, std::string(kProjectRootTypeError));

            projectRoot = explicitRoot.as<std::string>();
        }
    }

    if (!projectRoot.empty())
        settings.relics = relicsOf(projectRoot);

    if (options) {
        settings.resolveDocumentation = options->get_or(kDocumentationKey, true);
        settings.distributeGroupDocs = options->get_or(kDistributeGroupDocsKey, false);
        settings.markdownRoot = options->get_or(kMarkdownRootKey, std::string{});
        sol::object const trees = (*options)[kTreesKey];
        if (trees.is<bool>() && trees.as<bool>()) {
            settings.keepTree = [](std::filesystem::path const&) { return true; };
        } else if (trees.is<sol::table>()) {
            auto const keys = std::make_shared<std::unordered_set<std::string>>();
            keys->insert_range(stringsOf(trees.as<sol::table>()) | std::views::transform([](std::string const& path) {
                                   return analysis::fileKey(path);
                               }));

            settings.keepTree = [keys](std::filesystem::path const& path) {
                return keys->contains(analysis::fileKey(path));
            };
        }
    }

    auto project = [&] {
        core::profile::Timer const timer(kProjectWallProfileStage);
        return Project::load(paths, settings);
    }();
    core::profile::report(kProjectProfileTitle);
    if (not project.has_value())
        return LuaResult(lua, std::move(project).error());

    return LuaResult(lua, sol::make_object(lua, LuaProject{.project = std::move(*project)}));
}

LuaResult
processSourcesTable(sol::this_state state, sol::table const& files, sol::optional<bool> distributeGroupDocs)
{
    sol::state_view const lua(state);
    auto result = [&] -> LuaResult {
        core::profile::Timer const timer(kProcessSourcesWallProfileStage);
        std::vector<SourceFile> paths;
        for (auto const& [key, value] : files) {
            if (!value.is<std::string>())
                return LuaResult(lua, std::string(kFilesTableTypeError));

            paths.emplace_back(value.as<std::string>());
        }

        auto project = Project::load(
            paths,
            {
                .distributeGroupDocs = distributeGroupDocs.value_or(false),
                .relics = relicsOf(relic::kDefaultProjectRoot),
            }
        );
        if (not project.has_value())
            return LuaResult(lua, std::move(project).error());

        auto table = contextToLua(lua, (*project)->context());
        if (not table.has_value())
            return LuaResult(lua, std::move(table).error());

        return LuaResult(lua, sol::make_object(lua, *table));
    }();
    core::profile::report(kProcessSourcesProfileTitle);

    return result;
}

sol::object
parseTypeText(sol::this_state state, std::string const& text)
{
    return typeObject(state, analysis::parseType(text));
}

}  // namespace vibe::lua::detail
