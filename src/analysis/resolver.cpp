#include "analysis/resolver.hpp"

#include "analysis/detail/resolver_types.hpp"
#include "analysis/model_index.hpp"
#include "analysis/node_key.hpp"
#include "analysis/syntax.hpp"
#include "analysis/type_ref.hpp"
#include "context/scope_lookup.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::analysis {

namespace ranges = vibe::util::ranges;

constexpr auto kLambdaExpression = "lambda_expression";
constexpr auto kClassSpecifier = "class_specifier";
constexpr auto kStructSpecifier = "struct_specifier";
constexpr auto kUnionSpecifier = "union_specifier";
constexpr auto kNamespaceDefinition = "namespace_definition";
constexpr auto kTemplateDeclaration = "template_declaration";
constexpr auto kArguments = "arguments";
constexpr auto kComment = "comment";
constexpr auto kScopeSeparator = "::";
constexpr auto kName = "name";
constexpr auto kIdentifier = "identifier";
constexpr auto kInitDeclarator = "init_declarator";
constexpr auto kPointerDeclarator = "pointer_declarator";
constexpr auto kReferenceDeclarator = "reference_declarator";
constexpr auto kArrayDeclarator = "array_declarator";
constexpr auto kStructuredBindingDeclarator = "structured_binding_declarator";
constexpr auto kFieldIdentifier = "field_identifier";
constexpr auto kStd = "std";
constexpr auto kParameters = "parameters";
constexpr auto kQualifiedIdentifier = "qualified_identifier";
constexpr auto kType = "type";
constexpr auto kTypeQualifier = "type_qualifier";
constexpr auto kConst = "const";
constexpr auto kFunctionDeclarator = "function_declarator";
constexpr auto kRight = "right";
constexpr auto kDeclaration = "declaration";
constexpr auto kForRangeLoop = "for_range_loop";
constexpr auto kLambdaCaptureInitializer = "lambda_capture_initializer";
constexpr auto kLeft = "left";
constexpr auto kBody = "body";
constexpr auto kCallExpression = "call_expression";
constexpr auto kFunction = "function";
constexpr auto kFieldExpression = "field_expression";
constexpr auto kArgument = "argument";
constexpr auto kField = "field";
constexpr auto kArrowOperator = "->";

namespace {

using Bindings = std::unordered_map<std::string, TypeRef>;

constexpr int kMaxDepth = 48;
constexpr int kMaxLookupDepth = 8;
constexpr auto kDeclaratorField = "declarator";
constexpr auto kFieldInitializerListType = "field_initializer_list";
constexpr auto kFunctionDefinitionType = "function_definition";

NodeKey
nodeId(ts::Node const& node)
{
    return NodeKey(node);
}

std::vector<ts::Node>
namedChildren(ts::Node const& node)
{
    // A cursor walks siblings in constant time; indexed child access is linear in the index.
    return ts::views::namedChildren(node) | std::ranges::to<std::vector>();
}

/**
 * @brief Whether a declarator or pointer declarator carries a `const` qualifier among its children.
 */
bool
hasConstQualifier(ts::Node const& node, std::string_view source)
{
    return std::ranges::any_of(ts::views::namedChildren(node), [&](ts::Node const& child) {
        return child.type() == kTypeQualifier && syntax::text(child, source) == kConst;
    });
}

/**
 * @brief Views the addresses of a set of overloads, as candidate lists hold them.
 */
auto
addressesOf(std::vector<Callable> const& overloads)
{
    return overloads | std::views::transform([](Callable const& overload) { return &overload; });
}

bool
isAnchor(std::string_view type)
{
    static constexpr auto kTranslationUnit = "translation_unit";

    return type == kFunctionDefinitionType
        || type == kLambdaExpression
        || type == kClassSpecifier
        || type == kStructSpecifier
        || type == kUnionSpecifier
        || type == kNamespaceDefinition
        || type == kTemplateDeclaration
        || type == kTranslationUnit;
}

std::vector<ts::Node>
arguments(ts::Node const& call)
{
    auto const list = syntax::field(call, kArguments);
    if (not list.has_value())
        return {};

    return ts::views::namedChildren(*list) | std::views::filter(ts::notType(kComment)) | std::ranges::to<std::vector>();
}

bool
isBuiltin(TypeRef const& type)
{
    static std::unordered_set<std::string_view> const kWords{
        "void",
        "bool",
        "char",
        "wchar_t",
        "char8_t",
        "char16_t",
        "char32_t",
        "short",
        "int",
        "long",
        "float",
        "double",
        "signed",
        "unsigned",
        "auto",
        "size_t",
    };
    if (type.components.size() != 1)
        return false;

    auto const& name = type.components.front().name;

    return name.contains(' ') || kWords.contains(name);
}

TypeRef
simpleType(std::string text)
{
    return parseType(text).value_or(TypeRef{});
}

TypeRef
withQualifiers(TypeRef result, TypeRef const& written)
{
    if (result.pointers.empty()) {
        result.baseConst = result.baseConst || written.baseConst;
    } else if (written.baseConst) {
        result.pointers.back() = true;
    }

    result.pointers.append_range(written.pointers);
    if (written.reference != TypeRef::Reference::None)
        result.reference = written.reference;

    return result;
}

TypeRef
qualified(TypeRef const& written, std::string const& name)
{
    TypeRef result = written;
    result.components.clear();
    std::string_view rest = name;
    if (rest.starts_with(kScopeSeparator))
        rest.remove_prefix(2);

    while (!rest.empty()) {
        auto const colon = rest.find(kScopeSeparator);
        result.components.push_back({.name = std::string(rest.substr(0, colon))});
        if (colon == std::string_view::npos)
            break;

        rest.remove_prefix(colon + 2);
    }

    if (!written.components.empty() && !result.components.empty()) {
        result.components.back().args = written.components.back().args;
        result.components.back().hasArgs = written.components.back().hasArgs;
    }

    result.global = true;

    return result;
}

std::string
qualifiedHead(TypeRef const& type)
{
    return type.global ? kScopeSeparator + type.head() : type.head();
}

std::string
join(std::string const& scope, std::string_view name)
{
    if (name.starts_with(kScopeSeparator))
        return std::string(name);

    return std::format("{}::{}", scope, name);
}

/**
 * @brief Template parameter names declared by a `template <...>` parameter list.
 */
void
collectTemplateParams(ts::Node const& list, std::string_view source, std::unordered_set<std::string>& names)
{
    static constexpr auto kTypeIdentifier = "type_identifier";

    for (auto const& parameter : namedChildren(list)) {
        std::optional<ts::Node> name = syntax::field(parameter, kName);
        if (not name.has_value()) {
            if (auto const declarator = syntax::field(parameter, kDeclaratorField))
                name = syntax::declaredIdentifier(*declarator);
        }

        if (not name.has_value()) {
            for (auto const& child : namedChildren(parameter)) {
                if (child.type() == kTypeIdentifier || child.type() == kIdentifier) {
                    name = child;
                    break;
                }
            }
        }

        if (name.has_value())
            names.insert(std::string(syntax::text(*name, source)));
    }
}

bool
isDeclaratorNode(std::string_view type)
{
    return type == kInitDeclarator
        || type == kIdentifier
        || type == kPointerDeclarator
        || type == kReferenceDeclarator
        || type == kArrayDeclarator
        || type == kStructuredBindingDeclarator
        || type == kFieldIdentifier;
}

std::optional<ts::Node>
structuredBinding(ts::Node declarator)
{
    for (int depth = 0; depth < 4; ++depth) {
        if (declarator.type() == kStructuredBindingDeclarator)
            return declarator;

        if (declarator.type() != kReferenceDeclarator && declarator.type() != kInitDeclarator)
            return std::nullopt;

        auto const inner = syntax::field(declarator, kDeclaratorField);
        auto const next = inner ? inner : declarator.namedChild(0);
        if (not next.has_value())
            return std::nullopt;

        declarator = *next;
    }

    return std::nullopt;
}

std::string
stripAttributes(std::string_view text)
{
    static constexpr auto kAttributeOpen = "[[";
    static constexpr auto kAttributeClose = "]]";

    std::string result;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text.substr(index, 2) == kAttributeOpen) {
            auto const end = text.find(kAttributeClose, index + 2);
            if (end == std::string_view::npos)
                break;

            index = end + 1;
            continue;
        }

        result += text[index];
    }

    return result;
}

bool
isNumber(std::string_view text)
{
    return !text.empty()
        && std::ranges::all_of(text, [](char ch) { return std::isdigit(static_cast<unsigned char>(ch)) != 0; });
}

}  // namespace

Resolver::Resolver(
    ModelIndex const& index,
    std::unordered_map<std::string, TypeRule> const& rules,
    std::string_view source,
    ts::Node root,
    NameLookup lookup
)
    : index_(index)
    , rules_(rules)
    , source_(source)
    , root_(root)
    , lookup_(std::move(lookup))
{
}

scope_lookup::Resolution
Resolver::throughBindings(
    std::string_view name,
    Scope const& scope,
    std::function<bool(std::string const&)> const& exists
) const
{
    if (lookup_.bindings == nullptr)
        return {};

    return lookup_.bindings->resolve(
        scope_lookup::WrittenName{name}, ScopeName{scope.name}, {.file = lookup_.file, .byte = scope.byte}, exists
    );
}

