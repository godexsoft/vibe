#include "parse/detail/helpers.hpp"

#include "core/types.hpp"
#include "parse/detail/grammar.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter_node.hpp"
#include "util/treesitter_views.hpp"

#include <fn/and_then.hpp>
#include <fn/filter.hpp>
#include <fn/or_else.hpp>
#include <fn/transform.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::detail {

constexpr auto kUnionSpecifier = "union_specifier";
constexpr auto kVariadicParameterDeclaration = "variadic_parameter_declaration";
constexpr auto kVariadicTypeParameterDeclaration = "variadic_type_parameter_declaration";
constexpr auto kDefaultValue = "default_value";
constexpr auto kFunctionDefinition = "function_definition";
constexpr auto kFieldDeclaration = "field_declaration";

namespace {

namespace grammar = vibe::parse::detail::grammar;
constexpr auto kTemplateParameterList = "template_parameter_list";
constexpr auto kTypeParameterDeclaration = "type_parameter_declaration";
constexpr auto kOptionalTypeParameterDeclaration = "optional_type_parameter_declaration";
constexpr auto kTypenameKeyword = "typename";
constexpr auto kClassKeyword = "class";
constexpr auto kTypeIdentifier = "type_identifier";
constexpr auto kTemplateTemplateParameterDeclaration = "template_template_parameter_declaration";
constexpr auto kTypeParameterKind = "type";
constexpr auto kTemplateParameterKind = "template";
constexpr auto kParameterDeclaration = "parameter_declaration";
constexpr auto kNonTypeParameterKind = "non-type";
constexpr auto kOptionalParameterDeclaration = "optional_parameter_declaration";
constexpr auto kPrimitiveType = "primitive_type";
constexpr auto kQualifiedIdentifier = "qualified_identifier";
constexpr auto kTypeSeparator = " ";
constexpr auto kIdentifier = "identifier";
constexpr auto kAbstractDeclaratorPrefix = "abstract_";
constexpr auto kDeclaratorSuffix = "_declarator";
constexpr auto kDeclaratorWhitespace = " \t\r\n";

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

constexpr auto isRecordSpecifier = ts::ofType(grammar::kClassSpecifier, grammar::kStructSpecifier, kUnionSpecifier);
constexpr auto isTypeQualifier = ts::ofType(grammar::kTypeQualifier);
constexpr auto isParameterDeclaration =
    ts::ofType(kParameterDeclaration, kOptionalParameterDeclaration, kVariadicParameterDeclaration);

std::optional<ts::Node>
findDeclaratorName(ts::Node const& declarator)
{
    static constexpr auto kFieldIdentifier = "field_identifier";

    if (ts::ofType(kIdentifier, kTypeIdentifier, kFieldIdentifier, kQualifiedIdentifier)(declarator))
        return declarator;

    if (declarator.type().starts_with(kAbstractDeclaratorPrefix))
        return std::nullopt;

    // Reference and parenthesized declarators have no declarator field.
    auto const isNested = [](ts::Node const& child) {
        return ts::ofType(kIdentifier, kTypeIdentifier, kFieldIdentifier)(child)
            || child.type().ends_with(kDeclaratorSuffix);
    };
    auto const unnamedNested = [&] {
        return views::namedChildren(declarator) | std::views::filter(isNested) | ranges::first;
    };

    return declarator.childByFieldName(grammar::kDeclaratorField)
        | fn::or_else(unnamedNested)
        | fn::and_then(findDeclaratorName);
}

std::optional<TemplateParameter>
templateParameter(ts::Node const& syntax, std::string_view source);

TemplateParameter
typeParameter(ts::Node const& syntax, std::string_view source)
{
    static constexpr auto kDefaultType = "default_type";

    auto const kind = syntax.type();
    auto const name =
        kind == kOptionalTypeParameterDeclaration ? syntax.childByFieldName(grammar::kNameField) : syntax.namedChild(0);
    auto const qualifier =
        views::children(syntax) | std::views::filter(ts::ofType(kTypenameKeyword, kClassKeyword)) | ranges::last;

    return {
        .name = (name | fn::transform(ts::textIn(source))).value_or(""),
        .kind = kTypeParameterKind,
        .qualifier = (qualifier | fn::transform(ts::textIn(source))).value_or(""),
        .defaultValue = fieldText(syntax, kDefaultType, source),
        .isPack = kind == kVariadicTypeParameterDeclaration,
    };
}

std::optional<TemplateParameter>
templateTemplateParameter(ts::Node const& syntax, std::string_view source)
{
    auto asTemplate = [&](TemplateParameter&& parameter) {
        parameter.kind = kTemplateParameterKind;
        parameter.templateParams = ParserHelper::extractTemplateParameters(syntax, source);

        return std::move(parameter);
    };

    return syntax.namedChild(1)
        | fn::and_then([&](ts::Node const& declaration) { return templateParameter(declaration, source); })
        | fn::transform(asTemplate);
}

TemplateParameter
nonTypeParameter(ts::Node const& syntax, std::string_view source)
{
    static constexpr auto kEllipsis = "...";

    TemplateParameter parameter{
        .kind = kNonTypeParameterKind,
        .type = fieldText(syntax, grammar::kTypeField, source),
        .defaultValue = fieldText(syntax, kDefaultValue, source),
        .isPack = syntax.type() == kVariadicParameterDeclaration,
    };
    auto const declarator = syntax.childByFieldName(grammar::kDeclaratorField);
    auto const name = declarator | fn::and_then(findDeclaratorName);
    if (declarator.has_value() && name.has_value()) {
        parameter.name = name->text(source);
        parameter.type = ParserHelper::declaredType(syntax, *declarator, *name, source);
        if (auto const marker = parameter.type.rfind(kEllipsis); parameter.isPack && marker != std::string::npos)
            parameter.type.erase(marker, 3);
    }

    return parameter;
}

std::optional<TemplateParameter>
templateParameter(ts::Node const& syntax, std::string_view source)
{
    if (ts::ofType(kTypeParameterDeclaration, kOptionalTypeParameterDeclaration, kVariadicTypeParameterDeclaration)(
            syntax
        ))
        return typeParameter(syntax, source);

    if (syntax.type() == kTemplateTemplateParameterDeclaration)
        return templateTemplateParameter(syntax, source);

    if (isParameterDeclaration(syntax))
        return nonTypeParameter(syntax, source);

    return std::nullopt;
}

std::optional<std::vector<TemplateParameter>>
declaredTemplateParameters(ts::Node const& templateDeclaration, std::string_view source)
{
    return templateDeclaration.childByFieldName(grammar::kParametersField)
        | fn::transform([&](ts::Node const& list) { return ParserHelper::extractTemplateParameters(list, source); });
}

std::string
parameterType(ts::Node const& parameter, std::string_view source)
{
    auto const spelled = parameter.childByFieldName(grammar::kTypeField) | fn::or_else([&] {
                             return views::namedChildren(parameter)
                                 | std::views::filter(ts::ofType(kPrimitiveType, kQualifiedIdentifier, kTypeIdentifier))
                                 | ranges::first;
                         });

    // Qualifiers are written east of the type, `T const`, whichever side the source spells them on.
    auto const qualify = [](std::string type, std::string qualifier) {
        return type.empty() ? std::move(qualifier) : std::format("{}{}{}", type, kTypeSeparator, qualifier);
    };

    return views::namedChildren(parameter)
        | std::views::filter(isTypeQualifier)
        | std::views::transform(ts::textIn(source))
        | ranges::fold((spelled | fn::transform(ts::textIn(source))).value_or(""), qualify);
}

std::optional<Parameter>
functionParameter(ts::Node const& syntax, std::string_view source)
{
    static constexpr auto kVoid = "void";

    Parameter parameter{
        .type = parameterType(syntax, source),
        .defaultValue = fieldText(syntax, kDefaultValue, source),
    };
    if (auto const declarator = syntax.childByFieldName(grammar::kDeclaratorField); declarator.has_value()) {
        auto const name = findDeclaratorName(*declarator);
        parameter.name = (name | fn::transform(ts::textIn(source))).value_or("");
        parameter.type += ParserHelper::declaratorSuffix(*declarator, name, source);
    }

    // In C++, a bare void parameter list denotes zero parameters.
    if (parameter.type.empty() || (parameter.type == kVoid && parameter.name.empty()))
        return std::nullopt;

    return parameter;
}

}  // namespace

