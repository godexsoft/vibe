#pragma once

#include "context/callable_identity.hpp"
#include "context/documentation_resolver.hpp"
#include "core/types.hpp"
#include "render/serialization.hpp"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace vibe::serialization::detail {
namespace rg = std::ranges;

class JsonValue;

// Serialized field and category names.
constexpr auto kAccessKey = "access";

constexpr auto kAnchorsKey = "anchors";
constexpr auto kAnonymousUnionKey = "anonymousUnion";
constexpr auto kArgumentCountKey = "argumentCount";
constexpr auto kArgumentTypesKey = "argumentTypes";
constexpr auto kAttachmentDiagnosticKey = "attachmentDiagnostic";
constexpr auto kAttributesKey = "attributes";
constexpr auto kBasesKey = "bases";
constexpr auto kBindingKey = "binding";
constexpr auto kBitWidthKey = "bitWidth";
constexpr auto kBlockKey = "block";
constexpr auto kBodyCallsKey = "bodyCalls";
constexpr auto kBriefAnchorsKey = "briefAnchors";
constexpr auto kBriefKey = "brief";
constexpr auto kBriefLocationKey = "briefLocation";
constexpr auto kBriefReferencesKey = "briefReferences";
constexpr auto kByteKey = "byte";
constexpr auto kCallsKey = "calls";
constexpr auto kCaptionKey = "caption";
constexpr auto kClassCountKey = "classCount";
constexpr auto kClassNameKey = "className";
constexpr auto kClassesKey = "classes";
constexpr auto kCodeBlocksKey = "codeBlocks";
constexpr auto kCodeKey = "code";
constexpr auto kCollectionKey = "collection";
constexpr auto kCollectionTargetKey = "collectionTarget";
constexpr auto kColumnKey = "column";
constexpr auto kCommentsKey = "comments";
constexpr auto kCompileTimeConstructsKey = "compileTimeConstructs";
constexpr auto kConceptCountKey = "conceptCount";
constexpr auto kConceptTargetKey = "conceptTarget";
constexpr auto kConceptsKey = "concepts";
constexpr auto kConstraintKey = "constraint";
constexpr auto kConstraintLocationKey = "constraintLocation";
constexpr auto kConstructorKey = "constructor";
constexpr auto kCopyDirectivesKey = "copyDirectives";
constexpr auto kDeclarationKey = "declaration";
constexpr auto kDeclaringRecordKey = "declaringRecord";
constexpr auto kDefaultValueKey = "defaultValue";
constexpr auto kDerivedRecordsKey = "derivedRecords";
constexpr auto kDescriptionAnchorsKey = "descriptionAnchors";
constexpr auto kDescriptionKey = "description";
constexpr auto kDescriptionLocationKey = "descriptionLocation";
constexpr auto kDescriptionReferencesKey = "descriptionReferences";
constexpr auto kDiagnosticKey = "diagnostic";
constexpr auto kDirectionKey = "direction";
constexpr auto kDuplicateDocumentation = "Duplicate documentation; another comment documents this entity";
constexpr auto kDuplicateDocumentationFormat = "Duplicate documentation; the comment at {}:{} documents this entity";
constexpr auto kDuplicateLocationsKey = "duplicateLocations";
constexpr auto kDocumentationDiagnosticsKey = "documentationDiagnostics";
constexpr auto kDocumentationKey = "documentation";
constexpr auto kDocumentationSelectorKey = "documentationSelector";
constexpr auto kDocumentedClassCountKey = "documentedClassCount";
constexpr auto kDocumentedConceptCountKey = "documentedConceptCount";
constexpr auto kDocumentedEntitiesKey = "documentedEntities";
constexpr auto kDocumentedEnumCountKey = "documentedEnumCount";
constexpr auto kDocumentedEnumeratorCountKey = "documentedEnumeratorCount";
constexpr auto kDocumentedFileCountKey = "documentedFileCount";
constexpr auto kDocumentedFunctionCountKey = "documentedFunctionCount";
constexpr auto kDocumentedMacroCountKey = "documentedMacroCount";
constexpr auto kDocumentedMemberFunctionCountKey = "documentedMemberFunctionCount";
constexpr auto kDocumentedModuleCountKey = "documentedModuleCount";
constexpr auto kDocumentedNamespaceCountKey = "documentedNamespaceCount";
constexpr auto kDocumentedStructCountKey = "documentedStructCount";
constexpr auto kDocumentedTypeAliasCountKey = "documentedTypeAliasCount";
constexpr auto kDocumentedUnionCountKey = "documentedUnionCount";
constexpr auto kDocumentedVariableCountKey = "documentedVariableCount";
constexpr auto kEnclosingRecordKey = "enclosingRecord";
constexpr auto kEndKey = "end";
constexpr auto kEnumCountKey = "enumCount";
constexpr auto kEnumeratorCountKey = "enumeratorCount";
constexpr auto kEnumeratorsKey = "enumerators";
constexpr auto kEnumsKey = "enums";
constexpr auto kExampleLocationsKey = "exampleLocations";
constexpr auto kExamplesKey = "examples";
constexpr auto kExceptionSpecificationKey = "exceptionSpecification";
constexpr auto kExplicitSpecifierKey = "explicitSpecifier";
constexpr auto kExportsKey = "exports";
constexpr auto kFileCountKey = "fileCount";
constexpr auto kFileKey = "file";
constexpr auto kFileTargetKey = "fileTarget";
constexpr auto kFilesKey = "files";
constexpr auto kFormKey = "form";
constexpr auto kFormatKey = "format";
constexpr auto kFriendsKey = "friends";
constexpr auto kFunctionCountKey = "functionCount";
constexpr auto kFunctionsKey = "functions";
constexpr auto kGlobalFragmentKey = "globalFragment";
constexpr auto kHasDocumentationKey = "hasDocumentation";
constexpr auto kHasExplicitLabelKey = "hasExplicitLabel";
constexpr auto kHasUniqueIdKey = "hasUniqueId";
constexpr auto kHeaderKey = "header";
constexpr auto kHeightKey = "height";
constexpr auto kIdKey = "id";
constexpr auto kImagesKey = "images";
constexpr auto kImportsKey = "imports";
constexpr auto kIncludedCodeKey = "includedCode";
constexpr auto kIncludesKey = "includes";
constexpr auto kInheritedFromMemberGroupKey = "inheritedFromMemberGroup";
constexpr auto kInitializerKey = "initializer";
constexpr auto kIsAbstractKey = "isAbstract";
constexpr auto kIsAnonymousKey = "isAnonymous";
constexpr auto kIsAssignedKey = "isAssigned";
constexpr auto kIsBoldKey = "isBold";
constexpr auto kIsCodeKey = "isCode";
constexpr auto kIsConstKey = "isConst";
constexpr auto kIsConstevalKey = "isConsteval";
constexpr auto kIsConstexprKey = "isConstexpr";
constexpr auto kIsConstructorKey = "isConstructor";
constexpr auto kIsConversionKey = "isConversion";
constexpr auto kIsCoroutineKey = "isCoroutine";
constexpr auto kIsDeductionGuideKey = "isDeductionGuide";
constexpr auto kIsDefaultedKey = "isDefaulted";
constexpr auto kIsDeletedKey = "isDeleted";
constexpr auto kIsDestructorKey = "isDestructor";
constexpr auto kIsEmphasisKey = "isEmphasis";
constexpr auto kIsExportedKey = "isExported";
constexpr auto kIsFunctionLikeKey = "isFunctionLike";
constexpr auto kIsInterfaceKey = "isInterface";
constexpr auto kIsInternalKey = "isInternal";
constexpr auto kIsMainPageKey = "isMainPage";
constexpr auto kIsMarkdownKey = "isMarkdown";
constexpr auto kIsOverrideKey = "isOverride";
constexpr auto kIsPackKey = "isPack";
constexpr auto kIsPureVirtualKey = "isPureVirtual";
constexpr auto kIsScopedKey = "isScoped";
constexpr auto kIsStaticKey = "isStatic";
constexpr auto kIsSubpageKey = "isSubpage";
constexpr auto kIsSystemKey = "isSystem";
constexpr auto kIsTemplateKey = "isTemplate";
constexpr auto kIsTypedefKey = "isTypedef";
constexpr auto kIsVariadicKey = "isVariadic";
constexpr auto kIsVirtualKey = "isVirtual";
constexpr auto kIsVolatileKey = "isVolatile";
constexpr auto kIdentityKey = "identityKey";
constexpr auto kWrittenNamesKey = "writtenNames";
constexpr auto kSpecializationOfKey = "specializationOf";
constexpr auto kKindKey = "kind";
constexpr auto kLabelKey = "label";
constexpr auto kLanguageKey = "language";
constexpr auto kLengthKey = "length";
constexpr auto kLevelKey = "level";
constexpr auto kLineKey = "line";
constexpr auto kLineNumbersKey = "lineNumbers";
constexpr auto kLocationKey = "location";
constexpr auto kLocationsKey = "locations";
constexpr auto kMacroCountKey = "macroCount";
constexpr auto kMacrosKey = "macros";
constexpr auto kMarkdownPagePathsKey = "markdownPagePaths";
constexpr auto kMemberFunctionCountKey = "memberFunctionCount";
constexpr auto kMemberFunctionsKey = "memberFunctions";
constexpr auto kMemberGroupLocationKey = "memberGroupLocation";
constexpr auto kMessageKey = "message";
constexpr auto kModuleCountKey = "moduleCount";
constexpr auto kModulesKey = "modules";
constexpr auto kNameKey = "name";
constexpr auto kNamespaceCountKey = "namespaceCount";
constexpr auto kNamespacesKey = "namespaces";
constexpr auto kOffsetKey = "offset";
constexpr auto kOperandKey = "operand";
constexpr auto kOwnerLocationKey = "ownerLocation";
constexpr auto kPagesKey = "pages";
constexpr auto kParametersKey = "parameters";
constexpr auto kParentPageKey = "parentPage";
constexpr auto kPartitionKey = "partition";
constexpr auto kPathKey = "path";
constexpr auto kPrivateFragmentKey = "privateFragment";
constexpr auto kQualifiedNameKey = "qualifiedName";
constexpr auto kQualifiedOwnerKey = "qualifiedOwner";
constexpr auto kQualifierKey = "qualifier";
constexpr auto kReceiverKey = "receiver";
constexpr auto kReceiverTypeKey = "receiverType";
constexpr auto kRefQualifierKey = "refQualifier";
constexpr auto kReferencesKey = "references";
constexpr auto kReplacementKey = "replacement";
constexpr auto kRequiresClausesKey = "requiresClauses";
constexpr auto kResolvedKey = "resolved";
constexpr auto kReturnTypeKey = "returnType";
constexpr auto kSeeAlsoKey = "seeAlso";
constexpr auto kSignatureKey = "signature";
constexpr auto kSourceKey = "source";
constexpr auto kStartKey = "start";
constexpr auto kStructCountKey = "structCount";
constexpr auto kStructsKey = "structs";
constexpr auto kTagsKey = "tags";
constexpr auto kTargetAnchorKey = "targetAnchor";
constexpr auto kTargetKey = "target";
constexpr auto kTargetLocationKey = "targetLocation";
constexpr auto kTargetPageKey = "targetPage";
constexpr auto kTargetTypeKey = "targetType";
constexpr auto kTemplateKindKey = "templateKind";
constexpr auto kTemplateParametersKey = "templateParameters";
constexpr auto kOwnerTemplateParametersKey = "ownerTemplateParameters";
constexpr auto kTextKey = "text";
constexpr auto kTitleFromHeadingKey = "titleFromHeading";
constexpr auto kTitleKey = "title";
constexpr auto kTotalEntitiesKey = "totalEntities";
constexpr auto kTrimLeftKey = "trimLeft";
constexpr auto kTypeAliasCountKey = "typeAliasCount";
constexpr auto kTypeAliasesKey = "typeAliases";
constexpr auto kTypeDeclarationsKey = "typeDeclarations";
constexpr auto kTypeKey = "type";
constexpr auto kUnderlyingTypeKey = "underlyingType";
constexpr auto kUndocumentedEntitiesKey = "undocumentedEntities";
constexpr auto kUnionCountKey = "unionCount";
constexpr auto kUnionsKey = "unions";
constexpr auto kUrlKey = "url";
constexpr auto kVariableCountKey = "variableCount";
constexpr auto kVariablesKey = "variables";
constexpr auto kWidthKey = "width";