Scope const&
Resolver::scopeOf(std::string const& name)
{
    if (auto const found = namedScopes_.find(name); found != namedScopes_.end())
        return found->second;

    Scope scope;
    std::unordered_set<std::string> seen;
    auto const addRecord = [&](auto const& self, std::string const& record, int depth) -> void {
        if (depth > kMaxLookupDepth || !seen.insert(record).second)
            return;

        scope.lookup.push_back(record);
        auto const* info = index_.record(record);
        if (info == nullptr)
            return;

        for (auto const& base : info->bases) {
            if (!base.qualified.empty() && index_.record(base.qualified) != nullptr)
                self(self, base.qualified, depth + 1);
        }
    };
    if (auto const* record = index_.record(name)) {
        scope.record = name;
        scope.templateParams.insert(record->templateParams.begin(), record->templateParams.end());
    }

    for (auto current = name; !current.empty(); current = parentScope(current)) {
        if (index_.record(current) != nullptr) {
            addRecord(addRecord, current, 0);
        } else if (seen.insert(current).second) {
            scope.lookup.push_back(current);
        }
    }

    scope.lookup.emplace_back();
    scope.name = name;

    return namedScopes_.emplace(name, std::move(scope)).first->second;
}

int
Resolver::anchorOf(ts::Node const& node)
{
    if (anchors_.empty()) {
        // Scopes nest, so a preorder list with parent links finds the innermost one by binary search.
        std::vector<int> stack;
        auto const visit = [&](auto const& self, ts::Node const& current) -> void {
            auto const anchor = isAnchor(current.type());
            if (anchor) {
                anchors_.push_back({
                    .start = current.startByte(),
                    .end = current.endByte(),
                    .node = current,
                    .parent = stack.empty() ? -1 : stack.back(),
                });
                stack.push_back(static_cast<int>(anchors_.size() - 1));
            }

            for (auto const& child : ts::views::namedChildren(current))
                self(self, child);

            if (anchor)
                stack.pop_back();
        };
        visit(visit, root_);
    }

    auto const start = node.startByte();
    auto const end = node.endByte();
    auto const after = std::ranges::upper_bound(anchors_, start, {}, &Anchor::start);
    auto index = static_cast<int>(after - anchors_.begin()) - 1;
    while (index >= 0 && anchors_[static_cast<std::size_t>(index)].end < end)
        index = anchors_[static_cast<std::size_t>(index)].parent;

    return index;
}

Scope const&
Resolver::scopeAt(ts::Node node)
{
    static constexpr auto kTemplateParameters = "template_parameters";

    auto const anchorIndex = anchorOf(node);
    auto const anchor = anchorIndex >= 0 ? anchors_[static_cast<std::size_t>(anchorIndex)].node : root_;

    if (auto const found = scopes_.find(nodeId(anchor)); found != scopes_.end())
        return found->second;

    std::vector<std::string> namespaces;
    std::vector<std::string> classes;
    std::optional<ts::Node> function;
    std::unordered_set<std::string> templateParams;
    for (auto index = anchorIndex; index >= 0; index = anchors_[static_cast<std::size_t>(index)].parent) {
        auto const current = std::optional<ts::Node>(anchors_[static_cast<std::size_t>(index)].node);
        auto const type = current->type();
        if (type == kNamespaceDefinition) {
            if (auto const name = syntax::field(*current, kName))
                namespaces.insert(namespaces.begin(), std::string(syntax::text(*name, source_)));
        } else if (type == kClassSpecifier || type == kStructSpecifier || type == kUnionSpecifier) {
            if (auto const name = syntax::field(*current, kName))
                classes.insert(classes.begin(), std::string(syntax::text(*name, source_)));
        } else if (type == kFunctionDefinitionType && !function) {
            function = current;
        } else if (type == kTemplateDeclaration) {
            if (auto const parameters = syntax::field(*current, kParameters))
                collectTemplateParams(*parameters, source_, templateParams);
        } else if (type == kLambdaExpression) {
            if (auto const parameters = syntax::field(*current, kTemplateParameters))
                collectTemplateParams(*parameters, source_, templateParams);
        }
    }

    auto const qualify = [](std::vector<std::string> const& names) {
        return names
            | std::views::transform([](std::string const& name) { return kScopeSeparator + name; })
            | std::views::join
            | std::ranges::to<std::string>();
    };
    auto space = qualify(namespaces);
    auto record = classes.empty() ? std::string{} : space + qualify(classes);

    // An out-of-line member definition `void Foo::bar()` is in the scope of Foo.
    if (function && classes.empty()) {
        auto const declarator = syntax::functionDeclarator(*function);
        auto const name = declarator ? syntax::field(*declarator, kDeclaratorField) : std::nullopt;
        if (name && name->type() == kQualifiedIdentifier) {
            auto const text = std::string(syntax::text(*name, source_));
            auto const qualifier = parentScope(text);
            std::string stripped;
            int depth = 0;
            for (auto const ch : qualifier) {
                if (ch == '<') {
                    ++depth;
                } else if (ch == '>') {
                    --depth;
                } else if (depth == 0 && ch != ' ') {
                    stripped += ch;
                }
            }

            auto found = false;
            for (auto current = space;; current = parentScope(current)) {
                auto const candidate = join(current, stripped);
                if (index_.record(candidate) != nullptr) {
                    record = candidate;
                    found = true;
                    break;
                }

                if (index_.isNamespace(candidate)) {
                    space = candidate;
                    found = true;
                    break;
                }

                if (current.empty())
                    break;
            }

            // `void sa::Reader::read()` through `namespace sa = api;`.
            if (!found) {
                auto at = scopeOf(space);
                at.byte = function->startByte();
                auto const owner = throughBindings(stripped, at, [&](std::string const& candidate) {
                    return index_.record(candidate) != nullptr || index_.isNamespace(candidate);
                });
                if (owner.name.has_value()) {
                    if (index_.record(*owner.name) != nullptr) {
                        record = *owner.name;
                    } else {
                        space = *owner.name;
                    }
                }
            }
        }
    }

    Scope scope = scopeOf(record.empty() ? space : record);
    if (record.empty())
        scope.record.clear();

    scope.templateParams.insert(templateParams.begin(), templateParams.end());
    if (anchorIndex >= 0)
        scope.byte = anchor.startByte();

    return scopes_.emplace(nodeId(anchor), std::move(scope)).first->second;
}

TypeRef
Resolver::resolve(TypeRef const& written, Scope const& scope)
{
    auto resolved = resolveName(written, scope, 0).value_or(written);
    auto const hasTemplateOwner = [](TypeRef const& type) {
        return type.components.size() > 1
            && std::ranges::any_of(
                   type.components | std::views::take(type.components.size() - 1), &TypeRef::Component::hasArgs
            );
    };
    if (lookup_.normalizer != nullptr && scope.templateParams.empty() && hasTemplateOwner(written)) {
        // A type rule may resolve a member the normalizer cannot, as in std::vector<Point>::value_type.
        auto const prefersCanonical = [&](TypeRef const& canonical) {
            return canonical.text() != written.text() && (hasTemplateOwner(resolved) || !hasTemplateOwner(canonical));
        };
        auto const writtenText = written.text();
        auto canonical =
            lookup_.normalizer->typeRef(type_identity::TypeSpelling{writtenText}, ScopeName{scope.name}, {});
        if (canonical.has_value() && prefersCanonical(*canonical)) {
            if (resolved.alias && !canonical->alias)
                canonical->alias = resolved.alias;

            resolved = std::move(*canonical);
            if (!written.alias && !resolved.alias) {
                auto const name = written.global ? kScopeSeparator + written.head() : written.head();
                auto const bound = throughBindings(name, scope, [&](std::string const& candidate) {
                    return index_.alias(candidate) != nullptr;
                });
                if (bound.name.has_value() || index_.alias(name) != nullptr)
                    resolved.alias = std::make_shared<TypeRef const>(written);
            }
        }
    }

    return resolved;
}

