#pragma once

#include "core/string_view_type.hpp"

#include <strong_type/convertible_to.hpp>
#include <strong_type/equality.hpp>
#include <strong_type/equality_with.hpp>
#include <strong_type/implicitly_convertible_to.hpp>
#include <strong_type/type.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/**
 * @brief Core types and interfaces for Vibe.
 *
 * Defines the documentation model and strongly typed values used throughout parsing, rendering, and report generation.
 */
namespace vibe {

/**
 * @brief A C++ code example from a documentation code block.
 */
using Example = strong::type<std::string, struct example_t, strong::equality, strong::convertible_to<std::string>>;

/**
 * @brief A position in a source file, with a 0-based byte offset and 1-based line and column.
 */
struct SourcePosition {
    /**
     * @brief The 0-based byte offset.
     */
    std::size_t byte{};

    /**
     * @brief The 1-based line number.
     */
    std::size_t line{1};

    /**
     * @brief The 1-based column, counted in bytes.
     */
    std::size_t column{1};
};

/**
 * @brief A half-open range of source text within a file.
 *
 * @code{.cpp}
 * // vibe: compile
 * vibe::SourceRange range{
 *     .file = "widget.hpp",
 *     .start = {.byte = 0, .line = 1, .column = 1},
 *     .end = {.byte = 6, .line = 1, .column = 7},
 * };
 * [[maybe_unused]] auto byteLength = range.end.byte - range.start.byte;
 * @endcode
 */
struct SourceRange {
    /**
     * @brief The file containing the range, or empty for in-memory sources.
     */
    std::filesystem::path file;

    /**
     * @brief The first position in the range.
     */
    SourcePosition start;

    /**
     * @brief The position just past the end of the range.
     */
    SourcePosition end;
};

/**
 * @brief Reflection, splicing, or expansion syntax written in a source file.
 */
struct CompileTimeConstruct {
    /**
     * @brief `reflection`, `splice`, or `expansion`.
     */
    std::string kind;

    /**
     * @brief The construct exactly as written, without evaluating it.
     */
    std::string source;

    /**
     * @brief Reflected or spliced expression, or the expansion input, as written.
     */
    std::string operand;

    /**
     * @brief The expansion loop binding, when it has a simple declarator.
     */
    std::string binding;

    /**
     * @brief `type` or `expression` for a splice; empty otherwise.
     */
    std::string form;

    /**
     * @brief Expression whose member is selected by an expression splice, if any.
     */
    std::string receiver;

    /**
     * @brief Recognized reflection query expanded by a statement, if any.
     */
    std::string collection;

    /**
     * @brief Directly reflected target of that query, if present.
     */
    std::string collectionTarget;

    /**
     * @brief Calls written inside an expansion body, without an instantiation count.
     */
    std::vector<std::string> bodyCalls;

    /**
     * @brief The range of the construct.
     */
    SourceRange location;
};

/**
 * @brief A code or verbatim block in a documentation comment, including its source range.
 */
struct DocumentationCodeBlock {
    /**
     * @brief Language assumed for code blocks that do not declare one.
     */
    static constexpr auto kCppLanguage = "cpp";

    /**
     * @brief The code inside the fenced block.
     */
    std::string code;

    /**
     * @brief The language used to highlight the block, or `text` for verbatim content.
     */
    std::string language = kCppLanguage;

    /**
     * @brief The block range in the source file.
     */
    SourceRange location;
};

/**
 * @brief Where the parts of a parsed document appear in the host source file.
 */
struct DocumentLocations {
    /**
     * @brief The range of the brief description.
     */
    std::optional<SourceRange> brief;

    /**
     * @brief The range of the detailed description.
     */
    std::optional<SourceRange> description;

    /**
     * @brief The range of each `@param` command, keyed by parameter name.
     */
    std::unordered_map<std::string, SourceRange> params;

    /**
     * @brief The range of each `@tparam` command, keyed by parameter name.
     */
    std::unordered_map<std::string, SourceRange> templateParams;

    /**
     * @brief The range of each C++ code block, in document order.
     */
    std::vector<SourceRange> examples;
};

/**
 * @brief A documentation command with a subject and text, such as `@throws Error when ...`.
 */
struct DocumentationTag {
    /**
     * @brief The command name without its prefix, such as `return`, `throws`, or `pre`.
     */
    std::string kind;

    /**
     * @brief The command subject, such as an exception type or a returned value, or empty.
     */
    std::string name;

    /**
     * @brief The text following the subject.
     */
    std::string description;

    /**
     * @brief The range of the command in the host file.
     */
    SourceRange location;
};

/**
 * @brief A link or inline markup span in documentation text, such as `@ref target` or `@c code`.
 */
struct DocumentationReference {
    /**
     * @brief The referenced name, page, anchor, or file, as written.
     */
    std::string target;

    /**
     * @brief The text to display for the link.
     */
    std::string label;

    /**
     * @brief The range of the reference in the host file.
     */
    SourceRange location;