// Fixed values emitted by the schema.
constexpr auto kEmptyString = "";

constexpr auto kCopyBriefValue = "copybrief";
constexpr auto kCopyDetailsValue = "copydetails";
constexpr auto kCopyDocValue = "copydoc";

template <class Value, class T>
void
setOptional(Value& out, std::string const& key, std::optional<T> const& item)
{
    if (item.has_value()) {
        out[key] = *item;
    } else if constexpr (std::same_as<Value, JsonValue>) {
        out[key] = nullptr;
    }
}

template <class Value>
void
write(Value& out, SourcePosition const& position)
{
    out = {{kByteKey, position.byte}, {kLineKey, position.line}, {kColumnKey, position.column}};
}

template <class Value>
void
write(Value& out, SourceRange const& range)
{
    out = {{kStartKey, range.start}, {kEndKey, range.end}};
    if (!range.file.empty())
        out[kFileKey] = range.file.string();
}

template <class Value>
void
write(Value& out, CompileTimeConstruct const& construct)
{
    out = {
        {kKindKey, construct.kind},
        {kSourceKey, construct.source},
        {kOperandKey, construct.operand},
        {kBindingKey, construct.binding},
        {kFormKey, construct.form},
        {kReceiverKey, construct.receiver},
        {kCollectionKey, construct.collection},
        {kCollectionTargetKey, construct.collectionTarget},
        {kBodyCallsKey, construct.bodyCalls},
        {kLocationKey, construct.location},
    };
}