std::optional<TypeRef>
Resolver::resolveName(TypeRef const& written, Scope const& scope, int depth)
{
    static constexpr auto kBoost = "boost";
    static constexpr auto kStdConditionalT = "std::conditional_t";

    if (depth > kMaxLookupDepth || written.isValue || !written.opaque.empty() || written.components.empty())
        return written;

    TypeRef result = written;
    for (auto& component : result.components) {
        for (auto& arg : component.args)
            arg = resolveName(arg, scope, depth + 1).value_or(arg);
    }

    if (isBuiltin(result))
        return result;

    auto const& first = result.components.front().name;
    if (!result.global && scope.templateParams.contains(first))
        return result;

    if (first == kStd || first == kBoost) {
        result.global = false;
        // std::conditional_t<C, A, B> is whatever A and B have in common.
        if (result.head() == kStdConditionalT && result.args().size() == 3) {
            if (auto common = agree({result.args()[1], result.args()[2]}))
                return withQualifiers(*common, written);

            return result;
        }

        if (result.components.size() > 2) {
            // std::vector<int>::iterator: a nested type of a template with a rule.
            for (auto split = result.components.size() - 1; split > 1; --split) {
                TypeRef container = result;
                container.components.resize(split);
                container.baseConst = false;
                container.pointers.clear();
                container.reference = TypeRef::Reference::None;
                if (auto const* rule = ruleFor(container)) {
                    auto const& nestedName = result.components[split].name;
                    if (auto const nested = rule->nested.find(nestedName); nested != rule->nested.end()) {
                        if (auto inner = fromRule(container, nested->second))
                            return withQualifiers(*inner, written);
                    }
                }
            }
        }

        return result;
    }

    auto const head = result.head();
    auto const tryName = [&](std::string const& name) -> std::optional<TypeRef> {
        if (auto const* alias = index_.alias(name)) {
            auto const target = parseType(alias->targetType);
            if (not target.has_value())
                return result;

            Bindings bindings;
            for (auto const& [parameter, arg] : std::views::zip(alias->templateParams, result.args()))
                bindings[parameter.name] = arg;

            auto const& aliasScope = scopeOf(parentScope(alias->name));
            auto expanded = resolveName(substitute(*target, bindings), aliasScope, depth + 1).value_or(*target);
            expanded = withQualifiers(std::move(expanded), written);
            auto original = written;
            original.alias.reset();
            expanded.alias = std::make_shared<TypeRef const>(std::move(original));
            return expanded;
        }

        if (index_.record(name) != nullptr || index_.isEnum(name))
            return qualified(result, name);

        return std::nullopt;
    };

    auto const inSpace = [&](std::string const& space) { return tryName(std::format("{}::{}", space, head)); };
    auto found =
        result.global ? tryName(kScopeSeparator + head) : scope.lookup | ranges::filterMap(inSpace) | ranges::first;
    if (found.has_value())
        return found;

    // Namespace aliases, using-declarations and -directives, and inline namespaces, including `vector` through
    // `using namespace std;` when a type rule describes `std::vector`.
    auto const isRuleName = [&](std::string_view name) {
        return rules_.contains(std::string(name.starts_with(kScopeSeparator) ? name.substr(2) : name));
    };
    auto const bound =
        throughBindings(result.global ? kScopeSeparator + head : head, scope, [&](std::string const& name) {
            return index_.alias(name) != nullptr
                || index_.record(name) != nullptr
                || index_.isEnum(name)
                || isRuleName(name);
        });
    if (bound.ambiguous)
        return result;

    if (bound.name.has_value()) {
        if (auto found = tryName(*bound.name))
            return found;

        auto standard = qualified(result, *bound.name);
        standard.global = false;
        return standard;
    }

    if (result.components.size() > 1) {
        TypeRef prefix = result;
        prefix.components.pop_back();
        prefix.baseConst = false;
        prefix.pointers.clear();
        prefix.reference = TypeRef::Reference::None;
        auto const outer = resolveName(prefix, scope, depth + 1);
        if (outer.has_value()) {
            auto const& last = result.components.back();
            if (auto const* rule = ruleFor(*outer)) {
                if (auto const nested = rule->nested.find(last.name); nested != rule->nested.end()) {
                    if (auto inner = fromRule(*outer, nested->second))
                        return withQualifiers(*inner, written);
                }
            }

            if (outer->global && index_.record(qualifiedHead(*outer)) != nullptr) {
                TypeRef nested = result;
                nested.components = outer->components;
                nested.components.push_back(last);
                if (auto found = tryName(std::format("{}::{}", qualifiedHead(*outer), last.name))) {
                    auto const bindings = bindingsFor(*outer);
                    return substitute(*found, bindings);
                }
            }
        }
    }

    // A guess, made only when a spell asks for it: the only record or alias with this short name in the project.
    if (lookup_.nameFallback && result.components.size() == 1 && !result.global) {
        if (auto const& records = index_.recordsNamed(first); records.size() == 1) {
            auto guessed = qualified(result, records.front());
            guessed.byName = true;
            return guessed;
        }

        if (auto const& aliases = index_.aliasesNamed(first); aliases.size() == 1) {
            if (auto found = tryName(aliases.front())) {
                found->byName = true;
                return found;
            }
        }
    }

    return result;
}

TypeRule const*
Resolver::ruleFor(TypeRef const& type) const
{
    if (type.components.empty())
        return nullptr;

    auto const head = type.head();
    if (auto const found = rules_.find(head); found != rules_.end())
        return &found->second;

    if (type.global) {
        if (auto const found = rules_.find(kScopeSeparator + head); found != rules_.end())
            return &found->second;
    }

    return nullptr;
}

Bindings
Resolver::bindingsFor(TypeRef const& type) const
{
    static constexpr auto kTemplateParameterMarker = "$";

    Bindings bindings;
    auto const& args = type.args();
    for (auto const& [index, arg] : std::views::enumerate(args))
        bindings[kTemplateParameterMarker + std::to_string(index + 1)] = arg;

    if (type.global) {
        if (auto const* record = index_.record(qualifiedHead(type))) {
            for (auto const& [parameter, arg] : std::views::zip(record->templateParams, args))
                bindings[parameter] = arg;
        }
    }

    return bindings;
}

std::optional<TypeRef>
Resolver::fromRule(TypeRef const& type, std::string const& result)
{
    auto const parsed = parseType(result);
    if (not parsed.has_value())
        return std::nullopt;

    auto out = substitute(*parsed, bindingsFor(type));
    if (type.isConst() && out.reference == TypeRef::Reference::LValue && out.pointers.empty())
        out.baseConst = true;

    return out;
}

std::optional<TypeRef>
Resolver::agree(std::vector<std::optional<TypeRef>> const& types)
{
    static constexpr auto kQuestionMark = "?";

    if (types.empty() || not types.front().has_value())
        return std::nullopt;

    auto const& front = *types.front();
    auto const first = front.decayed().text();
    if (not std::ranges::all_of(types, [](std::optional<TypeRef> const& type) { return type.has_value(); }))
        return std::nullopt;

    auto const isSameAsFirst = [&](std::optional<TypeRef> const& type) {
        return type.has_value() && type->decayed().text() == first;
    };
    if (std::ranges::all_of(types, isSameAsFirst))
        return types.front();

    // Different types with one template head, such as std::optional<A> and std::optional<B>, still tell
    // what the head is; arguments that differ become unknown.
    if (front.components.empty() || !front.opaque.empty())
        return std::nullopt;

    TypeRef common = front.decayed();
    common.alias.reset();
    for (auto const& entry : types) {
        if (!entry.has_value())
            return std::nullopt;

        auto const& type = *entry;
        if (type.head() != front.head()
            || type.global != front.global
            || type.pointers.size() != front.pointers.size()
            || type.args().size() != front.args().size())
            return std::nullopt;

        for (auto&& [arg, other] : std::views::zip(common.components.back().args, type.args())) {
            if (arg.text() != other.text())
                arg = TypeRef{.opaque = kQuestionMark};
        }
    }

    return common;
}

std::optional<TypeRef>
Resolver::parseResolved(std::string const& text, Scope const& scope)
{
    auto const parsed = parseType(text);
    if (!parsed || parsed->isAuto())
        return std::nullopt;

    return resolve(*parsed, scope);
}

std::optional<Resolver::FieldMatch>
Resolver::findField(std::string const& record, std::string const& name, Bindings bindings, int depth)
{
    if (depth > kMaxLookupDepth)
        return std::nullopt;

    auto const* info = index_.record(record);
    if (info == nullptr)
        return std::nullopt;

    if (auto const found = info->fields.find(name); found != info->fields.end())
        return FieldMatch{.variable = found->second, .record = info, .bindings = std::move(bindings)};

    for (auto const& base : info->bases) {
        auto baseType = parseType(base.type);
        if (not baseType.has_value())
            continue;

        auto const resolved = substitute(resolve(substitute(*baseType, bindings), scopeOf(record)), bindings);
        auto target = resolved.global ? qualifiedHead(resolved) : base.qualified;
        if (target.empty() || index_.record(target) == nullptr)
            target = base.qualified;

        if (target.empty())
            continue;

        if (auto match = findField(target, name, bindingsFor(resolved), depth + 1))
            return match;
    }

    return std::nullopt;
}

std::vector<Callable const*>
Resolver::findMethods(std::string const& record, std::string const& name, Bindings bindings, Bindings& found, int depth)
{
    if (depth > kMaxLookupDepth)
        return {};

    auto const* info = index_.record(record);
    if (info == nullptr)
        return {};

    if (auto const methods = info->methods.find(name); methods != info->methods.end()) {
        found = std::move(bindings);
        return addressesOf(methods->second) | std::ranges::to<std::vector>();
    }

    for (auto const& base : info->bases) {
        auto baseType = parseType(base.type);
        if (not baseType.has_value())
            continue;

        auto const resolved = substitute(resolve(substitute(*baseType, bindings), scopeOf(record)), bindings);
        auto target = resolved.global ? qualifiedHead(resolved) : base.qualified;
        if (target.empty() || index_.record(target) == nullptr)
            target = base.qualified;

        if (target.empty())
            continue;

        auto result = findMethods(target, name, bindingsFor(resolved), found, depth + 1);
        if (!result.empty())
            return result;
    }

    return {};
}

std::optional<TypeRef>
Resolver::memberType(TypeRef const& base, std::string const& name)
{
    if (auto const* rule = ruleFor(base)) {
        if (auto const field = rule->fields.find(name); field != rule->fields.end())
            return fromRule(base, field->second);

        return std::nullopt;
    }

    if (!base.global || !base.pointers.empty())
        return std::nullopt;

    auto const match = findField(qualifiedHead(base), name, bindingsFor(base), 0);
    if (not match.has_value())
        return std::nullopt;

    auto const parsed = parseType(match->variable->type);
    if (!parsed || parsed->isAuto())
        return std::nullopt;

    auto type =
        substitute(resolve(substitute(*parsed, match->bindings), scopeOf(match->record->name)), match->bindings);
    if (base.isConst() && type.pointers.empty())
        type.baseConst = true;

    if (type.reference == TypeRef::Reference::None)
        type.reference = TypeRef::Reference::LValue;

    return type;
}

std::optional<TypeRef>
Resolver::returnTypeOf(Callable const& callable, Bindings bindings)
{
    static constexpr auto kAuto = "auto";
    static constexpr auto kDecltypeAuto = "decltype(auto)";

    auto const& text = callable.returnType;
    if (text.empty() || text == kAuto || text == kDecltypeAuto)
        return std::nullopt;

    auto const parsed = parseType(text);
    if (!parsed || parsed->isAuto())
        return std::nullopt;

    Scope scope = scopeOf(callable.scope);
    scope.templateParams.insert(callable.templateParams.begin(), callable.templateParams.end());

    return substitute(resolve(substitute(*parsed, bindings), scope), bindings);
}