SourceRange
sourceRange(ts::Node const& node)
{
    auto const start = node.startPoint();
    auto const end = node.endPoint();

    return {
        .start =
            {
                .byte = node.startByte(),
                .line = std::size_t{start.row} + 1,
                .column = std::size_t{start.column} + 1,
            },
        .end = {
            .byte = node.endByte(),
            .line = std::size_t{end.row} + 1,
            .column = std::size_t{end.column} + 1,
        },
    };
}

SourceRange
declarationRange(ts::Node const& node)
{
    static constexpr auto kExportDeclaration = "export_declaration";
    static constexpr auto kOpenBrace = "{";

    // Template and export wrappers belong to the declaration, but an export block does not.
    auto const isWrapper = [](ts::Node const& parent) {
        if (parent.type() == kExportDeclaration)
            return views::children(parent) | ranges::none(ts::ofType(kOpenBrace));

        return ts::ofType(grammar::kTemplateDeclaration, grammar::kTemplateInstantiation)(parent);
    };

    return sourceRange((views::ancestors(node) | std::views::take_while(isWrapper) | ranges::last).value_or(node));
}

bool
isFollowedBySemicolon(ts::Node const& specifier)
{
    static constexpr auto kSemicolon = ";";

    return (specifier.nextSibling() | fn::transform(ts::ofType(kSemicolon))).value_or(false);
}

