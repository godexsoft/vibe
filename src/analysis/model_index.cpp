#include "analysis/model_index.hpp"

#include "context/callable_identity.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <limits>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::analysis {
namespace {

template <typename Map>
auto const*
find(Map const& map, std::string_view key)
{
    auto const found = map.find(key);
    return found == map.end() ? nullptr : &found->second;
}

bool
hasNoreturn(CallableQualifiers const& qualifiers)
{
    static constexpr auto kNoreturn = "noreturn";

    return std::ranges::any_of(qualifiers.attributes, [](std::string const& attribute) {
        return attribute.contains(kNoreturn);
    });
}

template <typename Function>
Callable
makeCallable(Function const& function, std::string name, std::string record, std::string scope)
{
    static constexpr auto kEllipsis = "...";

    Callable callable{
        .name = std::move(name),
        .record = std::move(record),
        .scope = std::move(scope),
        .returnType = function.returnType,
        .isTemplate = function.qualifiers.isTemplate || !function.templateParams.empty(),
        .isNoreturn = hasNoreturn(function.qualifiers),
        .locations = function.locations,
        .identityKey = callable_identity::identityKey(function),
        .specializationOf = function.specializationOf,
    };
    auto required = 0uz;
    auto variadic = function.qualifiers.isVariadic;
    for (auto const& parameter : function.parameters) {
        callable.parameterTypes.push_back(parameter.type);
        auto const pack = parameter.type.find(kEllipsis) != std::string::npos || parameter.name.find(kEllipsis) == 0;
        variadic = variadic || pack;
        if (parameter.defaultValue.empty() && !pack)
            ++required;
    }

    callable.minArgs = required;
    callable.maxArgs = variadic ? std::numeric_limits<std::size_t>::max() : function.parameters.size();
    callable.templateParams.append_range(function.templateParams | std::views::transform(&TemplateParameter::name));

    return callable;
}

template <typename Record, typename Index>
void
addRecords(std::vector<Record> const& records, Index& index)
{
    for (auto const& record : records) {
        auto& info = index[record.name];
        info.name = record.name;
        if (info.templateParams.empty())
            info.templateParams.append_range(record.templateParams | std::views::transform(&TemplateParameter::name));

        for (auto const& base : record.record.bases) {
            auto const same = [&](RecordInfo::Base const& known) { return known.type == base.type; };
            if (std::ranges::none_of(info.bases, same))
                info.bases.push_back({.type = base.type, .qualified = base.qualifiedName});
        }
    }
}

}  // namespace

std::string
parentScope(std::string_view name)
{
    int depth = 0;
    for (auto index = name.size(); index > 1; --index) {
        auto const ch = name[index - 1];
        if (ch == '>') {
            ++depth;
        } else if (ch == '<') {
            --depth;
        } else if (depth == 0 && ch == ':' && name[index - 2] == ':') {
            return std::string(name.substr(0, index - 2));
        }
    }

    return {};
}

std::string
lastComponent(std::string_view name)
{
    static constexpr auto kScopeSeparator = "::";

    if (auto const open = name.find('<'); open != std::string_view::npos)
        name = name.substr(0, open);

    if (auto const colon = name.rfind(kScopeSeparator); colon != std::string_view::npos)
        name = name.substr(colon + 2);

    name = name.substr(0, name.find_last_not_of(' ') + 1);

    return std::string(name);
}

ModelIndex::ModelIndex(Context const& context)
{
    addRecords(context.classes, records_);
    addRecords(context.structs, records_);
    addRecords(context.unions, records_);
    for (auto const& [name, record] : records_)
        recordsByName_[lastComponent(name)].push_back(name);

    for (auto const& space : context.namespaces) {
        auto name = space.name;
        while (!name.empty()) {
            namespaces_.insert(name);
            name = parentScope(name);
        }
    }

    enums_.insert_range(context.enums | std::views::transform(&Enum::name));

    for (auto const& alias : context.typeAliases) {
        aliases_.emplace(alias.name, &alias);
        aliasesByName_[lastComponent(alias.name)].push_back(alias.name);
    }

    for (auto const& variable : context.variables) {
        auto const name = lastComponent(variable.name);
        if (!variable.className.empty() && !variable.isStatic) {
            if (auto const record = records_.find(variable.className); record != records_.end())
                record->second.fields.emplace(name, &variable);

            fieldsByName_[name].push_back(&variable);
        } else {
            globals_.emplace(variable.name, &variable);
            globalsByName_[name].push_back(&variable);
            if (!variable.className.empty()) {
                if (auto const record = records_.find(variable.className); record != records_.end())
                    record->second.fields.emplace(name, &variable);
            }
        }
    }

    for (auto const& function : context.functions | std::views::filter(std::not_fn(callable_identity::isMacroCall))) {
        auto const name = lastComponent(function.name);
        auto callable = makeCallable(function, name, {}, parentScope(function.name));
        if (callable.isNoreturn)
            noreturn_.insert(name);

        auto& overloads = functions_[function.name];
        if (overloads.empty())
            functionsByName_[name].push_back(function.name);

        overloads.push_back(std::move(callable));
    }

    for (auto const& function : context.memberFunctions) {
        auto callable = makeCallable(function, function.name, function.className, function.className);
        callable.isConst = function.isConst;
        callable.isStatic = function.isStatic;
        callable.isConstructor = function.isConstructor;
        if (callable.isNoreturn)
            noreturn_.insert(function.name);

        auto& record = records_[function.className];
        if (record.name.empty())
            record.name = function.className;

        record.methods[function.name].push_back(std::move(callable));
    }

    for (auto const& [name, record] : records_) {
        for (auto const& [method, overloads] : record.methods) {
            methodsByName_[method]
                .append_range(overloads | std::views::transform([](Callable const& overload) { return &overload; }));
        }
    }
}