std::optional<TypeRef>
Resolver::derefType(TypeRef const& type)
{
    static constexpr auto kOperator = "operator*";

    if (!type.pointers.empty())
        return removePointer(type);

    if (auto const* rule = ruleFor(type); rule != nullptr && !rule->deref.empty())
        return fromRule(type, rule->deref);

    if (type.global) {
        Bindings found;
        auto const methods = findMethods(qualifiedHead(type), kOperator, bindingsFor(type), found, 0);
        return agree(
            methods
            | std::views::filter([](Callable const* method) { return method->minArgs == 0; })
            | std::views::transform([&](Callable const* method) { return returnTypeOf(*method, found); })
            | std::ranges::to<std::vector>()
        );
    }

    return std::nullopt;
}

std::optional<TypeRef>
Resolver::arrowTarget(TypeRef const& type)
{
    static constexpr auto kArrowOperatorName = "operator->";

    if (!type.pointers.empty())
        return removePointer(type);

    if (auto const* rule = ruleFor(type); rule != nullptr && !rule->arrow.empty())
        return fromRule(type, rule->arrow);

    if (type.global) {
        Bindings found;
        auto const methods = findMethods(qualifiedHead(type), kArrowOperatorName, bindingsFor(type), found, 0);
        auto const results = methods
            | std::views::transform([&](Callable const* method) { return returnTypeOf(*method, found); })
            | std::ranges::to<std::vector>();

        if (auto const result = agree(results)) {
            if (!result->pointers.empty())
                return removePointer(*result);

            auto const* rule = ruleFor(*result);
            if (rule != nullptr && !rule->arrow.empty())
                return fromRule(*result, rule->arrow);
        }
    }

    return std::nullopt;
}

std::optional<TypeRef>
Resolver::subscriptType(TypeRef const& type)
{
    static constexpr auto kSubscriptOperatorName = "operator[]";

    if (!type.pointers.empty())
        return removePointer(type);

    if (auto const* rule = ruleFor(type); rule != nullptr && !rule->subscript.empty())
        return fromRule(type, rule->subscript);

    if (type.global) {
        Bindings found;
        auto const methods = findMethods(qualifiedHead(type), kSubscriptOperatorName, bindingsFor(type), found, 0);
        auto const results = methods
            | std::views::transform([&](Callable const* method) { return returnTypeOf(*method, found); })
            | std::ranges::to<std::vector>();

        return agree(results);
    }

    return std::nullopt;
}

std::optional<TypeRef>
Resolver::elementType(TypeRef const& type)
{
    static constexpr auto kBegin = "begin";

    if (auto const* rule = ruleFor(type); rule != nullptr && !rule->element.empty())
        return fromRule(type, rule->element);

    if (type.global) {
        Bindings found;
        auto const methods = findMethods(qualifiedHead(type), kBegin, bindingsFor(type), found, 0);
        auto const results = methods
            | std::views::transform([&](Callable const* method) { return returnTypeOf(*method, found); })
            | std::ranges::to<std::vector>();

        if (auto const iterator = agree(results))
            return derefType(*iterator);
    }

    return std::nullopt;
}

std::optional<TypeRef>
Resolver::declaredType(
    ts::Node declaration,
    ts::Node declarator,
    std::optional<ts::Node> initializer,
    bool rangeFor,
    bool byName
)
{
    static constexpr auto kRvalueReference = "&&";
    static constexpr auto kInitializerList = "initializer_list";
    static constexpr auto kArgumentList = "argument_list";

    auto start = declaration.endByte();
    if (auto const type = syntax::field(declaration, kType))
        start = type->startByte();

    for (auto const& child : namedChildren(declaration)) {
        if (child.type() == kTypeQualifier && child.startByte() < start)
            start = child.startByte();
    }

    auto const end = declarator.startByte();
    if (end <= start || end > source_.size())
        return std::nullopt;

    auto base = parseType(stripAttributes(source_.substr(start, end - start)));
    if (not base.has_value())
        return std::nullopt;

    // Pointer, reference, and array declarators wrap the name.
    bool binding = false;
    for (auto current = std::optional<ts::Node>(declarator); current;) {
        auto const type = current->type();
        if (type == kPointerDeclarator) {
            base->pointers.push_back(hasConstQualifier(*current, source_));
            current = syntax::field(*current, kDeclaratorField);
        } else if (type == kReferenceDeclarator) {
            base->reference = syntax::text(*current, source_).starts_with(kRvalueReference)
                ? TypeRef::Reference::RValue
                : TypeRef::Reference::LValue;
            current = current->namedChild(0);
        } else if (type == kArrayDeclarator) {
            base->pointers.push_back(false);
            current = syntax::field(*current, kDeclaratorField);
        } else if (type == kInitDeclarator) {
            current = syntax::field(*current, kDeclaratorField);
        } else if (type == kFunctionDeclarator) {
            return std::nullopt;
        } else {
            binding = type == kStructuredBindingDeclarator;
            break;
        }
    }

    if (!base->isAuto() || binding)
        return resolve(*base, scopeAt(declaration));

    std::optional<TypeRef> deduced;
    if (rangeFor) {
        if (auto const range = syntax::field(declaration, kRight)) {
            if (auto const container = typeOf(*range, byName))
                deduced = elementType(container->decayed());
        }
    } else if (initializer.has_value()) {
        auto init = syntax::unparen(*initializer);
        if (init.type() == kInitializerList || init.type() == kArgumentList) {
            auto const values = namedChildren(init);
            if (values.size() != 1)
                return std::nullopt;

            init = values.front();
        }

        deduced = typeOf(init, byName);
    }

    if (not deduced.has_value())
        return std::nullopt;

    TypeRef result = *deduced;
    if (base->reference != TypeRef::Reference::None) {
        result.reference = TypeRef::Reference::LValue;
    } else if (base->pointers.empty()) {
        result = result.decayed();
    }

    if (base->baseConst) {
        if (result.pointers.empty()) {
            result.baseConst = true;
        } else {
            result.pointers.back() = true;
        }
    }

    return result;
}

std::optional<Declaration>
Resolver::declarationIn(ts::Node const& node, std::string_view name, bool byName)
{
    static constexpr auto kValue = "value";
    static constexpr auto kParameterDeclaration = "parameter_declaration";
    static constexpr auto kOptionalParameterDeclaration = "optional_parameter_declaration";
    static constexpr auto kVariadicParameterDeclaration = "variadic_parameter_declaration";
    static constexpr auto kDefaultValue = "default_value";

    auto const type = node.type();
    if (type == kDeclaration || type == kForRangeLoop) {
        auto const rangeFor = type == "for_range_loop";
        auto const typeNode = syntax::field(node, kType);
        for (auto const& child : namedChildren(node)) {
            if (typeNode && child == *typeNode)
                continue;

            if (!isDeclaratorNode(child.type()))
                continue;

            if (rangeFor) {
                auto const declarator = syntax::field(node, kDeclaratorField);
                if (!declarator || child != *declarator)
                    continue;
            }

            std::optional<ts::Node> initializer;
            ts::Node declarator = child;
            if (child.type() == kInitDeclarator) {
                initializer = syntax::field(child, kValue);
                if (auto const inner = syntax::field(child, kDeclaratorField))
                    declarator = *inner;
            } else if (!rangeFor) {
                initializer = syntax::field(node, kValue);
            }

            if (auto const binding = structuredBinding(declarator)) {
                auto const names = namedChildren(*binding);
                for (auto const [index, boundName] : std::views::enumerate(names)) {
                    if (syntax::text(boundName, source_) != name)
                        continue;

                    Declaration result{.kind = Declaration::Kind::Local, .node = node, .initializer = initializer};
                    result.name = std::string(name);
                    std::optional<TypeRef> whole;
                    if (rangeFor) {
                        if (auto const range = syntax::field(node, kRight)) {
                            if (auto const container = typeOf(*range, byName))
                                whole = elementType(container->decayed());
                        }
                    } else if (initializer.has_value()) {
                        whole = typeOf(*initializer, byName);
                    }

                    if (whole.has_value()) {
                        auto const decayed = whole->decayed();
                        auto const* rule = ruleFor(decayed);
                        if (rule != nullptr && rule->indexedGet && index < decayed.args().size()) {
                            result.type = decayed.args()[index];
                            result.type->reference = TypeRef::Reference::LValue;
                            // `auto const& [a, b]` makes every binding const.
                            for (auto const& qualifier : namedChildren(node)) {
                                if (qualifier.type() == kTypeQualifier
                                    && syntax::text(qualifier, source_) == kConst
                                    && result.type->pointers.empty())
                                    result.type->baseConst = true;
                            }
                        }
                    }

                    return result;
                }

                continue;
            }

            auto const id = syntax::declaredIdentifier(declarator);
            if (!id || syntax::text(*id, source_) != name)
                continue;

            Declaration result{.kind = Declaration::Kind::Local, .node = node, .initializer = initializer};
            result.name = std::string(name);
            result.type =
                declaredType(node, child.type() == kInitDeclarator ? declarator : child, initializer, rangeFor, byName);
            return result;
        }

        return std::nullopt;
    }

    if (type == kParameterDeclaration
        || type == kOptionalParameterDeclaration
        || type == kVariadicParameterDeclaration) {
        auto const declarator = syntax::field(node, kDeclaratorField);
        if (not declarator.has_value())
            return std::nullopt;

        auto const id = syntax::declaredIdentifier(*declarator);
        if (!id || syntax::text(*id, source_) != name)
            return std::nullopt;

        Declaration result{.kind = Declaration::Kind::Parameter, .node = node};
        result.initializer = syntax::field(node, kDefaultValue);
        result.name = std::string(name);
        result.type = declaredType(node, *declarator, std::nullopt, false, byName);
        return result;
    }

    return std::nullopt;
    if (type == kLambdaCaptureInitializer) {
        auto const left = syntax::field(node, kLeft);
        if (!left || syntax::text(*left, source_) != name)
            return std::nullopt;

        Declaration result{.kind = Declaration::Kind::Capture, .node = node};
        result.initializer = syntax::field(node, kRight);
        result.name = std::string(name);
        if (result.initializer.has_value()) {
            if (auto const init = typeOf(*result.initializer, byName))
                result.type = init->decayed();
        }

        return result;
    }

    return std::nullopt;
}