std::string
fieldText(ts::Node const& node, std::string_view field, std::string_view source)
{
    return (node.childByFieldName(field) | fn::transform(ts::textIn(source))).value_or("");
}

bool
isFriendPlaceholder(ts::Node const& declaration, std::string_view source)
{
    static constexpr auto kPlaceholderTypeSpecifier = "placeholder_type_specifier";
    static constexpr auto kConstraint = "constraint";
    static constexpr auto kFriend = "friend";

    if (not ts::ofType(kFunctionDefinition, grammar::kDeclaration, kFieldDeclaration)(declaration))
        return false;

    return (declaration.childByFieldName(grammar::kTypeField)
            | fn::filter(ts::ofType(kPlaceholderTypeSpecifier))
            | fn::and_then([](ts::Node const& type) { return type.childByFieldName(kConstraint); })
            | fn::transform([&](ts::Node const& constraint) { return constraint.text(source) == kFriend; }))
        .value_or(false);
}

std::optional<ts::Node>
friendDeclarationOf(ts::Node const& declaration, std::string_view source)
{
    static constexpr auto kFriendDeclaration = "friend_declaration";

    if (isFriendPlaceholder(declaration, source))
        return declaration;

    return views::ancestors(declaration)
        | std::views::drop_while(ts::ofType(grammar::kTemplateDeclaration))
        | ranges::first
        | fn::filter(ts::ofType(kFriendDeclaration));
}

bool
isRecordDefinitionWithObjects(ts::Node const& declaration)
{
    static constexpr auto kBody = "body";

    if (not ts::ofType(grammar::kDeclaration, kFieldDeclaration)(declaration))
        return false;

    auto const type = declaration.childByFieldName(grammar::kTypeField);

    return type.has_value()
        && isRecordSpecifier(*type)
        && type->childByFieldName(kBody).has_value()
        && (views::fieldChildren(declaration, grammar::kDeclaratorField) | ranges::any(ts::notMissing));
}

std::optional<ts::Node>
ParserHelper::declaratorName(ts::Node const& declarator)
{
    return findDeclaratorName(declarator);
}

std::string
ParserHelper::declaratorSuffix(ts::Node const& declarator, std::optional<ts::Node> const& name, std::string_view source)
{
    auto suffix = declarator.text(source);
    if (name.has_value()) {
        suffix.erase(name->startByte() - declarator.startByte(), name->endByte() - name->startByte());
    }

    suffix.erase(std::min(suffix.size(), suffix.find_last_not_of(kDeclaratorWhitespace) + 1));

    return suffix;
}