    /**
     * @brief Where the resolved target is declared, if resolution succeeded.
     */
    std::optional<SourceRange> targetLocation;

    /**
     * @brief Why the reference could not be resolved, if it failed.
     */
    std::optional<std::string> diagnostic;

    /**
     * @brief The byte offset of the reference in the normalized documentation text.
     */
    std::size_t offset{};

    /**
     * @brief The length of the reference in the normalized documentation text.
     */
    std::size_t length{};

    /**
     * @brief The id of the authored page the reference resolves to, if any.
     */
    std::optional<std::string> targetPage;

    /**
     * @brief Whether the label was written explicitly rather than derived from the target.
     */
    bool hasExplicitLabel{};

    /**
     * @brief Whether the reference is a `@subpage`, which also makes the target a child page.
     */
    bool isSubpage{};

    /**
     * @brief Whether the span is `@c` or `@p` code markup rather than a link.
     */
    bool isCode{};

    /**
     * @brief Whether the span is `@b` bold markup rather than a link.
     */
    bool isBold{};

    /**
     * @brief Whether the span is `@a`, `@e`, or `@em` emphasis markup rather than a link.
     */
    bool isEmphasis{};

    /**
     * @brief The id of the authored anchor the reference resolves to, if any.
     */
    std::optional<std::string> targetAnchor;
};

/**
 * @brief Which parts of another entity's documentation a copy directive copies.
 */
enum class DocumentationCopyKind {
    /**
     * @brief The brief and detailed description, from `@copydoc`.
     */
    All,
    /**
     * @brief The brief description, from `@copybrief`.
     */
    Brief,
    /**
     * @brief The detailed description, from `@copydetails`.
     */
    Details,
};

/**
 * @brief A `@copydoc`, `@copybrief`, or `@copydetails` directive and its resolution.
 */
struct DocumentationCopy {
    /**
     * @brief Which parts of the target documentation to copy.
     */
    DocumentationCopyKind kind;

    /**
     * @brief The entity to copy from, as written.
     */
    std::string target;

    /**
     * @brief The range of the directive in the host file.
     */
    SourceRange location;

    /**
     * @brief Where the resolved target is declared, if resolution succeeded.
     */
    std::optional<SourceRange> targetLocation;

    /**
     * @brief Why the directive could not be resolved, if it failed.
     */
    std::optional<std::string> diagnostic;
};

/**
 * @brief An image requested with `@image`, with its placement in the documentation text.
 */
struct AuthoredImage {
    /**
     * @brief The image file name or URL, as written.
     */
    std::string url;

    /**
     * @brief The range of the command in the host file.
     */
    SourceRange location;

    /**
     * @brief The output format the image is for, such as `html`.
     */
    std::string format;

    /**
     * @brief The quoted caption, or empty.
     */
    std::string caption;

    /**
     * @brief The requested width, or empty.
     */
    std::string width;

    /**
     * @brief The requested height, or empty.
     */
    std::string height;

    /**
     * @brief The byte offset of the command in the page text, for commands in authored pages.
     */
    std::optional<std::size_t> offset;

    /**
     * @brief The length of the command in the page text.
     */
    std::size_t length{};

    /**
     * @brief Why the image could not be used, if it failed.
     */
    std::optional<std::string> diagnostic;
};

/**
 * @brief Source code requested with `@include`, `@snippet`, or their line-numbered variants.
 */
struct IncludedCode {
    /**
     * @brief The file to include, as written.
     */
    std::string file;

    /**
     * @brief The snippet marker name for `@snippet`, or empty for a whole-file include.
     */
    std::optional<std::string> block;

    /**
     * @brief Whether to show line numbers, as requested by `@includelineno` or `{lineno}`.
     */
    bool lineNumbers{};

    /**
     * @brief Whether to remove common leading indentation, as requested by `@snippet{trimleft}`.
     */
    bool trimLeft{};

    /**
     * @brief The range of the command in the host file.
     */
    SourceRange location;

    /**
     * @brief The range of the included code in its file, once resolved.
     */
    std::optional<SourceRange> targetLocation;

    /**
     * @brief The included code, once resolved.
     */
    std::optional<std::string> code;

    /**
     * @brief Why the code could not be included, if it failed.
     */
    std::optional<std::string> diagnostic;

    /**
     * @brief The byte offset of the command in the page text, for commands in authored pages.
     */
    std::optional<std::size_t> offset;

    /**
     * @brief The length of the command in the page text.
     */
    std::size_t length{};

    /**
     * @brief Whether the command was well-formed when parsed.
     * @internal Rendering checks it; a malformed command also has a `diagnostic`.
     */
    bool valid{true};
};

/**
 * @brief A heading in authored documentation, such as `@section` or a Markdown heading.
 */
struct AuthoredAnchor {
    /**
     * @brief The anchor id used in references.
     */
    std::string id;

    /**
     * @brief The heading text.
     */
    std::string title;

    /**
     * @brief The heading level, starting at 1 for `@section`.
     */
    unsigned level{};

    /**
     * @brief The range of the heading in the host file.
     */
    SourceRange location;