template <class Value>
void
write(Value& out, Example const& example)
{
    out = example.value_of();
}

template <class Value>
static Value
serializeImages(std::vector<AuthoredImage> const& images)
{
    auto result = Value::array();
    for (auto const& image : images) {
        auto entry = result.emplaceBack(Value{{kUrlKey, image.url}, {kLocationKey, image.location}});
        if (!image.format.empty()) {
            entry[kFormatKey] = image.format;
            entry[kCaptionKey] = image.caption;
            entry[kWidthKey] = image.width;
            entry[kHeightKey] = image.height;
        }

        if (image.offset.has_value()) {
            entry[kOffsetKey] = *image.offset;
            entry[kLengthKey] = image.length;
        }

        if (image.diagnostic.has_value())
            entry[kDiagnosticKey] = *image.diagnostic;
    }

    return result;
}

template <class Value>
void
write(Value& out, Document const& authored)
{
    // Readers see the text after copy directives are applied; flags about the comment itself stay authored.
    auto const& doc = authored.resolvedCopy ? *authored.resolvedCopy : authored;
    out[kInheritedFromMemberGroupKey] = authored.inheritedFromMemberGroup;
    out[kIsInternalKey] = authored.isInternal;
    if (!authored.duplicateLocations.empty())
        out[kDuplicateLocationsKey] = authored.duplicateLocations;

    if (!doc.images.empty())
        out[kImagesKey] = serializeImages<Value>(doc.images);

    if (!doc.includedCode.empty()) {
        auto includes = out[kIncludedCodeKey] = Value::array();
        for (auto const& include : doc.includedCode) {
            auto entry = includes.emplaceBack(
                Value{
                    {kFileKey, include.file},
                    {kLocationKey, include.location},
                    {kLineNumbersKey, include.lineNumbers},
                    {kTrimLeftKey, include.trimLeft},
                }
            );
            setOptional(entry, kBlockKey, include.block);
            setOptional(entry, kTargetLocationKey, include.targetLocation);
            setOptional(entry, kCodeKey, include.code);
            setOptional(entry, kDiagnosticKey, include.diagnostic);
            if (include.offset.has_value()) {
                entry[kOffsetKey] = *include.offset;
                entry[kLengthKey] = include.length;
            }
        }
    }

    setOptional(out, kLocationKey, doc.location);
    setOptional(out, kBriefLocationKey, doc.locations.brief);
    setOptional(out, kDescriptionLocationKey, doc.locations.description);
    out[kExampleLocationsKey] = doc.locations.examples;
    out[kCodeBlocksKey] = Value::array();
    for (auto const& block : doc.codeBlocks) {
        out[kCodeBlocksKey]
            .pushBack({{kCodeKey, block.code}, {kLanguageKey, block.language}, {kLocationKey, block.location}});
    }

    setOptional(out, kBriefKey, doc.brief);
    setOptional(out, kDescriptionKey, doc.description);
    for (auto const& [key, entries] : {
             std::pair{kBriefAnchorsKey, &doc.briefAnchors},
             std::pair{kDescriptionAnchorsKey, &doc.descriptionAnchors},
         }) {
        auto output = out[key] = Value::array();
        for (auto const& anchor : *entries) {
            output.pushBack({
                {kIdKey, anchor.id},
                {kTitleKey, anchor.title},
                {kLevelKey, anchor.level},
                {kLocationKey, anchor.location},
                {kOffsetKey, anchor.offset},
                {kLengthKey, anchor.length},
                {kHasUniqueIdKey, !anchor.diagnostic.has_value()},
            });
        }
    }

    auto const serializeReferences = [](std::vector<DocumentationReference> const& references) {
        auto result = Value::array();
        for (auto const& reference : references) {
            Value item{
                {kTargetKey, reference.target},
                {kLabelKey, reference.label},
                {kLocationKey, reference.location},
                {kOffsetKey, reference.offset},
                {kLengthKey, reference.length},
            };
            setOptional(item, kTargetLocationKey, reference.targetLocation);
            setOptional(item, kTargetPageKey, reference.targetPage);
            setOptional(item, kTargetAnchorKey, reference.targetAnchor);
            if (reference.hasExplicitLabel)
                item[kHasExplicitLabelKey] = true;

            if (reference.isSubpage)
                item[kIsSubpageKey] = true;

            if (reference.isCode)
                item[kIsCodeKey] = true;

            if (reference.isBold)
                item[kIsBoldKey] = true;

            if (reference.isEmphasis)
                item[kIsEmphasisKey] = true;

            setOptional(item, kDiagnosticKey, reference.diagnostic);
            result.pushBack(std::move(item));
        }

        return result;
    };
    out[kParametersKey] = Value::array();
    for (auto const& [paramName, paramDesc] : doc.params) {
        auto parameter = out[kParametersKey].emplaceBack(Value{{kNameKey, paramName}, {kDescriptionKey, paramDesc}});
        if (auto const references = doc.paramReferences.find(paramName); references != doc.paramReferences.end())
            parameter[kReferencesKey] = serializeReferences(references->second);

        if (auto const location = doc.locations.params.find(paramName); location != doc.locations.params.end())
            parameter[kLocationKey] = location->second;

        if (auto const direction = doc.parameterDirections.find(paramName);
            direction != doc.parameterDirections.end()) {
            parameter[kDirectionKey] = direction->second;
        } else {
            parameter[kDirectionKey] = kEmptyString;
        }
    }

    out[kTagsKey] = Value::array();
    for (auto const [index, tag] : std::views::enumerate(doc.tags)) {
        auto entry = out[kTagsKey].emplaceBack(
            Value{
                {kKindKey, tag.kind},
                {kNameKey, tag.name},
                {kDescriptionKey, tag.description},
                {kLocationKey, tag.location},
            }
        );
        if (index < doc.tagReferences.size())
            entry[kReferencesKey] = serializeReferences(doc.tagReferences[index]);
    }

    out[kBriefReferencesKey] = serializeReferences(doc.briefReferences);
    out[kDescriptionReferencesKey] = serializeReferences(doc.descriptionReferences);
    out[kSeeAlsoKey] = serializeReferences(doc.seeAlso);
    if (!authored.copyDirectives.empty()) {
        auto copies = out[kCopyDirectivesKey] = Value::array();
        for (auto const& copy : authored.copyDirectives) {
            std::string_view kind = kCopyDetailsValue;
            if (copy.kind == DocumentationCopyKind::All) {
                kind = kCopyDocValue;
            } else if (copy.kind == DocumentationCopyKind::Brief) {
                kind = kCopyBriefValue;
            }

            auto entry = copies.emplaceBack(
                Value{
                    {kKindKey, kind},
                    {kTargetKey, copy.target},
                    {kLocationKey, copy.location},
                }
            );
            setOptional(entry, kTargetLocationKey, copy.targetLocation);
            setOptional(entry, kDiagnosticKey, copy.diagnostic);
        }
    }

    out[kTemplateParametersKey] = Value::array();
    for (auto const& [paramName, paramDesc] : doc.templateParams) {
        auto parameter =
            out[kTemplateParametersKey].emplaceBack(Value{{kNameKey, paramName}, {kDescriptionKey, paramDesc}});
        if (auto const references = doc.templateParamReferences.find(paramName);
            references != doc.templateParamReferences.end())
            parameter[kReferencesKey] = serializeReferences(references->second);

        if (auto const location = doc.locations.templateParams.find(paramName);
            location != doc.locations.templateParams.end())
            parameter[kLocationKey] = location->second;
    }

    out[kExamplesKey] = Value::array();
    for (auto const& example : doc.examples)
        out[kExamplesKey].pushBack(example);
}