Resolver::LocalIndex const&
Resolver::localIndex(ts::Node const& function)
{
    static constexpr auto kAbstractFunctionDeclarator = "abstract_function_declarator";
    static constexpr auto kLambdaDeclarator = "lambda_declarator";
    static constexpr auto kCaptures = "captures";
    static constexpr auto kInitStatement = "init_statement";
    static constexpr auto kConditionClause = "condition_clause";
    static constexpr auto kCatchClause = "catch_clause";
    static constexpr auto kFieldDeclarationList = "field_declaration_list";

    if (auto const found = locals_.find(nodeId(function)); found != locals_.end())
        return found->second;

    LocalIndex index;
    auto add = [&](ts::Node const& owner, ts::Node const& nameNode, std::uint32_t from, std::uint32_t to) {
        index.byName[syntax::text(nameNode, source_)].push_back({.owner = owner, .from = from, .to = to});
    };
    auto addDeclarators = [&](ts::Node const& owner, std::uint32_t from, std::uint32_t to) {
        auto const typeNode = syntax::field(owner, kType);
        for (auto const& child : namedChildren(owner)) {
            if ((typeNode && child == *typeNode) || !isDeclaratorNode(child.type()))
                continue;

            auto declarator = child;
            if (child.type() == kInitDeclarator) {
                if (auto const inner = syntax::field(child, kDeclaratorField))
                    declarator = *inner;
            }

            if (auto const binding = structuredBinding(declarator)) {
                for (auto const& id : namedChildren(*binding))
                    add(owner, id, from, to);
            } else if (auto const id = syntax::declaredIdentifier(declarator)) {
                add(owner, *id, from, to);
            }
        }
    };
    auto addParameters = [&](ts::Node const& owner, std::uint32_t from, std::uint32_t to) {
        auto declarator = owner.type() == kFunctionDefinitionType
            ? syntax::functionDeclarator(owner)
            : syntax::field(owner, kDeclaratorField);
        while (declarator
               && declarator->type() != kFunctionDeclarator
               && declarator->type() != kAbstractFunctionDeclarator
               && declarator->type() != kLambdaDeclarator)
            declarator = syntax::field(*declarator, kDeclaratorField);

        auto const parameters = declarator ? syntax::field(*declarator, kParameters) : std::nullopt;
        if (not parameters.has_value())
            return;

        for (auto const& parameter : namedChildren(*parameters)) {
            if (auto const inner = syntax::field(parameter, kDeclaratorField)) {
                if (auto const id = syntax::declaredIdentifier(*inner))
                    add(parameter, *id, from, to);
            }
        }
    };
    auto const visit = [&](auto const& self, ts::Node const& node) -> void {
        auto const type = node.type();
        if (type == kFunctionDefinitionType || type == kLambdaExpression) {
            if (auto const body = syntax::field(node, kBody)) {
                // A constructor's member initializers see its parameters too.
                auto from = body->startByte();
                for (auto const& child : namedChildren(node)) {
                    if (child.type() == kFieldInitializerListType)
                        from = child.startByte();
                }

                addParameters(node, from, body->endByte());
                if (auto const captures = syntax::field(node, kCaptures)) {
                    for (auto const& capture : namedChildren(*captures)) {
                        if (capture.type() != kLambdaCaptureInitializer)
                            continue;

                        if (auto const left = syntax::field(capture, kLeft))
                            add(capture, *left, body->startByte(), body->endByte());
                    }
                }
            }
        } else if (type == kDeclaration) {
            // A declaration is visible after itself, up to the end of the block or statement that holds it.
            auto holder = node.parent();
            while (holder && (holder->type() == kInitStatement || holder->type() == kConditionClause))
                holder = holder->parent();

            if (holder.has_value())
                addDeclarators(node, node.endByte(), holder->endByte());
        } else if (type == kForRangeLoop) {
            if (auto const body = syntax::field(node, kBody))
                addDeclarators(node, body->startByte(), body->endByte());
        } else if (type == kCatchClause) {
            auto const body = syntax::field(node, kBody);
            auto const parameters = syntax::field(node, kParameters);
            if (body && parameters) {
                for (auto const& parameter : namedChildren(*parameters)) {
                    if (auto const inner = syntax::field(parameter, kDeclaratorField)) {
                        if (auto const id = syntax::declaredIdentifier(*inner))
                            add(parameter, *id, body->startByte(), body->endByte());
                    }
                }
            }
        } else if (type == kFieldDeclarationList) {
            return;
        }

        for (auto const& child : namedChildren(node))
            self(self, child);
    };
    visit(visit, function);

    return locals_.emplace(nodeId(function), std::move(index)).first->second;
}

std::optional<Declaration>
Resolver::localDeclaration(ts::Node identifier, std::string_view name, bool byName)
{
    // Locals are indexed once per outermost function; lambdas inside it see its names.
    std::optional<ts::Node> outer;
    for (auto index = anchorOf(identifier); index >= 0; index = anchors_[static_cast<std::size_t>(index)].parent) {
        auto const& anchor = anchors_[static_cast<std::size_t>(index)];
        auto const type = anchor.node.type();
        if (type == kFunctionDefinitionType || type == kLambdaExpression) {
            outer = anchor.node;
        } else if (outer && (type == kClassSpecifier || type == kStructSpecifier || type == kUnionSpecifier)) {
            break;
        }
    }

    if (not outer.has_value())
        return std::nullopt;

    auto const& index = localIndex(*outer);
    auto const found = index.byName.find(name);
    if (found == index.byName.end())
        return std::nullopt;

    LocalEntry const* best = nullptr;
    auto const start = identifier.startByte();
    auto const end = identifier.endByte();
    for (auto const& entry : found->second) {
        if (entry.from <= start && end <= entry.to && (best == nullptr || entry.from >= best->from))
            best = &entry;
    }

    if (best == nullptr)
        return std::nullopt;

    auto& cache = byName ? localDeclarationsByName_ : localDeclarations_;
    if (auto const found = cache.find(best); found != cache.end())
        return found->second;

    auto declaration = declarationIn(best->owner, name, byName);
    cache.emplace(best, declaration);

    return declaration;
}

std::optional<Declaration>
Resolver::declarationOf(ts::Node identifier, bool byName)
{
    auto const name = syntax::text(identifier, source_);
    if (name.empty())
        return std::nullopt;

    // The last component of a qualified name such as `ns::value` names a namespace or class member, never a
    // local, however the scopes around it spell their variables.
    auto const parent = identifier.parent();
    auto const qualified = parent.has_value()
        && parent->type() == kQualifiedIdentifier
        && syntax::field(*parent, kName) == std::optional{identifier};
    if (identifier.type() == kIdentifier && !qualified) {
        if (auto local = localDeclaration(identifier, name, byName)) {
            // A shadowing declarator's own name lies in the outer variable's scope, but it declares rather
            // than refers, just like a declarator that shadows nothing.
            if (syntax::isDeclaredName(identifier))
                return std::nullopt;

            return local;
        }
    }

    bool callee = false;
    std::optional<ts::Node> call;
    auto callParent = identifier.parent();
    if (callParent && (callParent->type() == kQualifiedIdentifier || callParent->type() == kFieldExpression)) {
        auto const leaf = callParent->namedChild(callParent->namedChildCount() - 1);
        callParent = leaf == std::optional{identifier} ? callParent->parent() : std::nullopt;
    }

    if (callParent && callParent->type() == kCallExpression) {
        auto const function = syntax::field(*callParent, kFunction);
        callee = function
            && (function->startByte() <= identifier.startByte())
            && (identifier.endByte() <= function->endByte());
        if (callee)
            call = *callParent;
    }

    // A callable identity depends on the arguments of this call. The non-local cache below is keyed only by
    // scope and name, so answer direct callees before consulting it.
    if (call.has_value() && depth_ == 0) {
        auto const targets = callTargets(*call, byName);
        Declaration declaration{.kind = Declaration::Kind::Function, .name = std::string(name)};
        if (targets.candidates.size() == 1) {
            auto const& target = *targets.candidates.front();
            declaration.identityKey = target.identityKey;
            declaration.specializationOf = target.specializationOf;
            declaration.record = target.record;
        }

        return declaration;
    }

    // Fields and globals depend only on the scope and the name, so remember them per scope.
    auto const& scope = scopeAt(identifier);
    auto key = std::to_string(reinterpret_cast<std::uintptr_t>(&scope));
    key += callee ? '+' : '-';
    key += name;
    if (auto const found = nonLocals_.find(key); found != nonLocals_.end())
        return found->second;

    auto result = [&] -> std::optional<Declaration> {
        if (!scope.record.empty()) {
            if (auto const match = findField(scope.record, std::string(name), {}, 0)) {
                Declaration field{
                    .kind = Declaration::Kind::Field,
                    .name = match->variable->name,
                    .record = match->record->name,
                };
                field.type = parseResolved(match->variable->type, scopeOf(match->record->name));
                return field;
            }
        }

        auto const asGlobal = [&](Variable const& variable) {
            Declaration global{
                .kind = Declaration::Kind::Global,
                .name = variable.name,
                .record = variable.className,
            };
            global.type = parseResolved(variable.type, scopeOf(parentScope(variable.name)));
            return global;
        };
        for (auto const& space : scope.lookup) {
            if (auto const* variable = index_.global(join(space, name)))
                return asGlobal(*variable);
        }

        auto const bound = throughBindings(name, scope, [&](std::string const& candidate) {
            return index_.global(candidate) != nullptr;
        });
        if (bound.name.has_value())
            return asGlobal(*index_.global(*bound.name));

        if (callee)
            return Declaration{.kind = Declaration::Kind::Function, .name = std::string(name)};

        return std::nullopt;
    }();
    nonLocals_.emplace(std::move(key), result);

    return result;
}