    /**
     * @brief The byte offset of the heading in the documentation text.
     */
    std::size_t offset{};

    /**
     * @brief The length of the heading in the documentation text.
     */
    std::size_t length{};

    /**
     * @brief Why the anchor is unusable, such as a duplicate id.
     */
    std::optional<std::string> diagnostic;
};

/**
 * @brief The parsed documentation of an entity, page, or explicit documentation block.
 * @ingroup vibe_cpp_api
 */
struct Document {
    /**
     * @brief The brief description.
     */
    std::optional<std::string> brief;

    /**
     * @brief The detailed description.
     */
    std::optional<std::string> description;

    /**
     * @brief Parameter descriptions keyed by parameter name.
     */
    std::unordered_map<std::string, std::string> params;

    /**
     * @brief Inline references in parameter descriptions, keyed by parameter name.
     */
    std::unordered_map<std::string, std::vector<DocumentationReference>> paramReferences;

    /**
     * @brief Template parameter descriptions keyed by parameter name.
     */
    std::unordered_map<std::string, std::string> templateParams;

    /**
     * @brief Inline references in template parameter descriptions.
     */
    std::unordered_map<std::string, std::vector<DocumentationReference>> templateParamReferences;

    /**
     * @brief C++ code examples, in document order.
     */
    std::vector<Example> examples;

    /**
     * @brief C++ code blocks from `@code` commands and Markdown fences.
     */
    std::vector<DocumentationCodeBlock> codeBlocks;

    /**
     * @brief The range of the comment in the host file.
     */
    std::optional<SourceRange> location;

    /**
     * @brief Where each part of the document appears.
     */
    DocumentLocations locations;

    /**
     * @brief Parameter directions such as `in`, `out`, or `in,out`, keyed by parameter name.
     */
    std::unordered_map<std::string, std::string> parameterDirections;

    /**
     * @brief Commands with a subject and text, such as `@return` and `@throws`.
     */
    std::vector<DocumentationTag> tags;

    /**
     * @brief Inline references in tag descriptions, in the order of tags.
     */
    std::vector<std::vector<DocumentationReference>> tagReferences;

    /**
     * @brief References and markup spans in the brief description.
     */
    std::vector<DocumentationReference> briefReferences;

    /**
     * @brief References and markup spans in the detailed description.
     */
    std::vector<DocumentationReference> descriptionReferences;

    /**
     * @brief References from the see-also commands.
     */
    std::vector<DocumentationReference> seeAlso;

    /**
     * @brief Headings in the brief description.
     */
    std::vector<AuthoredAnchor> briefAnchors;

    /**
     * @brief Headings in the detailed description.
     */
    std::vector<AuthoredAnchor> descriptionAnchors;

    /**
     * @brief Whether the document was shared from another member of the same group.
     */
    bool inheritedFromMemberGroup{};

    /**
     * @brief Whether the comment has an `@internal` section, marking the entity as an implementation detail.
     *
     * As in Doxygen, the text after `@internal` is left out of the brief and description.
     */
    bool isInternal{};

    /**
     * @brief Other comments that document the same entity and are not used, in file and source order.
     *
     * When several declarations of one entity are documented, a comment in a header wins over one in an
     * implementation file, then the earliest location. Each other comment produces a documentation diagnostic.
     */
    std::vector<SourceRange> duplicateLocations;

    /**
     * @brief Copy directives to apply from other entities.
     */
    std::vector<DocumentationCopy> copyDirectives;

    /**
     * @brief The document with its copy directives applied, once resolved.
     */
    std::shared_ptr<Document const> resolvedCopy;

    /**
     * @brief Images requested in the document.
     */
    std::vector<AuthoredImage> images;

    /**
     * @brief Code included in the document.
     */
    std::vector<IncludedCode> includedCode;
};

/**
 * @brief A standalone documentation page from `@page`, `@mainpage`, or a Markdown file.
 */
struct AuthoredPage {
    /**
     * @brief The page id used in references.
     */
    std::string id;

    /**
     * @brief The page title.
     */
    std::string title;

    /**
     * @brief Whether the page is the `@mainpage`.
     */
    bool isMainPage{};

    /**
     * @brief The enclosing namespace or record of the comment, used to resolve references.
     * @internal Only reference resolution reads it.
     */
    std::string scope;

    /**
     * @brief The range of the page source.
     */
    SourceRange location;

    /**
     * @brief The page content.
     */
    Document doc;

    /**
     * @brief Why the page is unusable, such as a duplicate id.
     */
    std::optional<std::string> diagnostic;

    /**
     * @brief Headings declared on the page.
     */
    std::vector<AuthoredAnchor> anchors;

    /**
     * @brief The id of the page that lists this page with `@subpage`, if any.
     */
    std::optional<std::string> parentPage;

    /**
     * @brief Whether the page comes from a Markdown file.
     */
    bool isMarkdown{};

    /**
     * @brief Whether the title was taken from the first Markdown heading.
     */
    bool titleFromHeading{};