std::string
ParserHelper::declaredType(
    ts::Node const& declaration,
    ts::Node const& declarator,
    ts::Node const& name,
    std::string_view source
)
{
    static constexpr auto kEnumSpecifier = "enum_specifier";
    static constexpr auto kConst = "const";
    static constexpr auto kVolatile = "volatile";
    static constexpr auto kRestrict = "restrict";

    auto const typeNode = declaration.childByFieldName(grammar::kTypeField);
    if (not typeNode.has_value())
        return {};

    // An elaborated specifier is spelled by its keyword and name, without its body.
    auto const elaborated = [&](ts::Node const& type) -> std::optional<std::string> {
        auto const keyword = type.child(0);
        auto const typeName = type.childByFieldName(grammar::kNameField);
        if (not isRecordSpecifier(type) && type.type() != kEnumSpecifier)
            return std::nullopt;

        if (not keyword.has_value() || not typeName.has_value())
            return std::nullopt;

        return keyword->text(source) + kTypeSeparator + typeName->text(source);
    };
    auto const qualify = [](std::string type, std::string qualifier) {
        return std::format("{}{}{}", type, kTypeSeparator, qualifier);
    };
    auto const qualified = views::namedChildren(declaration)
        | std::views::filter(isTypeQualifier)
        | std::views::filter(ts::spelledAs(source, kConst, kVolatile, kRestrict))
        | std::views::transform(ts::textIn(source))
        | ranges::fold(elaborated(*typeNode).value_or(typeNode->text(source)), qualify);

    return qualified + declaratorSuffix(declarator, name, source);
}

bool
ParserHelper::isLocalDeclaration(ts::Node const& declaration)
{
    static constexpr auto kLambdaExpression = "lambda_expression";
    static constexpr auto kCompoundStatement = "compound_statement";

    return views::ancestors(declaration)
        | ranges::any(ts::ofType(kFunctionDefinition, kLambdaExpression, kCompoundStatement));
}

std::vector<TemplateParameter>
ParserHelper::extractTemplateParameters(ts::Node const& node, std::string_view source)
{
    auto const isList = ts::ofType(kTemplateParameterList);
    auto const list =
        isList(node) ? std::optional{node} : views::namedChildren(node) | std::views::filter(isList) | ranges::first;
    if (not list.has_value())
        return {};

    return views::namedChildren(*list)
        | ranges::filterMap([&](ts::Node const& syntax) { return templateParameter(syntax, source); })
        | std::ranges::to<std::vector>();
}

std::vector<Parameter>
ParserHelper::extractParameters(ts::Node const& paramList, std::string_view source)
{
    return views::namedChildren(paramList)
        | std::views::filter(isParameterDeclaration)
        | ranges::filterMap([&](ts::Node const& syntax) { return functionParameter(syntax, source); })
        | std::ranges::to<std::vector>();
}

std::string
ParserHelper::instantiationKind(ts::Node const& instantiation)
{
    static constexpr auto kExtern = "extern";
    static constexpr auto kDefinition = "explicit-instantiation";
    static constexpr auto kDeclaration = "explicit-instantiation-declaration";

    auto const first = instantiation.child(0);

    return first.has_value() && first->type() == kExtern ? kDeclaration : kDefinition;
}

std::vector<std::vector<TemplateParameter>>
ParserHelper::templateHeaders(ts::Node const& node, std::string_view source)
{
    auto const isTemplate = ts::ofType(grammar::kTemplateDeclaration);
    auto headers =
        views::ancestors(node)
        | std::views::take_while(isTemplate)
        | std::views::transform([&](ts::Node const& templateDeclaration) {
              return declaredTemplateParameters(templateDeclaration, source).value_or(std::vector<TemplateParameter>{});
          })
        | std::ranges::to<std::vector>();
    std::ranges::reverse(headers);

    return headers;
}

std::vector<TemplateParameter>
ParserHelper::findTemplateParameters(ts::Node const& node, std::string_view source)
{
    auto const isTemplate = ts::ofType(grammar::kTemplateDeclaration);
    auto const declared = [&](ts::Node const& templateDeclaration) {
        return declaredTemplateParameters(templateDeclaration, source);
    };
    if (isTemplate(node))
        return declared(node).value_or(std::vector<TemplateParameter>{});

    // A member without its own template declaration must not inherit the
    // template parameters of its enclosing record.
    auto const enclosing = [&] {
        return views::ancestors(node)
            | std::views::take_while(std::not_fn(isRecordSpecifier))
            | std::views::filter(isTemplate)
            | ranges::first
            | fn::and_then(declared);
    };
    auto const nested = [&] {
        return views::children(node) | std::views::filter(isTemplate) | ranges::filterMap(declared) | ranges::first;
    };

    return (enclosing() | fn::or_else(nested)).value_or(std::vector<TemplateParameter>{});
}

}  // namespace vibe::detail
