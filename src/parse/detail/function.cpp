#include "parse/detail/function.hpp"

#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"
#include "parse/detail/doc_attachment.hpp"
#include "parse/detail/function_types.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/scope_manager.hpp"
#include "parse/detail/variable.hpp"
#include "parse/source_processing.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <fn/and_then.hpp>
#include <fn/filter.hpp>
#include <fn/or_else.hpp>
#include <fn/transform.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::detail {

constexpr auto kDeclarator = "_declarator";
constexpr auto kIdentifier = "identifier";
constexpr auto kQualifiedIdentifier = "qualified_identifier";
constexpr auto kLambdaExpression = "lambda_expression";
constexpr auto kFunctionDefinition = "function_definition";
constexpr auto kUnionSpecifier = "union_specifier";
constexpr auto kInitDeclarator = "init_declarator";
constexpr auto kVolatile = "volatile";
constexpr auto kAttributeDeclaration = "attribute_declaration";
constexpr auto kAttributeSpecifier = "attribute_specifier";
constexpr auto kMsDeclspecModifier = "ms_declspec_modifier";
constexpr auto kFieldDeclaration = "field_declaration";

namespace {

namespace grammar = vibe::parse::detail::grammar;
constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

constexpr auto isTypeQualifier = ts::ofType(grammar::kTypeQualifier);
constexpr auto isTemplateDeclaration = ts::ofType(grammar::kTemplateDeclaration);

/**
 * @brief How many `::` components of a written owner, such as `Outer<T>::Inner`, have template arguments.
 */
std::size_t
templatedOwnerLevels(std::string_view owner)
{
    return static_cast<std::size_t>(std::ranges::count_if(
        type_identity::splitQualified(owner), [](std::string_view part) { return part.contains('<'); }
    ));
}

std::optional<ts::Node>
wrappedDeclarator(ts::Node const& node)
{
    static constexpr auto kFieldIdentifier = "field_identifier";

    // Reference wrappers do not give their nested declarator a field name.
    auto const isNested = [](ts::Node const& child) {
        return child.type().ends_with(kDeclarator)
            || ts::ofType(kIdentifier, kFieldIdentifier, kQualifiedIdentifier)(child);
    };

    return node.childByFieldName(grammar::kDeclaratorField)
        | fn::or_else([&] { return views::namedChildren(node) | std::views::filter(isNested) | ranges::first; });
}

bool
hasCoroutineOperation(ts::Node const& body)
{
    static constexpr auto kCoAwaitExpression = "co_await_expression";
    static constexpr auto kCoYieldStatement = "co_yield_statement";
    static constexpr auto kCoReturnStatement = "co_return_statement";

    // Operations in nested callables and records belong to them, not to the enclosing function.
    auto const isNestedScope = ts::ofType(
        kLambdaExpression, kFunctionDefinition, grammar::kClassSpecifier, grammar::kStructSpecifier, kUnionSpecifier
    );

    return views::descendants(body, isNestedScope)
        | ranges::any(ts::ofType(kCoAwaitExpression, kCoYieldStatement, kCoReturnStatement));
}

/**
 * Splits `*(&f)(int)` into the declared name and the innermost declarator that binds it.
 */
std::optional<DeclaratorParts>
splitDeclarator(ts::Node const& outerDeclarator)
{
    static constexpr auto kParenthesizedDeclarator = "parenthesized_declarator";
    static constexpr auto kAttributedDeclarator = "attributed_declarator";

    auto const isWrapper = [](ts::Node const& node) {
        return node.type().ends_with(kDeclarator) && node.type() != kInitDeclarator;
    };
    auto const chain = views::iterate(outerDeclarator, wrappedDeclarator);
    auto const binding = chain
        | std::views::take_while(isWrapper)
        | std::views::filter(ts::notType(kParenthesizedDeclarator, kAttributedDeclarator))
        | ranges::last;

    return chain | std::views::drop_while(isWrapper) | ranges::first | fn::transform([&](ts::Node const& name) {
               return DeclaratorParts{.name = name, .binding = binding};
           });
}

/**
 * The unqualified name of `A::B::name`.
 */
std::optional<ts::Node>
unqualifiedName(ts::Node const& name)
{
    return views::iterate(name, ts::field(grammar::kNameField))
        | std::views::drop_while(ts::ofType(kQualifiedIdentifier))
        | ranges::first;
}

std::string
withTypeQualifiers(ts::Node const& part, std::string type, std::string_view source)
{
    static constexpr auto kConst = "const";

    return views::namedChildren(part)
        | std::views::filter(isTypeQualifier)
        | std::views::filter(ts::spelledAs(source, kConst, kVolatile))
        | std::views::transform(ts::textIn(source))
        | ranges::fold(std::move(type), [](std::string type, std::string qualifier) {
               return std::format("{} {}", type, qualifier);
           });
}

std::vector<std::string>
spellings(auto&& nodes, std::string_view source)
{
    return std::forward<decltype(nodes)>(nodes)
        | std::views::transform(ts::textIn(source))
        | std::ranges::to<std::vector>();
}

constexpr auto isAttribute = ts::ofType(kAttributeDeclaration, kAttributeSpecifier, kMsDeclspecModifier);

std::optional<Callable>
extractCallable(
    ts::Node const& node,
    ts::Node const& outerDeclarator,
    std::string_view source,
    bool includeLambdas = false
)
{
    static constexpr auto kOperatorCast = "operator_cast";
    static constexpr auto kAbstractFunctionDeclarator = "abstract_function_declarator";
    static constexpr auto kTRN = " \t\r\n";
    static constexpr auto kEllipsis = "...";
    static constexpr auto kExplicitSpecialization = "explicit-specialization";
    static constexpr auto kPrimary = "primary";
    static constexpr auto kRequiresClause = "requires_clause";
    static constexpr auto kRefQualifier = "ref_qualifier";
    static constexpr auto kNoexcept = "noexcept";
    static constexpr auto kThrowSpecifier = "throw_specifier";
    static constexpr auto kTrailingReturnType = "trailing_return_type";
    static constexpr auto kVirtualSpecifier = "virtual_specifier";
    static constexpr auto kStorageClassSpecifier = "storage_class_specifier";
    static constexpr auto kConstexpr = "constexpr";
    static constexpr auto kConsteval = "consteval";
    static constexpr auto kExplicitFunctionSpecifier = "explicit_function_specifier";
    static constexpr auto kDefaultMethodClause = "default_method_clause";
    static constexpr auto kDeleteMethodClause = "delete_method_clause";
    static constexpr auto kEqualsSign = "=";
    static constexpr auto kNumberLiteral = "number_literal";
    static constexpr auto kZeroText = "0";
    static constexpr auto kCoroutinePrefix = "co_";
    static constexpr auto kBody = "body";
    static constexpr auto kArrowOperator = "->";
    static constexpr auto kStdSharedPtr = "std::shared_ptr<";
    static constexpr auto kStdUniquePtr = "std::unique_ptr<";
    static constexpr auto kStdWeakPtr = "std::weak_ptr<";
    static constexpr auto kDeclarationNodeType = "declaration";
    static constexpr auto kCallExpression = "call_expression";
    static constexpr auto kCompoundLiteralExpression = "compound_literal_expression";
    static constexpr auto kNewExpression = "new_expression";
    static constexpr auto kFieldInitializer = "field_initializer";
    static constexpr auto kFunction = "function";
    static constexpr auto kArgumentList = "argument_list";
    static constexpr auto kInitializerList = "initializer_list";
    static constexpr auto kTypeIdentifier = "type_identifier";
    static constexpr auto kFieldInitializerList = "field_initializer_list";

    auto const parts = splitDeclarator(outerDeclarator);
    if (not parts.has_value())
        return std::nullopt;

    Callable callable;
    auto binding = parts->binding;
    auto const nameStart = parts->name.startByte();
    auto const unqualified = unqualifiedName(parts->name);
    if (not unqualified.has_value())
        return std::nullopt;

    auto const name = *unqualified;
    if (name.startByte() != nameStart) {
        auto const prefix = source.substr(nameStart, name.startByte() - nameStart);
        auto const delimiter = prefix.rfind(kScopeDelimiter);
        if (delimiter != std::string_view::npos)
            callable.owner = prefix.substr(0, delimiter == 0 ? kScopeDelimiter.size() : delimiter);
    }

    if (name.type() == kOperatorCast) {
        auto const type = name.childByFieldName(grammar::kTypeField);
        auto const declarator = name.childByFieldName(grammar::kDeclaratorField);
        auto const start = declarator ? declarator->startByte() : 0;
        auto const abstract = views::iterate(declarator, wrappedDeclarator)
            | std::views::filter(ts::ofType(kAbstractFunctionDeclarator))
            | ranges::first;
        if (not type.has_value() || not abstract.has_value())
            return std::nullopt;

        binding = abstract;
        callable.qualifiers.isConversion = true;
        callable.returnType = withTypeQualifiers(name, type->text(source), source);
        callable.returnType += source.substr(start, abstract->startByte() - start);

        // The name stays as written, so references spelled after the declaration still find it.
        auto const written = source.substr(name.startByte(), abstract->startByte() - name.startByte());
        callable.name = written.substr(0, written.find_last_not_of(kTRN) + 1);
    } else {
        if (not binding.has_value() || binding->type() != grammar::kFunctionDeclarator)
            return std::nullopt;  // A pointer or reference variable can have its own function type.

        callable.name = name.text(source);
        if (auto const type = node.childByFieldName(grammar::kTypeField); type.has_value()) {
            callable.returnType = withTypeQualifiers(node, type->text(source), source);
            auto suffix = outerDeclarator.text(source);
            suffix.erase(binding->startByte() - outerDeclarator.startByte(), binding->endByte() - binding->startByte());
            auto const last = suffix.find_last_not_of(kTRN);
            if (last != std::string::npos)
                callable.returnType.append(suffix, 0, last + 1);
        }
    }

    if (auto const params = binding->childByFieldName(grammar::kParametersField); params.has_value()) {
        callable.parameters = ParserHelper::extractParameters(*params, source);
        callable.qualifiers.isVariadic = views::children(*params) | ranges::any(ts::ofType(kEllipsis));
    }

    // An out-of-class member of a class template repeats one header per templated owner level, such as
    // `Box<T>`, before any header of its own. The repeated headers declare the class's parameters.
    auto const headers = ParserHelper::templateHeaders(node, source);
    auto const ownerLevels = templatedOwnerLevels(callable.owner);
    callable.ownsTemplateHeader = headers.size() > ownerLevels;
    auto const ownerHeaders = callable.ownsTemplateHeader ? headers.size() - 1 : headers.size();
    for (auto const& header : headers | std::views::take(ownerHeaders))
        callable.ownerTemplateParams.append_range(header);

    // Leading constraints belong to the template, trailing constraints to the function declarator.
    if (node.type() == grammar::kTemplateInstantiation) {
        callable.qualifiers.templateKind = ParserHelper::instantiationKind(node);
    } else if (auto const parent = node.parent() | fn::filter(isTemplateDeclaration); parent.has_value()) {
        auto const isSpecialization =
            (parent->childByFieldName(grammar::kParametersField) | fn::transform([](ts::Node const& list) {
                 return list.namedChildCount() == 0;
             })).value_or(false);

        // A class template's header is not the member's own: `template <class T> void Box<T>::put(T)`.
        // An empty `template <>` header still marks an explicit specialization of the member.
        if (callable.ownsTemplateHeader || isSpecialization) {
            callable.qualifiers.isTemplate = true;
            callable.qualifiers.templateKind = isSpecialization ? kExplicitSpecialization : kPrimary;
            callable.qualifiers.requiresClauses =
                spellings(views::namedChildren(*parent) | std::views::filter(ts::ofType(kRequiresClause)), source);
        }
    }

    auto const declaratorPart = [&](Callable callable, ts::Node const& child) {
        auto const kind = child.type();
        if (isAttribute(child)) {
            callable.qualifiers.attributes.push_back(child.text(source));
        } else if (kind == grammar::kTypeQualifier) {
            auto const qualifier = child.text(source);
            callable.isConst |= qualifier == grammar::kConstKeyword;
            callable.qualifiers.isVolatile |= qualifier == kVolatile;
        } else if (kind == kRefQualifier) {
            callable.qualifiers.refQualifier = child.text(source);
        } else if (kind == kNoexcept || kind == kThrowSpecifier) {
            callable.qualifiers.exceptionSpecification = child.text(source);
        } else if (kind == kTrailingReturnType) {
            if (auto const type = child.namedChild(0); type.has_value()) {
                callable.qualifiers.isDeductionGuide =
                    !callable.qualifiers.isConversion && !node.childByFieldName(grammar::kTypeField).has_value();
                callable.returnType = type->text(source);
            }
        } else if (kind == kRequiresClause) {
            callable.qualifiers.requiresClauses.push_back(child.text(source));
        } else if (kind == kVirtualSpecifier) {
            callable.isOverride |= child.text(source) == grammar::kOverrideKeyword;
        }

        return callable;
    };
    auto const specifierPart = [&](Callable callable, ts::Node const& child) {
        auto const kind = child.type();
        if (isAttribute(child)) {
            callable.qualifiers.attributes.push_back(child.text(source));
        } else if (kind == grammar::kVirtualKeyword) {
            callable.isVirtual = true;
        } else if (kind == kStorageClassSpecifier) {
            callable.isStatic |= child.text(source) == grammar::kStaticKeyword;
        } else if (kind == grammar::kTypeQualifier) {
            auto const qualifier = child.text(source);
            callable.qualifiers.isConstexpr |= qualifier == kConstexpr;
            callable.qualifiers.isConsteval |= qualifier == kConsteval;
        } else if (kind == kExplicitFunctionSpecifier) {
            callable.qualifiers.explicitSpecifier = child.text(source);
        } else if (kind == kDefaultMethodClause) {
            callable.qualifiers.isDefaulted = true;
        } else if (kind == kDeleteMethodClause) {
            callable.qualifiers.isDeleted = true;
        } else if (kind == kEqualsSign && node.type() == kFieldDeclaration) {
            auto const value = child.nextNamedSibling();
            callable.isPureVirtual = value && value->type() == kNumberLiteral && value->text(source) == kZeroText;
        }

        return callable;
    };
    callable = views::namedChildren(*binding) | ranges::fold(std::move(callable), declaratorPart);
    callable = views::children(node) | ranges::fold(std::move(callable), specifierPart);
    callable.isVirtual |= callable.isPureVirtual;

    auto const isCoroutine = [&](ts::Node const& body) {
        auto const bodyText = source.substr(body.startByte(), body.endByte() - body.startByte());
        return bodyText.contains(kCoroutinePrefix) && hasCoroutineOperation(body);
    };
    callable.qualifiers.isCoroutine =
        (node.childByFieldName(kBody) | fn::transform(isCoroutine)).value_or(callable.qualifiers.isCoroutine);
    auto const collectCalls = [&](ts::Node const& root) {
        std::unordered_map<std::string, std::string> localTypes;
        for (auto const& parameter : callable.parameters) {
            if (not parameter.name.empty())
                localTypes[parameter.name] = parameter.type;
        }

        auto const receiverType = [&](std::string_view name) -> std::string {
            auto const separator = name.rfind(kArrowOperator);
            auto const dot = name.rfind('.');
            auto const end = separator != std::string_view::npos ? separator : dot;
            if (end == std::string_view::npos)
                return {};

            auto const receiver = name.substr(0, end);
            if (receiver.empty()
                || !std::ranges::all_of(receiver, [](unsigned char ch) { return std::isalnum(ch) || ch == '_'; }))
                return {};

            auto const found = localTypes.find(std::string(receiver));

            return found == localTypes.end() ? std::string{} : found->second;
        };
        auto const localType = [](std::string type) {
            for (auto const wrapper : {kStdSharedPtr, kStdUniquePtr, kStdWeakPtr}) {
                if (type.starts_with(wrapper) && type.ends_with('>')) {
                    auto inner = type.substr(std::string_view(wrapper).size());
                    inner.pop_back();
                    auto const comma = inner.find(',');
                    return inner.substr(0, comma);
                }
            }

            return type;
        };
        auto const nested = [&](ts::Node const& child) {
            return (not includeLambdas && child.type() == kLambdaExpression)
                || ts::
                    ofType(kFunctionDefinition, grammar::kClassSpecifier, grammar::kStructSpecifier, kUnionSpecifier)(
                        child
                    );
        };
        for (auto const& expression : views::descendants(root, nested)) {
            auto const kind = expression.type();
            if (kind == kDeclarationNodeType) {
                auto const type = expression.childByFieldName(grammar::kTypeField);
                auto declarator = expression.childByFieldName(grammar::kDeclaratorField);
                if (type && declarator) {
                    if (declarator->type() == kInitDeclarator)
                        declarator = declarator->childByFieldName(grammar::kDeclaratorField);

                    if (declarator && declarator->type() == kIdentifier)
                        localTypes[declarator->text(source)] = localType(type->text(source));
                }
            }

            if (kind != kCallExpression
                && kind != kCompoundLiteralExpression
                && kind != kNewExpression
                && kind != kInitDeclarator
                && kind != kFieldInitializer)
                continue;

            std::optional<ts::Node> target;
            if (kind == kCallExpression) {
                target = expression.childByFieldName(kFunction);
            } else if (kind != kInitDeclarator) {
                target = views::namedChildren(expression) | ranges::first;
            }

            auto arguments = views::namedChildren(expression)
                | std::views::filter(ts::ofType(kArgumentList, kInitializerList))
                | ranges::first;
            if (kind == kInitDeclarator && arguments) {
                auto declaration = expression.parent();
                target = declaration
                    | fn::and_then([](ts::Node const& parent) { return views::namedChildren(parent) | ranges::first; });
            }

            if (kind == kFieldInitializer
                && target
                && target->type() != kTypeIdentifier
                && target->type() != kQualifiedIdentifier)
                continue;

            if (not target || not arguments)
                continue;

            auto name = target->text(source);
            auto type = receiverType(name);
            std::vector<std::string> argumentTypes;
            argumentTypes.reserve(arguments->namedChildCount());
            for (auto const& argument : views::namedChildren(*arguments)) {
                auto const spelled = argument.text(source);
                auto const found = argument.type() == "identifier" ? localTypes.find(spelled) : localTypes.end();
                argumentTypes.push_back(found == localTypes.end() ? std::string{} : found->second);
            }

            CallReference call{
                .name = std::move(name),
                .receiverType = std::move(type),
                .argumentCount = arguments->namedChildCount(),
                .argumentTypes = std::move(argumentTypes),
                .constructor = kind != kCallExpression,
            };
            if (not call.name.empty() && std::ranges::find(callable.calls, call) == callable.calls.end())
                callable.calls.push_back(std::move(call));
        }
    };
    if (auto body = node.childByFieldName(kBody)) {
        collectCalls(*body);
        for (auto const& child : views::namedChildren(node)) {
            if (child.type() == kFieldInitializerList)
                collectCalls(child);
        }
    }

    return callable;
}

void
emitCallable(
    Callable callable,
    SourceRange location,
    std::optional<Document> const& doc,
    std::vector<TemplateParameter> const& templateParams,
    Context& ctx,
    ScopeManager const& scopeManager,
    bool isFriend,
    std::optional<SourceRange> memberGroupLocation
)
{
    auto const currentClass = scopeManager.getCurrentClass();
    if (currentClass && callable.owner.empty() && !isFriend) {
        auto const isConstructor = callable.name == *currentClass;
        auto const isDestructor = callable.name == grammar::kDestructorPrefix + *currentClass;
        ctx.memberFunctions.push_back({
            .locations = {std::move(location)},
            .name = std::move(callable.name),
            .className = scopeManager.getQualifiedName(*currentClass),
            .returnType = std::move(callable.returnType),
            .parameters = std::move(callable.parameters),
            .calls = std::move(callable.calls),
            .templateParams = templateParams,
            .isConstructor = isConstructor,
            .isDestructor = isDestructor,
            .isStatic = callable.isStatic,
            .isConst = callable.isConst,
            .isVirtual = callable.isVirtual,
            .isOverride = callable.isOverride,
            .isPureVirtual = callable.isPureVirtual,
            .doc = doc,
            .qualifiers = std::move(callable.qualifiers),
            .access = scopeManager.currentAccess(),
            .memberGroupLocation = std::move(memberGroupLocation),
        });
    } else {
        auto scope = scopeManager.getQualifiedCurrentNamespace();
        auto qualifiedOwner = callable.owner;
        if (!qualifiedOwner.empty() && !qualifiedOwner.starts_with(kScopeDelimiter))
            qualifiedOwner = std::format("{}{}{}", scope, kScopeDelimiter, qualifiedOwner);

        if (!qualifiedOwner.empty())
            scope = qualifiedOwner == kScopeDelimiter ? "" : qualifiedOwner;

        ctx.functions.push_back({
            .locations = {std::move(location)},
            .name = std::format("{}{}{}", scope, kScopeDelimiter, callable.name),
            .returnType = std::move(callable.returnType),
            .parameters = std::move(callable.parameters),
            .calls = std::move(callable.calls),
            .templateParams = callable.ownsTemplateHeader ? templateParams : std::vector<TemplateParameter>{},
            .ownerTemplateParams = std::move(callable.ownerTemplateParams),
            .doc = doc,
            .qualifiers = std::move(callable.qualifiers),
            .qualifiedOwner = std::move(qualifiedOwner),
            .declaringRecord = isFriend && currentClass ? scopeManager.getQualifiedName(*currentClass) : std::string{},
            .isConst = callable.isConst,
            .memberGroupLocation = std::move(memberGroupLocation),
        });
    }
}

}  // namespace