template <class Value>
void
write(Value& out, TemplateParameter const& param)
{
    out[kNameKey] = param.name;
    out[kKindKey] = param.kind;
    out[kTypeKey] = param.type;
    out[kQualifierKey] = param.qualifier;
    out[kDefaultValueKey] = param.defaultValue;
    out[kIsPackKey] = param.isPack;
    out[kTemplateParametersKey] = param.templateParams;
}

template <class Value>
void
write(Value& out, Namespace const& ns)
{
    out[kNameKey] = ns.name;
    out[kLocationsKey] = ns.locations;
    out[kHasDocumentationKey] = ns.doc.has_value();
    setOptional(out, kDocumentationKey, ns.doc);
}

template <class Value>
static void
serializeRecord(Value& out, RecordDetails const& record)
{
    out[kEnclosingRecordKey] = record.enclosingRecord;
    out[kTemplateKindKey] = record.templateKind;
    out[kRequiresClausesKey] = record.requiresClauses;
    out[kAccessKey] = record.access;
    out[kIsAbstractKey] = record.isAbstract;
    out[kDerivedRecordsKey] = record.derivedRecords;
    out[kBasesKey] = Value::array();
    for (auto const& base : record.bases) {
        out[kBasesKey].pushBack({
            {kLocationKey, base.location},
            {kTypeKey, base.type},
            {kAccessKey, base.access},
            {kIsVirtualKey, base.isVirtual},
            {kQualifiedNameKey, base.qualifiedName},
        });
    }

    out[kFriendsKey] = Value::array();
    for (auto const& relationship : record.friends) {
        Value entry = {
            {kLocationKey, relationship.location},
            {kDeclarationKey, relationship.declaration},
        };
        entry[kSignatureKey] = relationship.signature.empty() ? relationship.declaration : relationship.signature;
        entry[kHasDocumentationKey] = relationship.doc.has_value();
        setOptional(entry, kDocumentationKey, relationship.doc);
        out[kFriendsKey].pushBack(std::move(entry));
    }
}