    /**
     * @brief Images requested on the page.
     */
    std::vector<AuthoredImage> images;
};

/**
 * @brief A template parameter as written, including nested parameters of template template parameters.
 */
struct TemplateParameter {
    /**
     * @brief The parameter name, or empty if unnamed.
     */
    std::string name;

    /**
     * @brief The parameter kind: `type`, `non-type`, or `template`.
     */
    std::string kind;

    /**
     * @brief The declared type of a non-type parameter.
     */
    std::string type;

    /**
     * @brief The `typename` or `class` keyword of a type parameter.
     */
    std::string qualifier;

    /**
     * @brief The default argument, or empty.
     */
    std::string defaultValue;

    /**
     * @brief Whether the parameter is a pack.
     */
    bool isPack{};

    /**
     * @brief The parameters of a template template parameter.
     */
    std::vector<TemplateParameter> templateParams;
};

/**
 * @brief A namespace, merged across all of its definitions.
 */
struct Namespace {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name, such as `::outer::inner`.
     */
    std::string name;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief A base class as written in a record's base clause.
 */
struct BaseClass {
    /**
     * @brief The range of the base type in the base clause.
     */
    SourceRange location;

    /**
     * @brief The base type as written.
     */
    std::string type;

    /**
     * @brief The inheritance access: `public`, `protected`, or `private`.
     */
    std::string access;

    /**
     * @brief Whether the inheritance is virtual.
     */
    bool isVirtual{};

    /**
     * @brief The qualified name of the scanned base record, or empty if it is spelled the same or unresolved.
     */
    std::string qualifiedName;
};

/**
 * @brief A friend declaration in a record body.
 */
struct FriendDeclaration {
    /**
     * @brief The range of the declaration.
     */
    SourceRange location;

    /**
     * @brief The declaration as written, including any inline body.
     */
    std::string declaration;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;

    /**
     * @brief The declaration without an inline body.
     */
    std::string signature;
};

/**
 * @brief Properties shared by classes, structs, and unions.
 */
struct RecordDetails {
    /**
     * @brief The qualified name of the enclosing record, or empty for a namespace-scope record.
     */
    std::string enclosingRecord;

    /**
     * @brief The template form: empty, `primary`, `partial-specialization`, `explicit-specialization`,
     * `explicit-instantiation`, or `explicit-instantiation-declaration` for `extern template`.
     */
    std::string templateKind;

    /**
     * @brief Constraints on the record template declaration, as written.
     */
    std::vector<std::string> requiresClauses;

    /**
     * @brief The access of a nested record within its enclosing record, or empty.
     */
    std::string access;

    /**
     * @brief The direct base classes, in declaration order.
     */
    std::vector<BaseClass> bases;

    /**
     * @brief The qualified names of scanned records that derive directly from this record.
     */
    std::vector<std::string> derivedRecords;

    /**
     * @brief The friend declarations in the record body.
     */
    std::vector<FriendDeclaration> friends;

    /**
     * @brief Whether the record has pure virtual functions that are not overridden.
     */
    bool isAbstract{};
};

/**
 * @brief A class declared with the `class` keyword.
 */
struct Class {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name.
     */
    std::string name;

    /**
     * @brief The template parameters, empty unless the entity is a template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;

    /**
     * @brief Properties shared by all record kinds.
     */
    RecordDetails record;
};

/**
 * @brief A class declared with the `struct` keyword.
 */
struct Struct {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name.
     */
    std::string name;

    /**
     * @brief The template parameters, empty unless the entity is a template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;

    /**
     * @brief Properties shared by all record kinds.
     */
    RecordDetails record;
};

/**
 * @brief A union, including anonymous unions.
 */
struct Union {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name, or empty for an anonymous union.
     */
    std::string name;

    /**
     * @brief The template parameters, empty unless the entity is a template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;

    /**
     * @brief Properties shared by all record kinds.
     */
    RecordDetails record;
};

/**
 * @brief A C++20 concept definition.
 */
struct Concept {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name.
     */
    std::string name;

    /**
     * @brief The template parameters, empty unless the entity is a template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief The constraint expression as written.
     */
    std::string constraint;

    /**
     * @brief The range of the constraint expression.
     */
    SourceRange constraintLocation;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief A named constant of an enumeration.
 */
struct Enumerator {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The unqualified name.
     */
    std::string name;

    /**
     * @brief The initializer expression as written, or empty.
     */
    std::string initializer;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief A scoped or unscoped enumeration.
 */
struct Enum {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name, or empty for an unnamed enumeration.
     */
    std::string name;

    /**
     * @brief The explicit underlying type, or empty.
     */
    std::string underlyingType;

    /**
     * @brief Whether the enumeration is declared with `enum class` or `enum struct`.
     */
    bool isScoped{};

    /**
     * @brief The member access of an enumeration declared in a record, or empty.
     */
    std::string access;

    /**
     * @brief The enumerators, in declaration order.
     */
    std::vector<Enumerator> enumerators;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief A type alias declared with `using` or `typedef`.
 */
struct TypeAlias {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name.
     */
    std::string name;