std::optional<TypeRef>
Resolver::typeOf(ts::Node node, bool byName)
{
    auto& cache = byName ? typesByName_ : types_;
    auto const id = nodeId(node);
    if (auto const found = cache.find(id); found != cache.end())
        return found->second;

    if (depth_ > kMaxDepth)
        return std::nullopt;

    ++depth_;
    cache[id] = std::nullopt;  // breaks cycles such as `auto x = x;`
    auto result = computeType(node, byName);
    --depth_;
    cache[id] = result;

    return result;
}

std::optional<TypeRef>
Resolver::computeType(ts::Node node, bool byName)
{
    static constexpr auto kThis = "this";
    static constexpr auto kPointerExpression = "pointer_expression";
    static constexpr auto kReferenceMarker = "&";
    static constexpr auto kSubscriptExpression = "subscript_expression";
    static constexpr auto kConditionalExpression = "conditional_expression";
    static constexpr auto kConsequence = "consequence";
    static constexpr auto kAlternative = "alternative";
    static constexpr auto kCastExpression = "cast_expression";
    static constexpr auto kCompoundLiteralExpression = "compound_literal_expression";
    static constexpr auto kNewExpression = "new_expression";
    static constexpr auto kAssignmentExpression = "assignment_expression";
    static constexpr auto kCommaExpression = "comma_expression";
    static constexpr auto kUpdateExpression = "update_expression";
    static constexpr auto kStringLiteral = "string_literal";
    static constexpr auto kConcatenatedString = "concatenated_string";
    static constexpr auto kRawStringLiteral = "raw_string_literal";
    static constexpr auto kCharConst = "char const*";
    static constexpr auto kCharLiteral = "char_literal";
    static constexpr auto kChar = "char";
    static constexpr auto kTrue = "true";
    static constexpr auto kFalse = "false";
    static constexpr auto kBool = "bool";
    // The grammar's `null` node also covers C's `NULL`, which is not a std::nullptr_t.
    static constexpr auto kNull = "null";
    static constexpr auto kNullptr = "nullptr";
    static constexpr auto kStdNullptrT = "std::nullptr_t";
    static constexpr auto kNumberLiteral = "number_literal";
    static constexpr auto kValue0X = "0x";
    static constexpr auto kUppercaseHexPrefix = "0X";
    static constexpr auto kFloatingPointMarkers = ".eE";
    static constexpr auto kDouble = "double";
    static constexpr auto kInt = "int";
    static constexpr auto kBinaryExpression = "binary_expression";
    static constexpr auto kUnaryExpression = "unary_expression";
    static constexpr auto kLogicalNotOperator = "!";
    static constexpr auto kNot = "not";
    static constexpr auto kMinusOperator = "-";
    static constexpr auto kPlusOperator = "+";
    static constexpr auto kDestructorMarker = "~";

    node = syntax::unparen(node);
    auto const type = node.type();
    auto const text = syntax::text(node, source_);

    if (type == kIdentifier) {
        auto const declaration = declarationOf(node, byName);
        if (declaration && declaration->type)
            return declaration->type;

        if (declaration && declaration->kind != Declaration::Kind::Function)
            return std::nullopt;

        if (!byName)
            return std::nullopt;

        auto types = index_.fieldsNamed(text)
            | std::views::transform([&](auto const* field) {
                         return parseResolved(field->type, scopeOf(field->className));
                     })
            | std::ranges::to<std::vector>();
        types.append_range(index_.globalsNamed(text) | std::views::transform([&](auto const* global) {
                               return parseResolved(global->type, scopeOf(parentScope(global->name)));
                           }));

        auto result = agree(types);
        if (result.has_value())
            result->byName = true;

        return result;
    }

    if (type == kThis) {
        auto const& scope = scopeAt(node);
        if (scope.record.empty())
            return std::nullopt;

        auto result = qualified(TypeRef{}, scope.record);
        result.pointers.push_back(false);
        auto const function = syntax::enclosingFunction(node);
        if (function && function->type() == kFunctionDefinitionType) {
            if (auto const declarator = syntax::functionDeclarator(*function); declarator.has_value())
                result.baseConst = hasConstQualifier(*declarator, source_);
        }

        return result;
    }

    if (type == kFieldExpression) {
        auto const argument = syntax::field(node, kArgument);
        auto const member = syntax::field(node, kField);
        if (!argument || !member || member->type() != kFieldIdentifier)
            return std::nullopt;

        auto const name = std::string(syntax::text(*member, source_));
        std::optional<TypeRef> base;
        bool receiverByName = false;
        if (auto const receiver = typeOf(*argument, byName); receiver.has_value()) {
            base = syntax::operatorOf(node, source_) == kArrowOperator ? arrowTarget(*receiver) : receiver;
            receiverByName = receiver->byName;
        }

        if (base.has_value()) {
            if (auto result = memberType(*base, name)) {
                result->byName = result->byName || receiverByName;
                return result;
            }
            // A known record that lacks the field, with every base known too, does not have it.

            if (ruleFor(*base) != nullptr || (base->global && index_.record(qualifiedHead(*base)) != nullptr))
                return std::nullopt;
        }

        if (!byName)
            return std::nullopt;

        auto const types = index_.fieldsNamed(name)
            | std::views::transform([&](auto const* field) {
                               return parseResolved(field->type, scopeOf(field->className));
                           })
            | std::ranges::to<std::vector>();

        auto result = agree(types);
        if (result.has_value())
            result->byName = true;

        return result;
    }

    if (type == kCallExpression)
        return callResult(node, byName);

    if (type == kPointerExpression) {
        auto const argument = syntax::field(node, kArgument);
        if (not argument.has_value())
            return std::nullopt;

        auto const operand = typeOf(*argument, byName);
        if (not operand.has_value())
            return std::nullopt;

        if (syntax::operatorOf(node, source_) == kReferenceMarker) {
            auto result = operand->decayed();
            result.baseConst = operand->isConst();
            result.pointers.push_back(false);
            return result;
        }

        auto result = derefType(*operand);
        if (result.has_value())
            result->byName = operand->byName;

        return result;
    }

    if (type == kSubscriptExpression) {
        auto const argument = syntax::field(node, kArgument);
        if (not argument.has_value())
            return std::nullopt;

        auto const container = typeOf(*argument, byName);
        return container ? subscriptType(*container) : std::nullopt;
    }

    if (type == kConditionalExpression) {
        auto const consequence = syntax::field(node, kConsequence);
        auto const alternative = syntax::field(node, kAlternative);
        auto const first = consequence ? typeOf(*consequence, byName) : std::nullopt;
        auto const second = alternative ? typeOf(*alternative, byName) : std::nullopt;
        if (first && second)
            return first->decayed().isSameAs(second->decayed()) ? first : std::nullopt;

        return first ? first : second;
    }

    if (type == kCastExpression || type == kCompoundLiteralExpression) {
        auto const target = syntax::field(node, kType);
        return target ? parseResolved(std::string(syntax::text(*target, source_)), scopeAt(node)) : std::nullopt;
    }

    if (type == kNewExpression) {
        auto const target = syntax::field(node, kType);
        auto result = target ? parseResolved(std::string(syntax::text(*target, source_)), scopeAt(node)) : std::nullopt;
        if (result.has_value())
            result->pointers.push_back(false);

        return result;
    }

    if (type == kAssignmentExpression) {
        auto const left = syntax::field(node, kLeft);
        return left ? typeOf(*left, byName) : std::nullopt;
    }

    if (type == kCommaExpression) {
        auto const right = syntax::field(node, kRight);
        return right ? typeOf(*right, byName) : std::nullopt;
    }

    if (type == kUpdateExpression) {
        auto const argument = syntax::field(node, kArgument);
        return argument ? typeOf(*argument, byName) : std::nullopt;
    }

    if (type == kStringLiteral || type == kConcatenatedString || type == kRawStringLiteral)
        return simpleType(kCharConst);

    if (type == kCharLiteral)
        return simpleType(kChar);

    if (type == kTrue || type == kFalse)
        return simpleType(kBool);

    if (type == kNull && text == kNullptr)
        return simpleType(kStdNullptrT);

    if (type == kNumberLiteral) {
        auto const isFloat = !text.starts_with(kValue0X)
            && !text.starts_with(kUppercaseHexPrefix)
            && text.find_first_of(kFloatingPointMarkers) != std::string_view::npos;
        return simpleType(isFloat ? kDouble : kInt);
    }

    if (type == kBinaryExpression) {
        static std::unordered_set<std::string> const kBoolean{
            "==",
            "!=",
            "<",
            ">",
            "<=",
            ">=",
            "&&",
            "||",
            "and",
            "or",
            "not_eq",
        };
        if (kBoolean.contains(syntax::operatorOf(node, source_)))
            return simpleType(kBool);

        return std::nullopt;
    }

    if (type == kUnaryExpression) {
        auto const op = syntax::operatorOf(node, source_);
        if (op == kLogicalNotOperator || op == kNot)
            return simpleType(kBool);

        auto const argument = syntax::field(node, kArgument);
        if (argument && (op == kMinusOperator || op == kPlusOperator || op == kDestructorMarker)) {
            auto const operand = typeOf(*argument, byName);
            return operand ? std::optional(operand->decayed()) : std::nullopt;
        }

        return std::nullopt;
    }

    if (type == kQualifiedIdentifier) {
        auto const& scope = scopeAt(node);
        auto const name = std::string(text);
        for (auto const& space : scope.lookup) {
            if (auto const* variable = index_.global(join(space, name)))
                return parseResolved(variable->type, scopeOf(parentScope(variable->name)));
        }

        auto const bound = throughBindings(name, scope, [&](std::string const& candidate) {
            return index_.global(candidate) != nullptr;
        });
        if (bound.name.has_value()) {
            auto const* variable = index_.global(*bound.name);
            return parseResolved(variable->type, scopeOf(parentScope(variable->name)));
        }
        // `Enum::value` has the enumeration's type.

        auto const owner = parentScope(name);
        if (!owner.empty()) {
            for (auto const& space : scope.lookup) {
                if (index_.isEnum(join(space, owner)))
                    return qualified(TypeRef{}, join(space, owner));
            }
        }

        return std::nullopt;
    }

    return std::nullopt;
}