template <class Value>
void
write(Value& out, Class const& cls)
{
    serializeRecord(out, cls.record);
    out[kNameKey] = cls.name;
    out[kLocationsKey] = cls.locations;
    out[kHasDocumentationKey] = cls.doc.has_value();
    out[kTemplateParametersKey] = cls.templateParams;
    setOptional(out, kDocumentationKey, cls.doc);
}

template <class Value>
void
write(Value& out, Struct const& st)
{
    serializeRecord(out, st.record);
    out[kNameKey] = st.name;
    out[kLocationsKey] = st.locations;
    out[kHasDocumentationKey] = st.doc.has_value();
    out[kTemplateParametersKey] = st.templateParams;
    setOptional(out, kDocumentationKey, st.doc);
}

template <class Value>
void
write(Value& out, Union const& un)
{
    serializeRecord(out, un.record);
    out[kNameKey] = un.name;
    out[kIsAnonymousKey] = un.name.empty();
    out[kHasDocumentationKey] = un.doc.has_value();
    out[kTemplateParametersKey] = un.templateParams;
    out[kLocationsKey] = un.locations;
    setOptional(out, kDocumentationKey, un.doc);
}

template <class Value>
void
write(Value& out, Concept const& definition)
{
    out[kNameKey] = definition.name;
    out[kLocationsKey] = definition.locations;
    out[kTemplateParametersKey] = definition.templateParams;
    out[kHasDocumentationKey] = definition.doc.has_value();
    out[kConstraintKey] = definition.constraint;
    out[kConstraintLocationKey] = definition.constraintLocation;
    setOptional(out, kDocumentationKey, definition.doc);
}

template <class Value>
void
write(Value& out, Enumerator const& enumerator)
{
    out[kNameKey] = enumerator.name;
    out[kLocationsKey] = enumerator.locations;
    out[kInitializerKey] = enumerator.initializer;
    out[kHasDocumentationKey] = enumerator.doc.has_value();
    setOptional(out, kDocumentationKey, enumerator.doc);
}

template <class Value>
void
write(Value& out, Enum const& definition)
{
    out[kNameKey] = definition.name;
    out[kLocationsKey] = definition.locations;
    out[kUnderlyingTypeKey] = definition.underlyingType;
    out[kIsScopedKey] = definition.isScoped;
    out[kAccessKey] = definition.access;
    out[kEnumeratorsKey] = definition.enumerators;
    out[kHasDocumentationKey] = definition.doc.has_value();
    setOptional(out, kDocumentationKey, definition.doc);
}

template <class Value>
void
write(Value& out, TypeAlias const& alias)
{
    out[kNameKey] = alias.name;
    out[kLocationsKey] = alias.locations;
    out[kTemplateParametersKey] = alias.templateParams;
    out[kTargetTypeKey] = alias.targetType;
    out[kIsTypedefKey] = alias.isTypedef;
    out[kAccessKey] = alias.access;
    out[kHasDocumentationKey] = alias.doc.has_value();
    setOptional(out, kDocumentationKey, alias.doc);
}