    /**
     * @brief The template parameters, empty unless the entity is a template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief The aliased type as written.
     */
    std::string targetType;

    /**
     * @brief Whether the alias is declared with `typedef` rather than `using`.
     */
    bool isTypedef{};

    /**
     * @brief The member access of an alias declared in a record, or empty.
     */
    std::string access;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief A namespace-scope variable, static member, or field.
 */
struct Variable {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name.
     */
    std::string name;

    /**
     * @brief The qualified name of the owning record, or empty for a namespace-scope variable.
     */
    std::string className;

    /**
     * @brief The declared type, including declarator parts such as `*` or `[4]`.
     */
    std::string type;

    /**
     * @brief The template parameters of a variable template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief The initializer as written, or empty.
     */
    std::string initializer;

    /**
     * @brief The bit-field width as written, or empty.
     */
    std::string bitWidth;

    /**
     * @brief The member access of a field, or empty.
     */
    std::string access;

    /**
     * @brief Whether the variable has static storage, including members injected from anonymous unions at namespace
     * scope.
     */
    bool isStatic{};

    /**
     * @brief Whether the variable is declared `constexpr`.
     */
    bool isConstexpr{};

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;

    /**
     * @brief The range of the anonymous union that declares the member, if any.
     */
    std::optional<SourceRange> anonymousUnion;
};

/**
 * @brief An `#include` directive with a quoted or bracketed path.
 */
struct IncludeDirective {
    /**
     * @brief The range of the directive.
     */
    SourceRange location;

    /**
     * @brief The path as written, without its quotes or angle brackets.
     */
    std::string path;

    /**
     * @brief Whether the path is written in angle brackets.
     */
    bool isSystem{};

    /**
     * @brief The name of the scanned file the path refers to, if exactly one matches.
     */
    std::optional<std::string> resolved;
};

/**
 * @brief A scanned source file and its `@file` documentation.
 */
struct FileInfo {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The file path.
     */
    std::string name;

    /**
     * @brief The `#include` directives in source order, from every preprocessor branch.
     */
    std::vector<IncludeDirective> includes;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief An object-like or function-like preprocessor macro definition.
 */
struct Macro {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The macro name.
     */
    std::string name;

    /**
     * @brief The parameter names of a function-like macro, including `...`.
     */
    std::vector<std::string> parameters;

    /**
     * @brief The replacement text as written.
     */
    std::string replacement;

    /**
     * @brief Whether the macro takes parameters.
     */
    bool isFunctionLike{};

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief An `import` declaration of a module, partition, or header unit.
 */
struct ModuleImport {
    /**
     * @brief The range of the declaration.
     */
    SourceRange location;

    /**
     * @brief The imported module name, or empty for a partition or header unit.
     */
    std::string name;

    /**
     * @brief The imported partition name without the leading `:`, or empty.
     */
    std::string partition;

    /**
     * @brief The imported header unit as written, or empty.
     */
    std::string header;

    /**
     * @brief Whether the import is re-exported with `export import`.
     */
    bool isExported{};
};

/**
 * @brief A declaration exported from a module unit.
 */
struct ModuleExport {
    /**
     * @brief The range of the exported declaration.
     */
    SourceRange location;

    /**
     * @brief The exported declaration as written.
     */
    std::string declaration;
};

/**
 * @brief A C++20 module unit declared with `module` or `export module`.
 */
struct ModuleUnit {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The module name.
     */
    std::string name;

    /**
     * @brief The partition name without the leading `:`, or empty.
     */
    std::string partition;

    /**
     * @brief Whether the unit is declared with `export module`.
     */
    bool isInterface{};

    /**
     * @brief The range of the global module fragment, if any.
     */
    std::optional<SourceRange> globalFragment;

    /**
     * @brief The range of the private module fragment, if any.
     */
    std::optional<SourceRange> privateFragment;

    /**
     * @brief The imports in the unit.
     */
    std::vector<ModuleImport> imports;

    /**
     * @brief The exported declarations.
     */
    std::vector<ModuleExport> exports;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;
};

/**
 * @brief A kind of documentable entity, used to select targets for explicit documentation and references.
 */
enum class DocumentationTarget {
    /**
     * @brief A concept, from `@concept`.
     */
    Concept,
    /**
     * @brief A source file, from `@file`.
     */
    File,
    /**
     * @brief A class, struct, or union, from `@class`, `@struct`, or `@union`.
     */
    Record,
    /**
     * @brief A variable or field, from `@var`.
     */
    Variable,
    /**
     * @brief An enumeration, from `@enum`.
     */
    Enumeration,
    /**
     * @brief A macro, from `@def`.
     */
    Macro,
    /**
     * @brief A function or member function, from `@fn`.
     */
    Function,
    /**
     * @brief A namespace.
     */
    Namespace,
    /**
     * @brief A type alias.
     */
    Alias,
    /**
     * @brief An enumerator.
     */
    Enumerator,
};

/**
 * @brief When references and explicit documentation in a scanned file are resolved.
 */
enum class DocumentationResolution {
    /**
     * @brief Resolve within the file as soon as it is scanned.
     */
    Immediate,
    /**
     * @brief Leave resolution to the caller, after contexts from several files are merged.
     */
    Deferred,
};

/**
 * @brief A detached documentation block that names its target, such as `@fn` or `@class`.
 */
struct ExplicitDocumentation {
    /**
     * @brief The kind of entity the block documents.
     */
    DocumentationTarget kind{};