std::optional<TypeRef>
Resolver::lambdaReturn(ts::Node lambda)
{
    static constexpr auto kTrailingReturnType = "trailing_return_type";
    static constexpr auto kReturnStatement = "return_statement";

    auto const id = nodeId(lambda);
    if (auto const found = lambdaReturns_.find(id); found != lambdaReturns_.end())
        return found->second;

    lambdaReturns_[id] = std::nullopt;

    std::optional<TypeRef> result;
    if (auto const declarator = syntax::field(lambda, kDeclaratorField)) {
        for (auto const& child : namedChildren(*declarator)) {
            if (child.type() == kTrailingReturnType) {
                auto text = std::string(syntax::text(child, source_));
                if (text.starts_with(kArrowOperator))
                    text.erase(0, 2);

                result = parseResolved(text, scopeAt(lambda));
                lambdaReturns_[id] = result;
                return result;
            }
        }
    }

    std::vector<std::optional<TypeRef>> returns;
    if (auto const body = syntax::field(lambda, kBody)) {
        auto const visit = [&](auto const& self, ts::Node const& node) -> void {
            for (auto const& child : namedChildren(node)) {
                if (syntax::isFunctionLike(child)
                    || child.type() == kClassSpecifier
                    || child.type() == kStructSpecifier)
                    continue;

                if (child.type() == kReturnStatement) {
                    if (auto const value = child.namedChild(0); value && value->type() != kComment) {
                        if (auto const type = typeOf(*value))
                            returns.emplace_back(type->decayed());
                    }

                    continue;
                }

                self(self, child);
            }
        };
        visit(visit, *body);
    }

    result = agree(returns);
    lambdaReturns_[id] = result;

    return result;
}

namespace {

using detail::Callee;

Callee
parseCallee(ts::Node function, std::string_view source)
{
    static constexpr auto kDependentName = "dependent_name";
    static constexpr auto kTemplateFunction = "template_function";
    static constexpr auto kTemplateMethod = "template_method";
    static constexpr auto kScope = "scope";

    Callee callee;
    function = syntax::unparen(function);
    auto const type = function.type();
    auto const nameOf = [&](ts::Node name) {
        if (auto const child = name.namedChild(0); name.type() == kDependentName && child.has_value())
            name = *child;

        if (name.type() == kTemplateFunction || name.type() == kTemplateMethod) {
            callee.templateArgs = syntax::field(name, kArguments);
            if (auto const inner = syntax::field(name, kName))
                name = *inner;
        }

        callee.name = std::string(syntax::text(name, source));
    };

    if (type == kIdentifier || type == kTemplateFunction) {
        callee.form = Callee::Form::Plain;
        nameOf(function);
    } else if (type == kQualifiedIdentifier) {
        callee.form = Callee::Form::Qualified;
        std::string qualifier;
        auto current = function;
        while (current.type() == kQualifiedIdentifier) {
            if (auto const scope = syntax::field(current, kScope)) {
                if (!qualifier.empty())
                    qualifier += kScopeSeparator;

                qualifier += syntax::text(*scope, source);
            } else {
                qualifier = qualifier.empty() ? "" : qualifier;
            }

            auto const name = syntax::field(current, kName);
            if (not name.has_value())
                break;

            current = *name;
        }

        if (syntax::text(function, source).starts_with(kScopeSeparator))
            qualifier = kScopeSeparator + qualifier;

        callee.qualifier = qualifier;
        nameOf(current);
    } else if (type == kFieldExpression) {
        callee.form = Callee::Form::Member;
        callee.receiver = syntax::field(function, kArgument);
        callee.op = syntax::operatorOf(function, source);
        if (auto const field = syntax::field(function, kField))
            nameOf(*field);
    }

    return callee;
}

}  // namespace

void
Resolver::addAssociatedNamespaces(TypeRef const& type, std::vector<std::string>& namespaces, int depth) const
{
    if (depth > 4)
        return;

    if (type.global) {
        auto const head = qualifiedHead(type);
        if (index_.record(head) != nullptr) {
            for (auto space = parentScope(head); !space.empty(); space = parentScope(space)) {
                if (index_.isNamespace(space) && !std::ranges::contains(namespaces, space))
                    namespaces.push_back(space);
            }
        }
    }

    for (auto const& component : type.components) {
        for (auto const& arg : component.args)
            addAssociatedNamespaces(arg, namespaces, depth + 1);
    }
}

CallTargets
Resolver::callTargets(ts::Node call, bool byName)
{
    CallTargets targets;
    auto const function = syntax::field(call, kFunction);
    if (not function.has_value())
        return targets;

    auto const callee = parseCallee(*function, source_);
    if (callee.name.empty())
        return targets;

    auto const argc = arguments(call).size();
    auto const explicitTemplate = callee.templateArgs.has_value();
    std::vector<Callable const*> candidates;
    bool receiverConst = false;
    bool knowConst = false;

    if (callee.form == Callee::Form::Member) {
        targets.member = true;
        auto const receiver = callee.receiver ? typeOf(*callee.receiver, byName) : std::nullopt;
        std::optional<TypeRef> base;
        if (receiver.has_value())
            base = callee.op == kArrowOperator ? arrowTarget(*receiver) : receiver;

        if (base && base->global && index_.record(qualifiedHead(*base)) != nullptr) {
            Bindings found;
            candidates = findMethods(qualifiedHead(*base), callee.name, bindingsFor(*base), found, 0);
            receiverConst = base->isConst();
            knowConst = true;
        } else if (byName && (!base.has_value() || (!base->global && ruleFor(*base) == nullptr))) {
            // Without a usable receiver type, any method of that name may be the one called.
            candidates = index_.methodsNamed(callee.name);
        }
    } else if (callee.form == Callee::Form::Plain) {
        auto const& scope = scopeAt(call);
        if (!scope.record.empty()) {
            Bindings found;
            candidates = findMethods(scope.record, callee.name, {}, found, 0);
            if (!candidates.empty()) {
                targets.member = true;
                if (auto const self = [&] -> std::optional<ts::Node> {
                        auto const enclosing = syntax::enclosingFunction(call);
                        return enclosing;
                    }()) {
                    if (auto const declarator = syntax::functionDeclarator(*self); declarator.has_value()) {
                        knowConst = true;
                        receiverConst = hasConstQualifier(*declarator, source_);
                    }
                }
            }
        }

        if (candidates.empty()) {
            for (auto const& space : scope.lookup) {
                if (auto const* overloads = index_.functions(join(space, callee.name))) {
                    candidates.append_range(addressesOf(*overloads));
                    break;
                }
            }
        }

        if (candidates.empty()) {
            auto const bound = throughBindings(callee.name, scope, [&](std::string const& name) {
                return index_.functions(name) != nullptr;
            });
            if (bound.name.has_value())
                candidates.append_range(addressesOf(*index_.functions(*bound.name)));
        }

        // ADL adds functions from the namespaces of argument types.
        std::vector<std::string> associated;
        for (auto const& argument : arguments(call)) {
            if (auto const type = typeOf(argument, byName))
                addAssociatedNamespaces(*type, associated, 0);
        }

        for (auto const& space : associated) {
            if (auto const* overloads = index_.functions(join(space, callee.name))) {
                for (auto const& overload : *overloads) {
                    if (!std::ranges::contains(candidates, &overload))
                        candidates.push_back(&overload);
                }
            }
        }

        if (candidates.empty() && byName) {
            for (auto const& name : index_.functionsNamed(callee.name))
                candidates.append_range(addressesOf(*index_.functions(name)));
        }
    } else if (callee.form == Callee::Form::Qualified) {
        auto const& scope = scopeAt(call);
        if (auto const qualifierType = parseType(callee.qualifier)) {
            auto const owner = resolve(*qualifierType, scope);
            if (owner.global && index_.record(qualifiedHead(owner)) != nullptr) {
                Bindings found;
                candidates = findMethods(qualifiedHead(owner), callee.name, bindingsFor(owner), found, 0);
                targets.member = true;
            }
        }

        if (candidates.empty()) {
            auto const lookup =
                callee.qualifier.starts_with(kScopeSeparator) ? std::vector<std::string>{""} : scope.lookup;
            for (auto const& space : lookup) {
                if (auto const* overloads =
                        index_.functions(join(space, std::format("{}::{}", callee.qualifier, callee.name)))) {
                    candidates.append_range(addressesOf(*overloads));
                    break;
                }
            }
        }

        if (candidates.empty()) {
            auto const bound = throughBindings(
                std::format("{}::{}", callee.qualifier, callee.name), scope, [&](std::string const& name) {
                    return index_.functions(name) != nullptr;
                }
            );
            if (bound.name.has_value())
                candidates.append_range(addressesOf(*index_.functions(*bound.name)));
        }
    }

    std::erase_if(candidates, [&](Callable const* candidate) {
        return argc < candidate->minArgs || argc > candidate->maxArgs || (explicitTemplate && !candidate->isTemplate);
    });
    // With explicit template arguments, a primary template stands for its explicit specializations.
    if (explicitTemplate
        && std::ranges::any_of(candidates, [](Callable const* c) { return !c->templateParams.empty(); }))
        std::erase_if(candidates, [](Callable const* c) { return c->templateParams.empty(); });

    if (targets.member && knowConst) {
        auto const hasConst = std::ranges::any_of(candidates, [](Callable const* c) { return c->isConst; });
        auto const hasMutable = std::ranges::any_of(candidates, [](Callable const* c) { return !c->isConst; });
        if (hasConst && hasMutable)
            std::erase_if(candidates, [&](Callable const* c) { return c->isConst != receiverConst; });
    }

    targets.candidates = std::move(candidates);
    if (targets.candidates.size() > 1) {
        auto const types = targets.candidates
            | std::views::transform([&](Callable const* candidate) { return returnTypeOf(*candidate, {}); })
            | std::ranges::to<std::vector>();

        targets.ambiguous = !agree(types).has_value();
    }

    return targets;
}