template <class Value>
void
write(Value& out, Variable const& variable)
{
    out[kNameKey] = variable.name;
    out[kLocationsKey] = variable.locations;
    out[kClassNameKey] = variable.className;
    out[kTypeKey] = variable.type;
    out[kTemplateParametersKey] = variable.templateParams;
    out[kInitializerKey] = variable.initializer;
    out[kBitWidthKey] = variable.bitWidth;
    out[kAccessKey] = variable.access;
    out[kIsStaticKey] = variable.isStatic;
    out[kIsConstexprKey] = variable.isConstexpr;
    setOptional(out, kAnonymousUnionKey, variable.anonymousUnion);
    out[kHasDocumentationKey] = variable.doc.has_value();
    setOptional(out, kDocumentationKey, variable.doc);
}

template <class Value>
void
write(Value& out, IncludeDirective const& include)
{
    out[kLocationKey] = include.location;
    out[kPathKey] = include.path;
    out[kIsSystemKey] = include.isSystem;
    setOptional(out, kResolvedKey, include.resolved);
}

template <class Value>
void
write(Value& out, FileInfo const& file)
{
    out[kNameKey] = file.name;
    out[kLocationsKey] = file.locations;
    out[kIncludesKey] = file.includes;
    out[kHasDocumentationKey] = file.doc.has_value();
    setOptional(out, kDocumentationKey, file.doc);
}

template <class Value>
void
write(Value& out, Macro const& macro)
{
    out[kNameKey] = macro.name;
    out[kLocationsKey] = macro.locations;
    out[kParametersKey] = macro.parameters;
    out[kReplacementKey] = macro.replacement;
    out[kIsFunctionLikeKey] = macro.isFunctionLike;
    out[kHasDocumentationKey] = macro.doc.has_value();
    setOptional(out, kDocumentationKey, macro.doc);
}

template <class Value>
void
write(Value& out, ModuleImport const& import)
{
    out[kNameKey] = import.name;
    out[kLocationKey] = import.location;
    out[kPartitionKey] = import.partition;
    out[kHeaderKey] = import.header;
    out[kIsExportedKey] = import.isExported;
}

template <class Value>
void
write(Value& out, ModuleUnit const& unit)
{
    out[kNameKey] = unit.name;
    out[kLocationsKey] = unit.locations;
    out[kPartitionKey] = unit.partition;
    out[kIsInterfaceKey] = unit.isInterface;
    out[kImportsKey] = unit.imports;
    out[kExportsKey] = Value::array();
    for (auto const& declaration : unit.exports) {
        out[kExportsKey].pushBack({{kLocationKey, declaration.location}, {kDeclarationKey, declaration.declaration}});
    }

    setOptional(out, kGlobalFragmentKey, unit.globalFragment);
    setOptional(out, kPrivateFragmentKey, unit.privateFragment);
    out[kHasDocumentationKey] = unit.doc.has_value();
    setOptional(out, kDocumentationKey, unit.doc);
}

template <class Value>
void
write(Value& out, Comment const& comment)
{
    out[kLocationKey] = comment.location;
    out[kTextKey] = comment.text;
    out[kIsAssignedKey] = comment.is_assigned;
    setOptional(out, kOwnerLocationKey, comment.ownerLocation);
    setOptional(out, kAttachmentDiagnosticKey, comment.attachmentDiagnostic);
    if (comment.explicitDocumentation.has_value()) {
        auto const& target = *comment.explicitDocumentation;
        out[kDocumentationSelectorKey] = target.target;
        if (target.kind == DocumentationTarget::Concept) {
            out[kConceptTargetKey] = target.target;
        } else if (target.kind == DocumentationTarget::File) {
            out[kFileTargetKey] = target.target;
        }
    }
}

template <class Value>
void
write(Value& out, Parameter const& param)
{
    out[kNameKey] = param.name;
    out[kTypeKey] = param.type;
    out[kDefaultValueKey] = param.defaultValue;
}

template <class Value>
static void
serializeCallableQualifiers(Value& out, CallableQualifiers const& qualifiers)
{
    out[kIsVolatileKey] = qualifiers.isVolatile;
    out[kRefQualifierKey] = qualifiers.refQualifier;
    out[kExceptionSpecificationKey] = qualifiers.exceptionSpecification;
    out[kRequiresClausesKey] = qualifiers.requiresClauses;
    out[kAttributesKey] = qualifiers.attributes;
    out[kExplicitSpecifierKey] = qualifiers.explicitSpecifier;
    out[kIsDefaultedKey] = qualifiers.isDefaulted;
    out[kIsDeletedKey] = qualifiers.isDeleted;
    out[kIsConstexprKey] = qualifiers.isConstexpr;
    out[kIsConstevalKey] = qualifiers.isConsteval;
    out[kIsVariadicKey] = qualifiers.isVariadic;
    out[kIsConversionKey] = qualifiers.isConversion;
    out[kIsTemplateKey] = qualifiers.isTemplate;
    out[kTemplateKindKey] = qualifiers.templateKind;
    out[kIsDeductionGuideKey] = qualifiers.isDeductionGuide;
    out[kIsCoroutineKey] = qualifiers.isCoroutine;
}

template <class Value>
void
write(Value& out, CallReference const& call)
{
    out = {
        {kNameKey, call.name},
        {kReceiverTypeKey, call.receiverType},
        {kArgumentCountKey, call.argumentCount},
        {kArgumentTypesKey, call.argumentTypes},
        {kConstructorKey, call.constructor},
    };
}