    /**
     * @brief The target name or selector as written, such as a function signature for `@fn`.
     */
    std::string target;

    /**
     * @brief The enclosing namespace or record of the comment, used to resolve the target.
     * @internal Only target resolution reads it.
     */
    std::string scope;

    /**
     * @brief The documentation to attach.
     */
    std::optional<Document> doc;
};

/**
 * @brief A documentation comment found in a source file, before it is attached to an entity.
 */
struct Comment {
    /**
     * @brief The range of the comment, including grouped line comments.
     */
    SourceRange location;

    /**
     * @brief The comment text, including comment markers.
     */
    std::string text;

    /**
     * @brief Whether the comment has been attached to an entity or used as a page.
     */
    bool is_assigned = false;

    /**
     * @brief The range of the declaration the comment documents by position, if any.
     */
    std::optional<SourceRange> ownerLocation;

    /**
     * @brief The detached documentation block the comment declares, if any.
     */
    std::optional<ExplicitDocumentation> explicitDocumentation;

    /**
     * @brief Why the explicit documentation could not be attached, if it failed.
     */
    std::optional<std::string> attachmentDiagnostic;
};

/**
 * @brief A function parameter as written.
 */
struct Parameter {
    /**
     * @brief The parameter name, or empty if unnamed.
     */
    std::string name;

    /**
     * @brief The parameter type, including declarator parts such as `&` or `[]`.
     */
    std::string type;

    /**
     * @brief The default argument as written, or empty.
     */
    std::string defaultValue;
};

/**
 * @brief Specifiers and properties shared by functions and member functions.
 */
struct CallableQualifiers {
    /**
     * @brief Whether the member function is `volatile`-qualified.
     */
    bool isVolatile{};

    /**
     * @brief The `&` or `&&` ref-qualifier, or empty.
     */
    std::string refQualifier;

    /**
     * @brief The `noexcept` or `throw` specification as written, or empty.
     */
    std::string exceptionSpecification;

    /**
     * @brief The `requires` clauses as written, template clause first.
     */
    std::vector<std::string> requiresClauses;

    /**
     * @brief The attributes as written, such as `[[nodiscard]]`.
     */
    std::vector<std::string> attributes;

    /**
     * @brief The `explicit` or `explicit(condition)` specifier, or empty.
     */
    std::string explicitSpecifier;

    /**
     * @brief Whether the function is defined as `= default`.
     */
    bool isDefaulted{};

    /**
     * @brief Whether the function is defined as `= delete`.
     */
    bool isDeleted{};

    /**
     * @brief Whether the function is `constexpr`.
     */
    bool isConstexpr{};

    /**
     * @brief Whether the function is `consteval`.
     */
    bool isConsteval{};

    /**
     * @brief Whether the function takes a C-style `...` parameter.
     */
    bool isVariadic{};

    /**
     * @brief Whether the function is a conversion operator.
     */
    bool isConversion{};

    /**
     * @brief Whether the function is declared in a template declaration.
     */
    bool isTemplate{};

    /**
     * @brief The template form: empty, `primary`, `explicit-specialization`, `explicit-instantiation`, or
     * `explicit-instantiation-declaration` for `extern template`.
     */
    std::string templateKind;

    /**
     * @brief Whether the declaration is a class template deduction guide.
     */
    bool isDeductionGuide{};

    /**
     * @brief Whether the body uses `co_await`, `co_yield`, or `co_return`.
     */
    bool isCoroutine{};
};

/**
 * @brief A direct call or construction found in a function definition.
 */
struct CallReference {
    /**
     * @brief The spelling of the called function or constructor.
     */
    std::string name;

    /**
     * @brief The declared type of a simple local receiver, when known.
     */
    std::string receiverType;

    /**
     * @brief The number of arguments at the call site.
     */
    std::size_t argumentCount{};

    /**
     * @brief Declared types of simple identifier arguments, or empty when unknown.
     */
    std::vector<std::string> argumentTypes;

    /**
     * @brief Whether the call constructs an object.
     */
    bool constructor{};

    bool
    operator==(CallReference const&) const = default;
};

/**
 * @brief A function declared in a record, including constructors, destructors, and operators.
 */
struct MemberFunction {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The unqualified name.
     */
    std::string name;

    /**
     * @brief The qualified name of the owning record.
     */
    std::string className;

    /**
     * @brief The return type as written, or empty for constructors and destructors.
     */
    std::string returnType;

    /**
     * @brief The parameters, in declaration order.
     */
    std::vector<Parameter> parameters;