std::optional<Function>
parseFunctionSelector(std::string_view declaration)
{
    auto const parseSelector = [](std::string text) -> std::optional<Function> {
        if (!text.ends_with(';'))
            text += ';';

        auto const ast = parse::parseCpp(SourceText{text});
        if (not ast.has_value() || ast->rootNode().hasError() || ast->rootNode().namedChildCount() != 1)
            return std::nullopt;

        auto const enclosedDeclaration = [](ts::Node const& templateDeclaration) {
            return views::namedChildren(templateDeclaration)
                | std::views::filter(ts::ofType(grammar::kDeclaration, grammar::kTemplateDeclaration))
                | ranges::first;
        };
        auto const node = views::iterate(ast->rootNode().namedChild(0), enclosedDeclaration)
            | std::views::drop_while(isTemplateDeclaration)
            | ranges::first;
        if (not node.has_value() || node->type() != grammar::kDeclaration)
            return std::nullopt;

        auto const declarators =
            views::fieldChildren(*node, grammar::kDeclaratorField) | std::ranges::to<std::vector>();
        if (declarators.size() != 1)
            return std::nullopt;

        auto callable = extractCallable(*node, declarators.front(), text);
        if (not callable.has_value())
            return std::nullopt;

        auto name = callable->owner;
        if (!name.empty() && name != kScopeDelimiter)
            name += kScopeDelimiter;

        name += callable->name;

        return Function{
            .name = std::move(name),
            .parameters = std::move(callable->parameters),
            .templateParams = callable->ownsTemplateHeader
                ? ParserHelper::findTemplateParameters(*node, text)
                : std::vector<TemplateParameter>{},
            .ownerTemplateParams = std::move(callable->ownerTemplateParams),
            .qualifiers = std::move(callable->qualifiers),
            .isConst = callable->isConst,
        };
    };

    if (auto selector = parseSelector(std::string(declaration)); selector.has_value())
        return selector;

    return parseSelector(std::format("void {}", declaration));
}