std::optional<TypeRef>
Resolver::callResult(ts::Node call, bool byName)
{
    static constexpr auto kTypeDescriptor = "type_descriptor";
    static constexpr auto kStaticCast = "static_cast";
    static constexpr auto kConstCast = "const_cast";
    static constexpr auto kReinterpretCast = "reinterpret_cast";
    static constexpr auto kDynamicCast = "dynamic_cast";
    static constexpr auto kMove = "move";
    static constexpr auto kForward = "forward";
    static constexpr auto kAsConst = "as_const";
    static constexpr auto kMakeOptional = "make_optional";
    static constexpr auto kStdOptional = "std::optional";
    static constexpr auto kMakeShared = "make_shared";
    static constexpr auto kAllocateShared = "allocate_shared";
    static constexpr auto kStdSharedPtr = "std::shared_ptr";
    static constexpr auto kMakeUnique = "make_unique";
    static constexpr auto kStdUniquePtr = "std::unique_ptr";
    static constexpr auto kRef = "ref";
    static constexpr auto kCref = "cref";
    static constexpr auto kStdReferenceWrapper = "std::reference_wrapper";
    static constexpr auto kMakePair = "make_pair";
    static constexpr auto kStdPair = "std::pair";
    static constexpr auto kGet = "get";
    static constexpr auto kAddressof = "addressof";

    auto const function = syntax::field(call, kFunction);
    if (not function.has_value())
        return std::nullopt;

    auto const inner = syntax::unparen(*function);
    if (inner.type() == kLambdaExpression)
        return lambdaReturn(inner);

    auto const callee = parseCallee(inner, source_);
    auto const args = arguments(call);
    auto const& scope = scopeAt(call);
    std::vector<TypeRef> templateArgs;
    if (callee.templateArgs.has_value()) {
        for (auto const& arg : namedChildren(*callee.templateArgs)) {
            if (arg.type() == kTypeDescriptor) {
                if (auto const parsed = parseType(syntax::text(arg, source_))) {
                    templateArgs.push_back(resolve(*parsed, scope));
                } else {
                    templateArgs.push_back(TypeRef{.isValue = true, .opaque = std::string(syntax::text(arg, source_))});
                }
            } else {
                templateArgs.push_back(TypeRef{.isValue = true, .opaque = std::string(syntax::text(arg, source_))});
            }
        }
    }

    auto const isStd =
        callee.form == Callee::Form::Qualified && (callee.qualifier == "std" || callee.qualifier == "::std");
    auto const& name = callee.name;
    auto const argType = [&](std::size_t index) -> std::optional<TypeRef> {
        return index < args.size() ? typeOf(args[index], byName) : std::nullopt;
    };

    if (callee.form == Callee::Form::Plain
        && callee.templateArgs
        && !templateArgs.empty()
        && (name == kStaticCast || name == kConstCast || name == kReinterpretCast || name == kDynamicCast))
        return templateArgs.front();

    if ((isStd || callee.form == Callee::Form::Plain)
        && (name == kMove || name == kForward || name == kAsConst)
        && args.size() == 1)
        return argType(0);

    if (isStd) {
        auto const wrap = [&](std::string const& templateName, TypeRef const& arg) {
            auto result = simpleType(templateName);
            result.components.back().hasArgs = true;
            result.components.back().args.push_back(arg);
            return result;
        };
        if (name == kMakeOptional) {
            if (!templateArgs.empty())
                return wrap(kStdOptional, templateArgs.front());

            if (auto const arg = argType(0))
                return wrap(kStdOptional, arg->decayed());

            return std::nullopt;
        }

        if ((name == kMakeShared || name == kAllocateShared) && !templateArgs.empty())
            return wrap(kStdSharedPtr, templateArgs.front());

        if (name == kMakeUnique && !templateArgs.empty())
            return wrap(kStdUniquePtr, templateArgs.front());

        if ((name == kRef || name == kCref) && args.size() == 1) {
            if (auto const arg = argType(0)) {
                auto target = arg->decayed();
                target.baseConst = name == kCref || arg->isConst();
                return wrap(kStdReferenceWrapper, target);
            }

            return std::nullopt;
        }

        if (name == kMakePair && args.size() == 2) {
            auto const first = argType(0);
            auto const second = argType(1);
            if (!first || !second)
                return std::nullopt;

            auto result = wrap(kStdPair, first->decayed());
            result.components.back().args.push_back(second->decayed());
            return result;
        }

        if (name == kGet && args.size() == 1 && templateArgs.size() == 1) {
            auto const tuple = argType(0);
            if (not tuple.has_value())
                return std::nullopt;

            auto const decayed = tuple->decayed();
            auto const* rule = ruleFor(decayed);
            if (rule == nullptr || !rule->indexedGet)
                return std::nullopt;

            auto const& selector = templateArgs.front();
            if (selector.isValue && isNumber(selector.opaque)) {
                auto const index = static_cast<std::size_t>(std::stoul(selector.opaque));
                if (index >= decayed.args().size())
                    return std::nullopt;

                auto result = decayed.args()[index];
                result.reference = TypeRef::Reference::LValue;
                return result;
            }

            if (!selector.isValue)
                return selector;

            return std::nullopt;
        }

        if (name == kAddressof && args.size() == 1) {
            if (auto arg = argType(0)) {
                auto result = arg->decayed();
                result.pointers.push_back(false);
                return result;
            }

            return std::nullopt;
        }
    }

    if (callee.form == Callee::Form::Plain) {
        auto const target = inner.type() == "template_function" ? syntax::field(inner, kName) : std::optional{inner};
        if (auto const declaration = target.has_value() ? declarationOf(*target) : std::nullopt) {
            if (declaration->kind == Declaration::Kind::Local
                || declaration->kind == Declaration::Kind::Parameter
                || declaration->kind == Declaration::Kind::Capture) {
                if (declaration->initializer.has_value()) {
                    auto const init = syntax::unparen(*declaration->initializer);
                    if (init.type() == kLambdaExpression)
                        return lambdaReturn(init);
                }

                return std::nullopt;
            }
        }
    }

    if (callee.form == Callee::Form::Member && callee.receiver) {
        auto const receiver = typeOf(*callee.receiver, byName);
        std::optional<TypeRef> base;
        if (receiver.has_value())
            base = callee.op == kArrowOperator ? arrowTarget(*receiver) : receiver;

        if (base.has_value()) {
            if (auto const* rule = ruleFor(*base)) {
                if (auto const method = rule->methods.find(name); method != rule->methods.end())
                    return fromRule(*base, method->second);

                return std::nullopt;
            }
        }
    }

    // Resolve through the remaining overloads; every candidate must return the same type.
    auto const function2 = syntax::field(call, kFunction);
    auto const targets = callTargets(call, byName);
    if (targets.candidates.empty())
        return std::nullopt;

    Bindings receiverBindings;
    if (callee.form == Callee::Form::Member && callee.receiver) {
        if (auto const receiver = typeOf(*callee.receiver, byName)) {
            if (auto const base = callee.op == kArrowOperator ? arrowTarget(*receiver) : receiver) {
                Bindings found;
                if (base->global)
                    findMethods(qualifiedHead(*base), name, bindingsFor(*base), found, 0);

                receiverBindings = std::move(found);
            }
        }
    }

    (void)function2;

    std::vector<std::optional<TypeRef>> results;
    for (auto const* candidate : targets.candidates) {
        auto bindings = receiverBindings;
        for (auto const& [parameter, arg] : std::views::zip(candidate->templateParams, templateArgs))
            bindings[parameter] = arg;

        results.push_back(returnTypeOf(*candidate, std::move(bindings)));
    }

    auto result = agree(results);
    if (result && byName && callee.form == Callee::Form::Member) {
        auto const receiver = callee.receiver ? typeOf(*callee.receiver, false) : std::nullopt;
        if (not receiver.has_value())
            result->byName = true;
    }

    return result;
}

bool
Resolver::isNoreturnCall(ts::Node call)
{
    auto const function = syntax::field(call, kFunction);
    if (not function.has_value())
        return false;

    auto const callee = parseCallee(*function, source_);

    return !callee.name.empty() && index_.isNoreturn(callee.name);
}

}  // namespace vibe::analysis