RecordInfo const*
ModelIndex::record(std::string_view name) const
{
    return find(records_, name);
}

TypeAlias const*
ModelIndex::alias(std::string_view name) const
{
    auto const* found = find(aliases_, name);
    return found != nullptr ? *found : nullptr;
}

Variable const*
ModelIndex::global(std::string_view name) const
{
    auto const* found = find(globals_, name);
    return found != nullptr ? *found : nullptr;
}

std::vector<Callable> const*
ModelIndex::functions(std::string_view name) const
{
    return find(functions_, name);
}

bool
ModelIndex::isNamespace(std::string_view name) const
{
    return namespaces_.contains(name);
}

bool
ModelIndex::isEnum(std::string_view name) const
{
    return enums_.contains(name);
}

bool
ModelIndex::isDeclared(std::string_view name) const
{
    return record(name) != nullptr
        || alias(name) != nullptr
        || isEnum(name)
        || isNamespace(name)
        || functions(name) != nullptr
        || global(name) != nullptr;
}

std::vector<std::string> const&
ModelIndex::recordsNamed(std::string_view name) const
{
    static std::vector<std::string> const kNone;
    auto const* found = find(recordsByName_, name);

    return found != nullptr ? *found : kNone;
}

std::vector<std::string> const&
ModelIndex::aliasesNamed(std::string_view name) const
{
    static std::vector<std::string> const kNone;
    auto const* found = find(aliasesByName_, name);

    return found != nullptr ? *found : kNone;
}

std::vector<std::string> const&
ModelIndex::functionsNamed(std::string_view name) const
{
    static std::vector<std::string> const kNone;
    auto const* found = find(functionsByName_, name);

    return found != nullptr ? *found : kNone;
}

std::vector<Variable const*> const&
ModelIndex::fieldsNamed(std::string_view name) const
{
    static std::vector<Variable const*> const kNone;
    auto const* found = find(fieldsByName_, name);

    return found != nullptr ? *found : kNone;
}

std::vector<Variable const*> const&
ModelIndex::globalsNamed(std::string_view name) const
{
    static std::vector<Variable const*> const kNone;
    auto const* found = find(globalsByName_, name);

    return found != nullptr ? *found : kNone;
}

std::vector<Callable const*> const&
ModelIndex::methodsNamed(std::string_view name) const
{
    static std::vector<Callable const*> const kNone;
    auto const* found = find(methodsByName_, name);

    return found != nullptr ? *found : kNone;
}

bool
ModelIndex::isNoreturn(std::string_view name) const
{
    return noreturn_.contains(name);
}