    /**
     * @brief Names of directly called functions found in a definition body.
     */
    std::vector<CallReference> calls;

    /**
     * @brief The template parameters, empty unless the entity is a template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief Template parameters of the enclosing class templates, as written on an out-of-class definition.
     *
     * `template <class U> void Box<U>::put(U)` records `U` here. Empty for declarations inside the class.
     */
    std::vector<TemplateParameter> ownerTemplateParams;

    /**
     * @brief Whether the function is a constructor.
     */
    bool isConstructor{};

    /**
     * @brief Whether the function is a destructor.
     */
    bool isDestructor{};

    /**
     * @brief Whether the function is `static`.
     */
    bool isStatic{};

    /**
     * @brief Whether the function is `const`-qualified.
     */
    bool isConst{};

    /**
     * @brief Whether the function is virtual, including pure virtual functions.
     */
    bool isVirtual{};

    /**
     * @brief Whether the function is declared `override`.
     */
    bool isOverride{};

    /**
     * @brief Whether the function is declared `= 0`.
     */
    bool isPureVirtual{};

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;

    /**
     * @brief Specifiers and properties shared with free functions.
     */
    CallableQualifiers qualifiers;

    /**
     * @brief The member access: `public`, `protected`, or `private`.
     */
    std::string access;

    /**
     * @brief The range of the `@{` ... `@}` member group containing the function, if any.
     */
    std::optional<SourceRange> memberGroupLocation;

    /**
     * @brief Full name as written at each location, in location order.
     */
    std::vector<std::string> writtenNames;

    /**
     * @brief Canonical signature key shared by equivalent declarations, or empty until computed.
     * @internal A cache; the schema serializes `callable_identity::identityKey`, which computes a missing key.
     */
    std::string identityKey;

    /**
     * @brief For an explicit specialization or instantiation, the identity key of its template, if found.
     */
    std::string specializationOf;
};

/**
 * @brief A namespace-scope function, or a member function defined outside its record.
 */
struct Function {
    /**
     * @brief Every source range that declares or defines the entity.
     */
    std::vector<SourceRange> locations;

    /**
     * @brief The qualified name.
     */
    std::string name;

    /**
     * @brief The return type as written.
     */
    std::string returnType;

    /**
     * @brief The parameters, in declaration order.
     */
    std::vector<Parameter> parameters;

    /**
     * @brief Names of directly called functions found in a definition body.
     */
    std::vector<CallReference> calls;

    /**
     * @brief The template parameters, empty unless the entity is a template.
     */
    std::vector<TemplateParameter> templateParams;

    /**
     * @brief Template parameters of the enclosing class templates, as written on an out-of-class definition.
     *
     * `template <class U> void Box<U>::put(U)` records `U` here. Empty for declarations inside the class.
     */
    std::vector<TemplateParameter> ownerTemplateParams;

    /**
     * @brief The attached documentation, if any.
     */
    std::optional<Document> doc;

    /**
     * @brief Specifiers and properties shared with member functions.
     */
    CallableQualifiers qualifiers;

    /**
     * @brief The qualified owner of an out-of-class definition such as `A::f`, or empty.
     */
    std::string qualifiedOwner;

    /**
     * @brief For a friend declared inside a record, that record, whose member names the signature can use.
     *
     * `friend bool operator==(Iterator const&, Iterator const&)` inside `View` compares `View::Iterator`s.
     */
    std::string declaringRecord;

    /**
     * @brief Whether an out-of-class member function definition is `const`-qualified.
     */
    bool isConst{};

    /**
     * @brief The range of the `@{` ... `@}` member group containing the function, if any.
     */
    std::optional<SourceRange> memberGroupLocation;

    /**
     * @brief Full name as written at each location, in location order.
     */
    std::vector<std::string> writtenNames;

    /**
     * @brief Canonical signature key shared by equivalent declarations, or empty until computed.
     * @internal A cache; the schema serializes `callable_identity::identityKey`, which computes a missing key.
     */
    std::string identityKey;

    /**
     * @brief For an explicit specialization or instantiation, the identity key of its template, if found.
     */
    std::string specializationOf;
};

/**
 * @brief Everything extracted from one or more source files.
 * @ingroup vibe_cpp_api
 */
struct Context {
    /**
     * @brief The scanned file, or empty for in-memory sources and merged contexts.
     * @internal Scanning bookkeeping; entity locations carry their files.
     */
    std::filesystem::path sourcePath;

    /**
     * @brief Source-level aliases and using-declarations for scoped symbol lookup.
     * @internal Symbol and type lookup read the bindings; spells query that lookup instead.
     */
    struct ScopeBinding {
        /**
         * @brief Qualified scope that declares the binding, or empty for the global namespace.
         */
        std::string scope;

        /**
         * @brief Name the binding introduces in its scope.
         */
        std::string name;

        /**
         * @brief Name the binding refers to, as written in source.
         */
        std::string target;

        /**
         * @brief Source range of the declaration; lookup in the same file only sees it after this point.
         */
        SourceRange location;