std::expected<void, std::string>
FunctionCommand::execute(ts::Node const& node, std::string_view source, Context& ctx, ScopeManager& scopeManager) const
{
    static constexpr auto kCallgraph = "callgraph";
    static constexpr auto kFriend = "friend ";

    // Declarations in function bodies are local, including `T name(args);` parsed as a function declaration.
    if (ParserHelper::isLocalDeclaration(node))
        return {};

    auto const declarators = views::fieldChildren(node, grammar::kDeclaratorField)
        | std::views::filter(ts::notMissing)
        | std::ranges::to<std::vector>();
    if (declarators.empty())
        return {};

    auto const declaration = declarationRange(node);
    auto const friendDeclaration = friendDeclarationOf(node, source);

    // A friend is documented at its `friend` keyword, and the record's friend list shares that comment.
    auto const doc = friendDeclaration.has_value()
        ? DocAttachment::documentationFor(ctx, declarationRange(*friendDeclaration), DocAttachment::Attachment::Shared)
        : DocAttachment::documentationFor(
              ctx,
              declaration,
              DocAttachment::Attachment::Exclusive,
              isRecordDefinitionWithObjects(node) ? DocAttachment::Position::Trailing : DocAttachment::Position::Either
          );
    auto const memberGroup = scopeManager.memberGroup(declaration.start.byte);
    auto const templateParams = ParserHelper::findTemplateParameters(node, source);
    auto const includeLambdas =
        doc && std::ranges::any_of(doc->tags, [](DocumentationTag const& tag) { return tag.kind == kCallgraph; });

    for (auto const& declarator : declarators) {
        auto location = declarators.size() == 1 ? declaration : sourceRange(declarator);
        if (auto callable = extractCallable(node, declarator, source, includeLambdas); callable.has_value()) {
            if (isFriendPlaceholder(node, source) && callable->returnType.starts_with(kFriend))
                callable->returnType.erase(0, std::string_view{kFriend}.size());

            emitCallable(
                std::move(*callable),
                std::move(location),
                doc,
                templateParams,
                ctx,
                scopeManager,
                friendDeclaration.has_value(),
                memberGroup
            );
        } else if (node.type() == grammar::kDeclaration || node.type() == kFieldDeclaration) {
            collectVariable(node, declarator, source, std::move(location), doc, templateParams, ctx, scopeManager);
        }
    }

    return {};
}

}  // namespace vibe::detail