template <class Value>
void
write(Value& out, MemberFunction const& func)
{
    serializeCallableQualifiers(out, func.qualifiers);
    out[kIdentityKey] = callable_identity::identityKey(func);
    out[kWrittenNamesKey] = func.writtenNames;
    out[kSpecializationOfKey] = func.specializationOf;
    setOptional(out, kMemberGroupLocationKey, func.memberGroupLocation);
    out[kNameKey] = func.name;
    out[kClassNameKey] = func.className;
    out[kAccessKey] = func.access;
    out[kReturnTypeKey] = func.returnType;
    out[kParametersKey] = func.parameters;
    out[kCallsKey] = func.calls;
    out[kLocationsKey] = func.locations;
    out[kHasDocumentationKey] = func.doc.has_value();

    out[kIsStaticKey] = func.isStatic;
    out[kIsVirtualKey] = func.isVirtual;
    out[kIsConstKey] = func.isConst;
    out[kIsOverrideKey] = func.isOverride;
    out[kIsPureVirtualKey] = func.isPureVirtual;
    out[kIsConstructorKey] = func.isConstructor;
    out[kIsDestructorKey] = func.isDestructor;
    out[kTemplateParametersKey] = func.templateParams;
    out[kOwnerTemplateParametersKey] = func.ownerTemplateParams;

    setOptional(out, kDocumentationKey, func.doc);
}

template <class Value>
void
write(Value& out, Function const& func)
{
    serializeCallableQualifiers(out, func.qualifiers);
    out[kIdentityKey] = callable_identity::identityKey(func);
    out[kWrittenNamesKey] = func.writtenNames;
    out[kSpecializationOfKey] = func.specializationOf;
    setOptional(out, kMemberGroupLocationKey, func.memberGroupLocation);
    out[kNameKey] = func.name;
    out[kQualifiedOwnerKey] = func.qualifiedOwner;
    out[kDeclaringRecordKey] = func.declaringRecord;
    out[kIsConstKey] = func.isConst;
    out[kReturnTypeKey] = func.returnType;
    out[kParametersKey] = func.parameters;
    out[kCallsKey] = func.calls;
    out[kLocationsKey] = func.locations;
    out[kHasDocumentationKey] = func.doc.has_value();
    out[kTemplateParametersKey] = func.templateParams;
    out[kOwnerTemplateParametersKey] = func.ownerTemplateParams;

    setOptional(out, kDocumentationKey, func.doc);
}