std::unordered_map<std::string, TypeRule>
defaultTypeRules()
{
    static constexpr auto kIteratorTypePattern = "vibe::iterator<$1>";
    static constexpr auto kMapIteratorTypePattern = "vibe::iterator<std::pair<$1 const, $2>>";
    static constexpr auto kStdOptional = "std::optional";
    static constexpr auto kFirstTypeReference = "$1&";
    static constexpr auto kFirstType = "$1";
    static constexpr auto kValue = "value";
    static constexpr auto kValueOr = "value_or";
    static constexpr auto kHasValue = "has_value";
    static constexpr auto kBool = "bool";
    static constexpr auto kEmplace = "emplace";
    static constexpr auto kValueType = "value_type";
    static constexpr auto kStdExpected = "std::expected";
    static constexpr auto kError = "error";
    static constexpr auto kSecondTypeReference = "$2&";
    static constexpr auto kErrorType = "error_type";
    static constexpr auto kSecondType = "$2";
    static constexpr auto kStdSharedPtr = "std::shared_ptr";
    static constexpr auto kStdUniquePtr = "std::unique_ptr";
    static constexpr auto kGet = "get";
    static constexpr auto kFirstTypePointer = "$1*";
    static constexpr auto kUseCount = "use_count";
    static constexpr auto kLong = "long";
    static constexpr auto kRelease = "release";
    static constexpr auto kElementType = "element_type";
    static constexpr auto kStdWeakPtr = "std::weak_ptr";
    static constexpr auto kLock = "lock";
    static constexpr auto kSharedPointerTypePattern = "std::shared_ptr<$1>";
    static constexpr auto kExpired = "expired";
    static constexpr auto kStdReferenceWrapper = "std::reference_wrapper";
    static constexpr auto kType = "type";
    static constexpr auto kStdAtomic = "std::atomic";
    static constexpr auto kLoad = "load";
    static constexpr auto kExchange = "exchange";
    static constexpr auto kVibeIterator = "vibe::iterator";
    static constexpr auto kStdVector = "std::vector";
    static constexpr auto kStdDeque = "std::deque";
    static constexpr auto kStdArray = "std::array";
    static constexpr auto kStdSpan = "std::span";
    static constexpr auto kStdBasicStringView = "std::basic_string_view";
    static constexpr auto kFront = "front";
    static constexpr auto kBack = "back";
    static constexpr auto kAt = "at";
    static constexpr auto kData = "data";
    static constexpr auto kBegin = "begin";
    static constexpr auto kEnd = "end";
    static constexpr auto kCbegin = "cbegin";
    static constexpr auto kCend = "cend";
    static constexpr auto kRbegin = "rbegin";
    static constexpr auto kRend = "rend";
    static constexpr auto kSize = "size";
    static constexpr auto kStdSizeT = "std::size_t";
    static constexpr auto kEmpty = "empty";
    static constexpr auto kIterator = "iterator";
    static constexpr auto kConstIterator = "const_iterator";
    static constexpr auto kReference = "reference";
    static constexpr auto kConstReference = "const_reference";
    static constexpr auto kValue1Const = "$1 const&";
    static constexpr auto kStdList = "std::list";
    static constexpr auto kStdForwardList = "std::forward_list";
    static constexpr auto kStdSet = "std::set";
    static constexpr auto kStdMultiset = "std::multiset";
    static constexpr auto kStdUnorderedSet = "std::unordered_set";
    static constexpr auto kStdUnorderedMultiset = "std::unordered_multiset";
    static constexpr auto kStdFlatSet = "std::flat_set";
    static constexpr auto kFind = "find";
    static constexpr auto kLowerBound = "lower_bound";
    static constexpr auto kUpperBound = "upper_bound";
    static constexpr auto kStdMap = "std::map";
    static constexpr auto kStdMultimap = "std::multimap";
    static constexpr auto kStdUnorderedMap = "std::unordered_map";
    static constexpr auto kStdUnorderedMultimap = "std::unordered_multimap";
    static constexpr auto kStdFlatMap = "std::flat_map";
    static constexpr auto kBoostContainerFlatMap = "boost::container::flat_map";
    static constexpr auto kMapEntryReferencePattern = "std::pair<$1 const, $2>&";
    static constexpr auto kTryEmplace = "try_emplace";
    static constexpr auto kInsert = "insert";
    static constexpr auto kMapEntryTypePattern = "std::pair<$1 const, $2>";
    static constexpr auto kMappedType = "mapped_type";
    static constexpr auto kKeyType = "key_type";
    static constexpr auto kStdPair = "std::pair";
    static constexpr auto kFirst = "first";
    static constexpr auto kSecond = "second";
    static constexpr auto kStdTuple = "std::tuple";

    std::unordered_map<std::string, TypeRule> rules;
    auto const add = [&](TypeRule rule) {
        auto name = rule.name;
        rules.emplace(std::move(name), std::move(rule));
    };
    auto const iterator = std::string(kIteratorTypePattern);
    auto const mapIterator = std::string(kMapIteratorTypePattern);
    auto const mapInsert = std::format("std::pair<{}, bool>", mapIterator);

    add({
        .name = kStdOptional,
        .deref = kFirstTypeReference,
        .arrow = kFirstType,
        .methods =
            {
                {kValue, kFirstTypeReference},
                {kValueOr, kFirstType},
                {kHasValue, kBool},
                {kEmplace, kFirstTypeReference},
            },
        .nested = {{kValueType, kFirstType}},
    });
    add({
        .name = kStdExpected,
        .deref = kFirstTypeReference,
        .arrow = kFirstType,
        .methods =
            {
                {kValue, kFirstTypeReference},
                {kValueOr, kFirstType},
                {kHasValue, kBool},
                {kError, kSecondTypeReference},
            },
        .nested = {{kValueType, kFirstType}, {kErrorType, kSecondType}},
    });
    for (auto const* name : {kStdSharedPtr, kStdUniquePtr}) {
        add({
            .name = name,
            .deref = kFirstTypeReference,
            .arrow = kFirstType,
            .subscript = kFirstTypeReference,
            .methods = {{kGet, kFirstTypePointer}, {kUseCount, kLong}, {kRelease, kFirstTypePointer}},
            .nested = {{kElementType, kFirstType}},
        });
    }

    add({.name = kStdWeakPtr, .methods = {{kLock, kSharedPointerTypePattern}, {kExpired, kBool}}});
    add({.name = kStdReferenceWrapper, .methods = {{kGet, kFirstTypeReference}}, .nested = {{kType, kFirstType}}});
    add({
        .name = kStdAtomic,
        .methods = {{kLoad, kFirstType}, {kExchange, kFirstType}},
        .nested = {{kValueType, kFirstType}},
    });
    add({.name = kVibeIterator, .deref = kFirstTypeReference, .arrow = kFirstType});
    for (auto const* name : {kStdVector, kStdDeque, kStdArray, kStdSpan, kStdBasicStringView}) {
        add({
            .name = name,
            .subscript = kFirstTypeReference,
            .element = kFirstTypeReference,
            .methods =
                {
                    {kFront, kFirstTypeReference},
                    {kBack, kFirstTypeReference},
                    {kAt, kFirstTypeReference},
                    {kData, kFirstTypePointer},
                    {kBegin, iterator},
                    {kEnd, iterator},
                    {kCbegin, iterator},
                    {kCend, iterator},
                    {kRbegin, iterator},
                    {kRend, iterator},
                    {kSize, kStdSizeT},
                    {kEmpty, kBool},
                },
            .nested = {
                {kValueType, kFirstType},
                {kIterator, iterator},
                {kConstIterator, iterator},
                {kReference, kFirstTypeReference},
                {kConstReference, kValue1Const},
            },
        });
    }

    for (auto const* name :
         {kStdList, kStdForwardList, kStdSet, kStdMultiset, kStdUnorderedSet, kStdUnorderedMultiset, kStdFlatSet}) {
        add({
            .name = name,
            .element = kFirstTypeReference,
            .methods =
                {
                    {kFront, kFirstTypeReference},
                    {kBack, kFirstTypeReference},
                    {kBegin, iterator},
                    {kEnd, iterator},
                    {kCbegin, iterator},
                    {kCend, iterator},
                    {kFind, iterator},
                    {kLowerBound, iterator},
                    {kUpperBound, iterator},
                    {kSize, kStdSizeT},
                    {kEmpty, kBool},
                },
            .nested = {{kValueType, kFirstType}, {kIterator, iterator}, {kConstIterator, iterator}},
        });
    }

    for (auto const* name :
         {kStdMap, kStdMultimap, kStdUnorderedMap, kStdUnorderedMultimap, kStdFlatMap, kBoostContainerFlatMap}) {
        add({
            .name = name,
            .subscript = kSecondTypeReference,
            .element = kMapEntryReferencePattern,
            .methods =
                {
                    {kAt, kSecondTypeReference},
                    {kFind, mapIterator},
                    {kBegin, mapIterator},
                    {kEnd, mapIterator},
                    {kCbegin, mapIterator},
                    {kCend, mapIterator},
                    {kLowerBound, mapIterator},
                    {kUpperBound, mapIterator},
                    {kSize, kStdSizeT},
                    {kEmpty, kBool},
                    {kEmplace, mapInsert},
                    {kTryEmplace, mapInsert},
                    {kInsert, mapInsert},
                },
            .nested = {
                {kValueType, kMapEntryTypePattern},
                {kMappedType, kSecondType},
                {kKeyType, kFirstType},
                {kIterator, mapIterator},
                {kConstIterator, mapIterator},
            },
        });
    }

    add({.name = kStdPair, .fields = {{kFirst, kFirstType}, {kSecond, kSecondType}}, .indexedGet = true});
    add({.name = kStdTuple, .indexedGet = true});

    return rules;
}

bool
hasTypeRule(std::unordered_map<std::string, TypeRule> const& rules, std::string_view name)
{
    static constexpr std::string_view kScopeSeparator = "::";

    if (name.starts_with(kScopeSeparator))
        name.remove_prefix(kScopeSeparator.size());

    return rules.contains(std::string(name));
}

}  // namespace vibe::analysis
