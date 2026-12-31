#pragma once

#include "core/types.hpp"

#include <concepts>
#include <type_traits>

// Every struct of the model lists its fields here once. A structured binding must name all fields, so a new field does not
// compile until it is added.

namespace vibe::core::detail {

/**
 * @brief Whether a type is a struct or its const version.
 *
 * @tparam T The type to test
 * @tparam Struct The struct
 */
template <class T, class Struct>
concept Is = std::same_as<std::remove_const_t<T>, Struct>;

void
visitFields(Is<SourcePosition> auto& value, auto const& visit)
{
    auto& [byte, line, column] = value;
    visit(byte, line, column);
}

void
visitFields(Is<SourceRange> auto& value, auto const& visit)
{
    auto& [file, start, end] = value;
    visit(file, start, end);
}

void
visitFields(Is<CompileTimeConstruct> auto& value, auto const& visit)
{
    auto& [kind, source, operand, binding, form, receiver, collection, collectionTarget, bodyCalls, location] = value;
    visit(kind, source, operand, binding, form, receiver, collection, collectionTarget, bodyCalls, location);
}

void
visitFields(Is<DocumentationCodeBlock> auto& value, auto const& visit)
{
    auto& [code, language, location] = value;
    visit(code, language, location);
}

void
visitFields(Is<DocumentLocations> auto& value, auto const& visit)
{
    auto& [brief, description, params, templateParams, examples] = value;
    visit(brief, description, params, templateParams, examples);
}

void
visitFields(Is<DocumentationTag> auto& value, auto const& visit)
{
    auto& [kind, name, description, location] = value;
    visit(kind, name, description, location);
}

void
visitFields(Is<DocumentationReference> auto& value, auto const& visit)
{
    auto& [target, label, location, targetLocation, diagnostic, offset, length, targetPage, hasExplicitLabel, isSubpage, isCode, isBold, isEmphasis, targetAnchor] =
        value;
    visit(
        target,
        label,
        location,
        targetLocation,
        diagnostic,
        offset,
        length,
        targetPage,
        hasExplicitLabel,
        isSubpage,
        isCode,
        isBold,
        isEmphasis,
        targetAnchor
    );
}

void
visitFields(Is<DocumentationCopy> auto& value, auto const& visit)
{
    auto& [kind, target, location, targetLocation, diagnostic] = value;
    visit(kind, target, location, targetLocation, diagnostic);
}

void
visitFields(Is<AuthoredImage> auto& value, auto const& visit)
{
    auto& [url, location, format, caption, width, height, offset, length, diagnostic] = value;
    visit(url, location, format, caption, width, height, offset, length, diagnostic);
}

void
visitFields(Is<IncludedCode> auto& value, auto const& visit)
{
    auto& [file, block, lineNumbers, trimLeft, location, targetLocation, code, diagnostic, offset, length, valid] =
        value;
    visit(file, block, lineNumbers, trimLeft, location, targetLocation, code, diagnostic, offset, length, valid);
}

void
visitFields(Is<AuthoredAnchor> auto& value, auto const& visit)
{
    auto& [id, title, level, location, offset, length, diagnostic] = value;
    visit(id, title, level, location, offset, length, diagnostic);
}

void
visitFields(Is<Document> auto& value, auto const& visit)
{
    auto& [brief, description, params, paramReferences, templateParams, templateParamReferences, examples, codeBlocks, location, locations, parameterDirections, tags, tagReferences, briefReferences, descriptionReferences, seeAlso, briefAnchors, descriptionAnchors, inheritedFromMemberGroup, isInternal, duplicateLocations, copyDirectives, resolvedCopy, images, includedCode] =
        value;
    visit(
        brief,
        description,
        params,
        paramReferences,
        templateParams,
        templateParamReferences,
        examples,
        codeBlocks,
        location,
        locations,
        parameterDirections,
        tags,
        tagReferences,
        briefReferences,
        descriptionReferences,
        seeAlso,
        briefAnchors,
        descriptionAnchors,
        inheritedFromMemberGroup,
        isInternal,
        duplicateLocations,
        copyDirectives,
        resolvedCopy,
        images,
        includedCode
    );
}

void
visitFields(Is<AuthoredPage> auto& value, auto const& visit)
{
    auto& [id, title, isMainPage, scope, location, doc, diagnostic, anchors, parentPage, isMarkdown, titleFromHeading, images] =
        value;
    visit(
        id,
        title,
        isMainPage,
        scope,
        location,
        doc,
        diagnostic,
        anchors,
        parentPage,
        isMarkdown,
        titleFromHeading,
        images
    );
}

void
visitFields(Is<TemplateParameter> auto& value, auto const& visit)
{
    auto& [name, kind, type, qualifier, defaultValue, isPack, templateParams] = value;
    visit(name, kind, type, qualifier, defaultValue, isPack, templateParams);
}

void
visitFields(Is<Namespace> auto& value, auto const& visit)
{
    auto& [locations, name, doc] = value;
    visit(locations, name, doc);
}

void
visitFields(Is<BaseClass> auto& value, auto const& visit)
{
    auto& [location, type, access, isVirtual, qualifiedName] = value;
    visit(location, type, access, isVirtual, qualifiedName);
}

void
visitFields(Is<FriendDeclaration> auto& value, auto const& visit)
{
    auto& [location, declaration, doc, signature] = value;
    visit(location, declaration, doc, signature);
}

void
visitFields(Is<RecordDetails> auto& value, auto const& visit)
{
    auto& [enclosingRecord, templateKind, requiresClauses, access, bases, derivedRecords, friends, isAbstract] = value;
    visit(enclosingRecord, templateKind, requiresClauses, access, bases, derivedRecords, friends, isAbstract);
}

void
visitFields(Is<Class> auto& value, auto const& visit)
{
    auto& [locations, name, templateParams, doc, record] = value;
    visit(locations, name, templateParams, doc, record);
}

void
visitFields(Is<Struct> auto& value, auto const& visit)
{
    auto& [locations, name, templateParams, doc, record] = value;
    visit(locations, name, templateParams, doc, record);
}

void
visitFields(Is<Union> auto& value, auto const& visit)
{
    auto& [locations, name, templateParams, doc, record] = value;
    visit(locations, name, templateParams, doc, record);
}

void
visitFields(Is<Concept> auto& value, auto const& visit)
{
    auto& [locations, name, templateParams, constraint, constraintLocation, doc] = value;
    visit(locations, name, templateParams, constraint, constraintLocation, doc);
}

void
visitFields(Is<Enumerator> auto& value, auto const& visit)
{
    auto& [locations, name, initializer, doc] = value;
    visit(locations, name, initializer, doc);
}

void
visitFields(Is<Enum> auto& value, auto const& visit)
{
    auto& [locations, name, underlyingType, isScoped, access, enumerators, doc] = value;
    visit(locations, name, underlyingType, isScoped, access, enumerators, doc);
}

void
visitFields(Is<TypeAlias> auto& value, auto const& visit)
{
    auto& [locations, name, templateParams, targetType, isTypedef, access, doc] = value;
    visit(locations, name, templateParams, targetType, isTypedef, access, doc);
}

void
visitFields(Is<Variable> auto& value, auto const& visit)
{
    auto& [locations, name, className, type, templateParams, initializer, bitWidth, access, isStatic, isConstexpr, doc, anonymousUnion] =
        value;
    visit(
        locations,
        name,
        className,
        type,
        templateParams,
        initializer,
        bitWidth,
        access,
        isStatic,
        isConstexpr,
        doc,
        anonymousUnion
    );
}

void
visitFields(Is<IncludeDirective> auto& value, auto const& visit)
{
    auto& [location, path, isSystem, resolved] = value;
    visit(location, path, isSystem, resolved);
}

void
visitFields(Is<FileInfo> auto& value, auto const& visit)
{
    auto& [locations, name, includes, doc] = value;
    visit(locations, name, includes, doc);
}

void
visitFields(Is<Macro> auto& value, auto const& visit)
{
    auto& [locations, name, parameters, replacement, isFunctionLike, doc] = value;
    visit(locations, name, parameters, replacement, isFunctionLike, doc);
}

void
visitFields(Is<ModuleImport> auto& value, auto const& visit)
{
    auto& [location, name, partition, header, isExported] = value;
    visit(location, name, partition, header, isExported);
}

void
visitFields(Is<ModuleExport> auto& value, auto const& visit)
{
    auto& [location, declaration] = value;
    visit(location, declaration);
}

void
visitFields(Is<ModuleUnit> auto& value, auto const& visit)
{
    auto& [locations, name, partition, isInterface, globalFragment, privateFragment, imports, exports, doc] = value;
    visit(locations, name, partition, isInterface, globalFragment, privateFragment, imports, exports, doc);
}

void
visitFields(Is<ExplicitDocumentation> auto& value, auto const& visit)
{
    auto& [kind, target, scope, doc] = value;
    visit(kind, target, scope, doc);
}

void
visitFields(Is<Comment> auto& value, auto const& visit)
{
    auto& [location, text, isAssigned, ownerLocation, explicitDocumentation, attachmentDiagnostic] = value;
    visit(location, text, isAssigned, ownerLocation, explicitDocumentation, attachmentDiagnostic);
}

void
visitFields(Is<Parameter> auto& value, auto const& visit)
{
    auto& [name, type, defaultValue] = value;
    visit(name, type, defaultValue);
}

void
visitFields(Is<CallableQualifiers> auto& value, auto const& visit)
{
    auto& [isVolatile, refQualifier, exceptionSpecification, requiresClauses, attributes, explicitSpecifier, isDefaulted, isDeleted, isConstexpr, isConsteval, isVariadic, isConversion, isTemplate, templateKind, isDeductionGuide, isCoroutine] =
        value;
    visit(
        isVolatile,
        refQualifier,
        exceptionSpecification,
        requiresClauses,
        attributes,
        explicitSpecifier,
        isDefaulted,
        isDeleted,
        isConstexpr,
        isConsteval,
        isVariadic,
        isConversion,
        isTemplate,
        templateKind,
        isDeductionGuide,
        isCoroutine
    );
}

void
visitFields(Is<CallReference> auto& value, auto const& visit)
{
    auto& [name, receiverType, argumentCount, argumentTypes, constructor] = value;
    visit(name, receiverType, argumentCount, argumentTypes, constructor);
}

void
visitFields(Is<MemberFunction> auto& value, auto const& visit)
{
    auto& [locations, name, className, returnType, parameters, calls, templateParams, ownerTemplateParams, isConstructor, isDestructor, isStatic, isConst, isVirtual, isOverride, isPureVirtual, doc, qualifiers, access, memberGroupLocation, writtenNames, identityKey, specializationOf] =
        value;
    visit(
        locations,
        name,
        className,
        returnType,
        parameters,
        calls,
        templateParams,
        ownerTemplateParams,
        isConstructor,
        isDestructor,
        isStatic,
        isConst,
        isVirtual,
        isOverride,
        isPureVirtual,
        doc,
        qualifiers,
        access,
        memberGroupLocation,
        writtenNames,
        identityKey,
        specializationOf
    );
}

void
visitFields(Is<Function> auto& value, auto const& visit)
{
    auto& [locations, name, returnType, parameters, calls, templateParams, ownerTemplateParams, doc, qualifiers, qualifiedOwner, declaringRecord, isConst, memberGroupLocation, writtenNames, identityKey, specializationOf] =
        value;
    visit(
        locations,
        name,
        returnType,
        parameters,
        calls,
        templateParams,
        ownerTemplateParams,
        doc,
        qualifiers,
        qualifiedOwner,
        declaringRecord,
        isConst,
        memberGroupLocation,
        writtenNames,
        identityKey,
        specializationOf
    );
}

void
visitFields(Is<Context::ScopeBinding> auto& value, auto const& visit)
{
    auto& [scope, name, target, location, namespaceAlias, inlineNamespace, namespaceDirective] = value;
    visit(scope, name, target, location, namespaceAlias, inlineNamespace, namespaceDirective);
}

void
visitFields(Is<Context> auto& value, auto const& visit)
{
    auto& [sourcePath, scopeBindings, namedTypes, namespaces, classes, structs, unions, concepts, enums, typeAliases, variables, files, macros, modules, imports, compileTimeConstructs, functions, memberFunctions, comments, pages] =
        value;
    visit(
        sourcePath,
        scopeBindings,
        namedTypes,
        namespaces,
        classes,
        structs,
        unions,
        concepts,
        enums,
        typeAliases,
        variables,
        files,
        macros,
        modules,
        imports,
        compileTimeConstructs,
        functions,
        memberFunctions,
        comments,
        pages
    );
}

}  // namespace vibe::core::detail
