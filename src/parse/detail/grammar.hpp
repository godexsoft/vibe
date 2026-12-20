#pragma once

/**
 * @brief Tree-sitter C++ grammar names shared by parser commands.
 *
 * Provides field names, node kinds, and syntax tokens used to interpret C++ declarations.
 */
namespace vibe::parse::detail::grammar {

inline constexpr auto kAliasDeclaration = "alias_declaration";
inline constexpr auto kClassSpecifier = "class_specifier";
inline constexpr auto kCommentNode = "comment";
inline constexpr auto kConceptDefinition = "concept_definition";
inline constexpr auto kConstKeyword = "const";
inline constexpr auto kDeclaration = "declaration";
inline constexpr auto kDeclaratorField = "declarator";
inline constexpr auto kDestructorPrefix = "~";
inline constexpr auto kEnumSpecifier = "enum_specifier";
inline constexpr auto kExportDeclaration = "export_declaration";
inline constexpr auto kFieldDeclaration = "field_declaration";
inline constexpr auto kFieldDeclarationList = "field_declaration_list";
inline constexpr auto kFunctionDefinition = "function_definition";
inline constexpr auto kFunctionDeclarator = "function_declarator";
inline constexpr auto kImportDeclaration = "import_declaration";
inline constexpr auto kModuleDeclaration = "module_declaration";
inline constexpr auto kNameField = "name";
inline constexpr auto kNamespaceDefinition = "namespace_definition";
inline constexpr auto kOverrideKeyword = "override";
inline constexpr auto kParametersField = "parameters";
inline constexpr auto kPreprocDef = "preproc_def";
inline constexpr auto kPreprocFunctionDef = "preproc_function_def";
inline constexpr auto kPreprocInclude = "preproc_include";
inline constexpr auto kPrivateModuleFragmentDeclaration = "private_module_fragment_declaration";
inline constexpr auto kStaticKeyword = "static";
inline constexpr auto kStructSpecifier = "struct_specifier";
inline constexpr auto kTemplateDeclaration = "template_declaration";
inline constexpr auto kTemplateInstantiation = "template_instantiation";
inline constexpr auto kTypeField = "type";
inline constexpr auto kTypeDefinition = "type_definition";
inline constexpr auto kTypeQualifier = "type_qualifier";
inline constexpr auto kUnionSpecifier = "union_specifier";
inline constexpr auto kVirtualKeyword = "virtual";

}  // namespace vibe::parse::detail::grammar