        /**
         * @brief Whether this is a namespace alias definition.
         */
        bool namespaceAlias{};

        /**
         * @brief Whether this is an inline namespace whose members are visible in the enclosing namespace.
         */
        bool inlineNamespace{};

        /**
         * @brief Whether this is a `using namespace` directive; `target` names the namespace and `name` is empty.
         */
        bool namespaceDirective{};
    };

    /**
     * @brief Namespace aliases, using-declarations, using-directives, and inline namespaces at namespace or class scope.
     * @internal Symbol and type lookup read the bindings; spells query that lookup instead.
     */
    std::vector<ScopeBinding> scopeBindings;

    /**
     * @brief The declaration range of each scanned record and enumeration, keyed by qualified name.
     */
    std::unordered_map<std::string, SourceRange> namedTypes;

    /**
     * @brief The namespaces.
     */
    std::vector<Namespace> namespaces;

    /**
     * @brief The classes.
     */
    std::vector<Class> classes;

    /**
     * @brief The structs.
     */
    std::vector<Struct> structs;

    /**
     * @brief The unions.
     */
    std::vector<Union> unions;

    /**
     * @brief The concepts.
     */
    std::vector<Concept> concepts;

    /**
     * @brief The enumerations.
     */
    std::vector<Enum> enums;

    /**
     * @brief The type aliases.
     */
    std::vector<TypeAlias> typeAliases;

    /**
     * @brief The variables and fields.
     */
    std::vector<Variable> variables;

    /**
     * @brief The scanned files.
     */
    std::vector<FileInfo> files;

    /**
     * @brief The macros.
     */
    std::vector<Macro> macros;

    /**
     * @brief The module units.
     */
    std::vector<ModuleUnit> modules;

    /**
     * @brief The imports that appear before any module declaration.
     */
    std::vector<ModuleImport> imports;

    /**
     * @brief Source-level C++ reflection, splicing, and expansion constructs.
     */
    std::vector<CompileTimeConstruct> compileTimeConstructs;

    /**
     * @brief The free functions and out-of-class member definitions.
     */
    std::vector<Function> functions;

    /**
     * @brief The member functions declared in records.
     */
    std::vector<MemberFunction> memberFunctions;

    /**
     * @brief The documentation comments, in source order.
     */
    std::vector<Comment> comments;

    /**
     * @brief The authored pages.
     */
    std::vector<AuthoredPage> pages;
};

/**
 * @brief Applies `X(Type)` to each model type that the context schema writes to JSON and Lua.
 *
 * @param X A macro taking one model type name
 */
#define VIBE_SERIALIZED_MODEL_TYPES(X) \
    X(SourcePosition)                  \
    X(SourceRange)                     \
    X(CompileTimeConstruct)            \
    X(Example)                         \
    X(Document)                        \
    X(TemplateParameter)               \
    X(Namespace)                       \
    X(Class)                           \
    X(Struct)                          \
    X(Union)                           \
    X(Concept)                         \
    X(Enumerator)                      \
    X(Enum)                            \
    X(TypeAlias)                       \
    X(Variable)                        \
    X(IncludeDirective)                \
    X(FileInfo)                        \
    X(Macro)                           \
    X(ModuleImport)                    \
    X(ModuleUnit)                      \
    X(Comment)                         \
    X(Parameter)                       \
    X(CallReference)                   \
    X(MemberFunction)                  \
    X(Function)                        \
    X(Context)

/**
 * @brief Inja template source text.
 */
using TemplateText = strong::type<std::string, struct template_text_t>;

/**
 * @brief The output of rendering a template.
 */
using RenderedDocument = strong::type<std::string, struct rendered_document_t>;

/**
 * @brief C++ source code to parse.
 */
using SourceText = strong::type<std::string, struct source_text_t>;

/**
 * @brief The path of a Lua script to run.
 */
using ScriptPath = strong::type<std::filesystem::path, struct script_path_t>;

/**
 * @brief The path of a directory to search for sources.
 */
using DirectoryPath = strong::type<
    std::filesystem::path,
    struct directory_path_t,
    strong::equality_with<std::filesystem::path>,
    strong::implicitly_convertible_to<std::filesystem::path>>;

/**
 * @brief The path of an Inja template file.
 */
using TemplateFile = strong::type<
    std::filesystem::path,
    struct template_file_t,
    strong::equality_with<std::filesystem::path>,
    strong::implicitly_convertible_to<std::filesystem::path>,
    strong::implicitly_convertible_to<std::string>>;

/**
 * @brief A qualified scope in which a name or type is written, such as `::api::Reader`; empty for the global scope.
 */
using ScopeName = core::StringViewType<
    struct scope_name_t,
    strong::equality_with<std::string_view>,
    strong::implicitly_convertible_to<std::string_view>>;

/**
 * @brief The path of a source file to scan.
 */
using SourceFile = strong::type<
    std::filesystem::path,
    struct source_file_t,
    strong::equality_with<std::filesystem::path>,
    strong::implicitly_convertible_to<std::filesystem::path>>;

}  // namespace vibe