template <class Value>
void
write(Value& out, Context const& ctx)
{
    out[kNamespacesKey] = ctx.namespaces;
    out[kClassesKey] = ctx.classes;
    out[kStructsKey] = ctx.structs;
    out[kUnionsKey] = ctx.unions;
    out[kConceptsKey] = ctx.concepts;
    out[kEnumsKey] = ctx.enums;
    out[kTypeAliasesKey] = ctx.typeAliases;
    out[kVariablesKey] = ctx.variables;
    out[kFilesKey] = ctx.files;
    out[kMacrosKey] = ctx.macros;
    out[kModulesKey] = ctx.modules;
    out[kImportsKey] = ctx.imports;
    out[kCompileTimeConstructsKey] = ctx.compileTimeConstructs;
    out[kFunctionsKey] = ctx.functions;
    out[kMemberFunctionsKey] = ctx.memberFunctions;
    out[kCommentsKey] = ctx.comments;
    out[kDocumentationDiagnosticsKey] = Value::array();
    auto pages = out[kPagesKey] = Value::array();
    auto markdownPages = out[kMarkdownPagePathsKey] = Value::object();
    for (auto const& page : ctx.pages) {
        auto entry = pages.emplaceBack(
            Value{
                {kIdKey, page.id},
                {kTitleKey, page.title},
                {kIsMainPageKey, page.isMainPage},
                {kLocationKey, page.location},
                {kDocumentationKey, page.doc},
                {kHasUniqueIdKey, !page.diagnostic.has_value()},
                {kIsMarkdownKey, page.isMarkdown},
                {kTitleFromHeadingKey, page.titleFromHeading},
            }
        );
        if (page.isMarkdown && !page.diagnostic.has_value())
            markdownPages[page.location.file.lexically_normal().generic_string()] = page.id;

        setOptional(entry, kParentPageKey, page.parentPage);
        if (!page.images.empty())
            entry[kImagesKey] = serializeImages<Value>(page.images);

        auto anchors = entry[kAnchorsKey] = Value::array();
        for (auto const& anchor : page.anchors) {
            anchors.pushBack({
                {kIdKey, anchor.id},
                {kTitleKey, anchor.title},
                {kLevelKey, anchor.level},
                {kLocationKey, anchor.location},
                {kOffsetKey, anchor.offset},
                {kLengthKey, anchor.length},
                {kHasUniqueIdKey, !anchor.diagnostic.has_value()},
            });
            if (anchor.diagnostic.has_value()) {
                out[kDocumentationDiagnosticsKey].pushBack({
                    {kMessageKey, *anchor.diagnostic},
                    {kLocationKey, anchor.location},
                });
            }
        }

        if (page.diagnostic.has_value()) {
            out[kDocumentationDiagnosticsKey].pushBack({
                {kMessageKey, page.diagnostic.value_or(kEmptyString)},
                {kLocationKey, page.location},
            });
        }
    }

    for (auto const& comment : ctx.comments) {
        if (comment.attachmentDiagnostic.has_value()) {
            out[kDocumentationDiagnosticsKey].pushBack({
                {kMessageKey, *comment.attachmentDiagnostic},
                {kLocationKey, comment.location},
            });
        }
    }

    visitDocumentation(ctx, [&](Document const& doc, std::string_view) {
        if (doc.inheritedFromMemberGroup)
            return;

        for (auto const& duplicate : doc.duplicateLocations) {
            auto const message = doc.location.has_value()
                ? std::format(
                      kDuplicateDocumentationFormat, doc.location->file.generic_string(), doc.location->start.line
                  )
                : std::string(kDuplicateDocumentation);
            out[kDocumentationDiagnosticsKey].pushBack({
                {kMessageKey, message},
                {kLocationKey, duplicate},
            });
        }

        for (auto const& image : doc.images) {
            if (image.diagnostic.has_value()) {
                out[kDocumentationDiagnosticsKey].pushBack({
                    {kMessageKey, *image.diagnostic},
                    {kLocationKey, image.location},
                });
            }
        }

        for (auto const& include : doc.includedCode) {
            if (include.diagnostic.has_value()) {
                out[kDocumentationDiagnosticsKey].pushBack({
                    {kMessageKey, *include.diagnostic},
                    {kLocationKey, include.location},
                });
            }
        }

        for (auto const& copy : doc.copyDirectives) {
            if (copy.diagnostic.has_value()) {
                out[kDocumentationDiagnosticsKey].pushBack({
                    {kMessageKey, *copy.diagnostic},
                    {kLocationKey, copy.location},
                });
            }
        }

        for (auto const* references : {&doc.briefReferences, &doc.descriptionReferences, &doc.seeAlso}) {
            for (auto const& reference : *references) {
                if (reference.diagnostic.has_value()) {
                    out[kDocumentationDiagnosticsKey].pushBack({
                        {kMessageKey, *reference.diagnostic},
                        {kLocationKey, reference.location},
                    });
                }
            }
        }

        for (auto const* entries : {&doc.briefAnchors, &doc.descriptionAnchors}) {
            for (auto const& anchor : *entries) {
                if (anchor.diagnostic.has_value()) {
                    out[kDocumentationDiagnosticsKey]
                        .pushBack({{kMessageKey, *anchor.diagnostic}, {kLocationKey, anchor.location}});
                }
            }
        }
    });

    auto typeDeclarations = out[kTypeDeclarationsKey];
    typeDeclarations = ctx.namedTypes;
    auto const indexDeclarations = [&](auto const& records) {
        for (auto const& record : records) {
            if (!record.name.empty() && !record.locations.empty() && !typeDeclarations.contains(record.name))
                typeDeclarations[record.name] = record.locations.front();
        }
    };
    indexDeclarations(ctx.classes);
    indexDeclarations(ctx.structs);
    indexDeclarations(ctx.unions);
    indexDeclarations(ctx.concepts);
    indexDeclarations(ctx.enums);
    indexDeclarations(ctx.typeAliases);

    auto totalEntities = 0uz;
    auto documentedEntities = 0uz;
    auto statistics = out[serialization::keys::kStatistics];
    auto const countEntities = [&](auto const& entities, std::string_view count, std::string_view documentedCount) {
        auto const documented = rg::count_if(entities, [](auto const& entity) { return entity.doc.has_value(); });
        totalEntities += entities.size();
        documentedEntities += documented;
        statistics[count] = entities.size();
        statistics[documentedCount] = documented;
    };

    countEntities(ctx.namespaces, kNamespaceCountKey, kDocumentedNamespaceCountKey);
    countEntities(ctx.classes, kClassCountKey, kDocumentedClassCountKey);
    countEntities(ctx.structs, kStructCountKey, kDocumentedStructCountKey);
    countEntities(ctx.unions, kUnionCountKey, kDocumentedUnionCountKey);
    countEntities(ctx.concepts, kConceptCountKey, kDocumentedConceptCountKey);
    countEntities(ctx.enums, kEnumCountKey, kDocumentedEnumCountKey);
    countEntities(ctx.typeAliases, kTypeAliasCountKey, kDocumentedTypeAliasCountKey);
    countEntities(ctx.variables, kVariableCountKey, kDocumentedVariableCountKey);
    countEntities(ctx.files, kFileCountKey, kDocumentedFileCountKey);
    countEntities(ctx.macros, kMacroCountKey, kDocumentedMacroCountKey);
    countEntities(ctx.modules, kModuleCountKey, kDocumentedModuleCountKey);
    countEntities(ctx.functions, kFunctionCountKey, kDocumentedFunctionCountKey);
    countEntities(ctx.memberFunctions, kMemberFunctionCountKey, kDocumentedMemberFunctionCountKey);

    auto enumeratorCount = 0uz;
    auto documentedEnumerators = 0uz;
    for (auto const& definition : ctx.enums) {
        enumeratorCount += definition.enumerators.size();
        documentedEnumerators +=
            rg::count_if(definition.enumerators, [](auto const& entry) { return entry.doc.has_value(); });
    }

    totalEntities += enumeratorCount;
    documentedEntities += documentedEnumerators;
    statistics[kEnumeratorCountKey] = enumeratorCount;
    statistics[kDocumentedEnumeratorCountKey] = documentedEnumerators;
    statistics[kTotalEntitiesKey] = totalEntities;
    statistics[kDocumentedEntitiesKey] = documentedEntities;
    statistics[kUndocumentedEntitiesKey] = totalEntities - documentedEntities;
    statistics[serialization::keys::kCoverage] =
        totalEntities > 0 ? (static_cast<double>(documentedEntities) / totalEntities) * 100.0 : 0.0;
}

}  // namespace vibe::serialization::detail
