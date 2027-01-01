#include "parse/scanner.hpp"

#include "context/callable_identity.hpp"
#include "context/context_merger.hpp"
#include "context/documentation_resolver.hpp"
#include "context/specializations.hpp"
#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "parse/detail/class_struct.hpp"
#include "parse/detail/comment.hpp"
#include "parse/detail/concept.hpp"
#include "parse/detail/enum.hpp"
#include "parse/detail/function.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/detail/include.hpp"
#include "parse/detail/macro.hpp"
#include "parse/detail/module.hpp"
#include "parse/detail/namespace.hpp"
#include "parse/detail/scanner_command.hpp"
#include "parse/detail/scanner_types.hpp"
#include "parse/detail/scope_manager.hpp"
#include "parse/detail/type_alias.hpp"
#include "parse/source_processing.hpp"
#include "util/monadic_pipe.hpp"
#include "util/ranges.hpp"
#include "util/treesitter.hpp"
#include "util/treesitter_views.hpp"

#include <fn/and_then.hpp>
#include <fn/transform.hpp>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe {

namespace {

namespace grammar = vibe::parse::detail::grammar;
constexpr auto kScanError = "Error scanning C++ source: {}";
constexpr auto kUnknownScanError = "Unknown error scanning C++ source";

namespace views = ts::views;
namespace ranges = vibe::util::ranges;

constexpr auto isComment = ts::ofType(grammar::kCommentNode);

using detail::ByteRange;
using detail::ConditionalMarker;
using detail::ConditionalScan;

std::optional<ConditionalMarker>
conditionalMarker(std::string_view comment)
{
    static constexpr auto kDoxygenBlockOpen = "/**";
    static constexpr auto kDoxygenBangBlockOpen = "/*!";
    static constexpr auto kDoxygenLineOpen = "///";
    static constexpr auto kDoxygenBangLineOpen = "//!";
    static constexpr auto kCommentPrefixCharacters = "/* !\t";
    static constexpr auto kEndcond = "endcond";
    static constexpr auto kCond = "cond";
    static constexpr auto kHorizontalWhitespace = " \t";
    static constexpr auto kTRN = " \t\r\n*/";

    if (!comment.starts_with(kDoxygenBlockOpen)
        && !comment.starts_with(kDoxygenBangBlockOpen)
        && !comment.starts_with(kDoxygenLineOpen)
        && !comment.starts_with(kDoxygenBangLineOpen))
        return std::nullopt;

    comment.remove_prefix(2);
    comment.remove_prefix(std::min(comment.find_first_not_of(kCommentPrefixCharacters), comment.size()));
    if (comment.empty() || (comment.front() != '@' && comment.front() != '\\'))
        return std::nullopt;

    comment.remove_prefix(1);
    bool opening = false;
    if (comment.starts_with(kEndcond)) {
        opening = false;
        comment.remove_prefix(std::string_view(kEndcond).size());
    } else if (comment.starts_with(kCond)) {
        opening = true;
        comment.remove_prefix(4);
    } else {
        return std::nullopt;
    }

    if (!comment.empty()
        && comment.front() != ' '
        && comment.front() != '\t'
        && comment.front() != '*'
        && comment.front() != '/')
        return std::nullopt;

    comment.remove_prefix(std::min(comment.find_first_not_of(kHorizontalWhitespace), comment.size()));

    return ConditionalMarker{
        .opening = opening,
        .label = comment.substr(0, comment.find_first_of(kTRN)),
    };
}

/**
 * Byte ranges excluded by `@cond` sections, sorted and merged. Only `@cond YES` is enabled.
 */
std::vector<ByteRange>
hiddenConditionalRanges(ts::Node const& root, std::string_view source)
{
    static constexpr auto kYES = "YES";

    auto const markerOf = [&](ts::Node const& comment) {
        return conditionalMarker(ts::spellingIn(source)(comment))
            | fn::transform([&](ConditionalMarker marker) { return std::pair{comment, marker}; });
    };
    auto const scanMarker = [](ConditionalScan scan, std::pair<ts::Node, ConditionalMarker> const& item) {
        auto const& [comment, marker] = item;
        if (marker.opening) {
            scan.open.emplace_back(comment.endByte(), marker.label == kYES);
        } else if (!scan.open.empty()) {
            auto const [start, enabled] = scan.open.back();
            scan.open.pop_back();
            if (!enabled)
                scan.hidden.emplace_back(start, comment.startByte());
        }

        return scan;
    };
    auto scan = views::descendants(root)
        | std::views::filter(isComment)
        | ranges::filterMap(markerOf)
        | ranges::fold(ConditionalScan(), scanMarker);

    // Unclosed disabled sections hide the rest of the file.
    auto const isDisabled = [](auto const& section) { return not section.second; };
    auto const toEnd = [&](auto const& section) { return ByteRange{section.first, source.size()}; };
    scan.hidden.append_range(scan.open | std::views::filter(isDisabled) | std::views::transform(toEnd));

    std::ranges::sort(scan.hidden);

    auto const merge = [](std::vector<ByteRange> merged, ByteRange const& range) {
        if (!merged.empty() && range.first <= merged.back().second) {
            merged.back().second = std::max(merged.back().second, range.second);
        } else {
            merged.push_back(range);
        }

        return merged;
    };

    return scan.hidden | ranges::fold(std::vector<ByteRange>{}, merge);
}

/**
 * Whether @p byte lies in one of the sorted, disjoint @p sections.
 */
bool
isHidden(std::vector<ByteRange> const& sections, std::size_t byte)
{
    auto const section = std::ranges::upper_bound(sections, byte, {}, &ByteRange::second);
    return section != sections.end() && section->first <= byte;
}

void
collectNamedType(ts::Node const& node, std::string_view source, Context& ctx, detail::ScopeManager const& scopes)
{
    static constexpr auto kBody = "body";

    auto const type = node.type();
    auto const record = type == grammar::kClassSpecifier || type == grammar::kStructSpecifier;
    if (!record && type != grammar::kUnionSpecifier)
        return;

    if (record && !node.childByFieldName(kBody))
        return;

    if (detail::ParserHelper::isLocalDeclaration(node))
        return;

    auto name = node.childByFieldName(grammar::kNameField);
    if (not name.has_value())
        return;

    ctx.namedTypes.try_emplace(scopes.qualify(name->text(source)), detail::declarationRange(node));
}

}  // namespace

Scanner::Scanner(SourceText source, std::filesystem::path path)
    : source_(std::move(source))
    , path_(std::move(path))
{
}

Scanner::~Scanner() = default;
Scanner::Scanner(Scanner&&) noexcept = default;
Scanner&
Scanner::operator=(Scanner&&) noexcept = default;

std::expected<Context, std::string>
Scanner::scan(DocumentationResolution resolution)
try {
    if (source_.value_of().empty())
        return Context{};

    registerCommands();
    auto collectContext = [&](ts::Tree const& tree) {
        core::profile::Timer const timer("extract");
        return collect(tree.rootNode(), resolution);
    };
    auto const parseSource = [&] {
        core::profile::Timer const timer("parse");
        return parse::parseCpp(source_);
    };
    return parseSource() | fn::and_then(collectContext);
} catch (std::exception const& error) {
    return std::unexpected(std::format(kScanError, error.what()));
} catch (...) {
    return std::unexpected(kUnknownScanError);
}

std::expected<Context, std::string>
Scanner::scan(ts::Tree const& tree, DocumentationResolution resolution)
try {
    registerCommands();
    core::profile::Timer const timer("extract");
    return collect(tree.rootNode(), resolution);
} catch (std::exception const& error) {
    return std::unexpected(std::format(kScanError, error.what()));
} catch (...) {
    return std::unexpected(kUnknownScanError);
}

void
Scanner::registerCommands()
{
    commands_[grammar::kCommentNode] = std::make_unique<detail::CommentCommand>();
    commands_[grammar::kPreprocDef] = std::make_unique<detail::MacroCommand>();
    commands_[grammar::kPreprocFunctionDef] = std::make_unique<detail::MacroCommand>();
    commands_[grammar::kPreprocInclude] = std::make_unique<detail::IncludeCommand>();
    commands_[grammar::kNamespaceDefinition] = std::make_unique<detail::NamespaceCommand>();
    commands_[grammar::kClassSpecifier] = std::make_unique<detail::ClassStructCommand>();
    commands_[grammar::kStructSpecifier] = std::make_unique<detail::ClassStructCommand>();
    commands_[grammar::kUnionSpecifier] = std::make_unique<detail::ClassStructCommand>();
    commands_[grammar::kConceptDefinition] = std::make_unique<detail::ConceptCommand>();
    commands_[grammar::kEnumSpecifier] = std::make_unique<detail::EnumCommand>();
    commands_[grammar::kAliasDeclaration] = std::make_unique<detail::TypeAliasCommand>();
    commands_[grammar::kTypeDefinition] = std::make_unique<detail::TypeAliasCommand>();
    commands_[grammar::kModuleDeclaration] = std::make_unique<detail::ModuleCommand>();
    commands_[grammar::kImportDeclaration] = std::make_unique<detail::ModuleCommand>();
    commands_[grammar::kExportDeclaration] = std::make_unique<detail::ModuleCommand>();
    commands_[grammar::kPrivateModuleFragmentDeclaration] = std::make_unique<detail::ModuleCommand>();
    commands_[grammar::kFunctionDefinition] = std::make_unique<detail::FunctionCommand>();
    commands_[grammar::kDeclaration] = std::make_unique<detail::FunctionCommand>();
    commands_[grammar::kTemplateInstantiation] = std::make_unique<detail::FunctionCommand>();
    commands_[grammar::kFieldDeclaration] = std::make_unique<detail::FunctionCommand>();
}

std::expected<Context, std::string>
Scanner::collect(ts::Node const& root, DocumentationResolution resolution)
{
    static constexpr auto kReflectExpression = "reflect_expression";
    static constexpr auto kSpliceExpression = "splice_expression";
    static constexpr auto kSpliceTypeSpecifier = "splice_type_specifier";
    static constexpr auto kExpansionStatement = "expansion_statement";
    static constexpr auto kFieldExpression = "field_expression";
    static constexpr auto kColon = ":";
    static constexpr auto kIdentifier = "identifier";
    static constexpr auto kCompoundStatement = "compound_statement";
    static constexpr auto kCallExpression = "call_expression";
    static constexpr auto kFunction = "function";
    static constexpr auto kNonstaticDataMembersOf = "nonstatic_data_members_of";
    static constexpr auto kEnumeratorsOf = "enumerators_of";
    static constexpr auto kBasesOf = "bases_of";
    static constexpr auto kMembersOf = "members_of";
    static constexpr auto kScopeSeparator = "::";
    static constexpr auto kSplice = "splice";
    static constexpr auto kReflection = "reflection";
    static constexpr auto kExpansion = "expansion";
    static constexpr auto kType = "type";
    static constexpr auto kExpression = "expression";

    Context ctx;
    ctx.sourcePath = path_;
    detail::ScopeManager scopeManager;
    auto const source = std::string_view(source_.value_of());
    auto const hidden = hiddenConditionalRanges(root, source);

    auto const isMarker = [&](ts::Node const& node) {
        return isComment(node) && conditionalMarker(ts::spellingIn(source)(node)).has_value();
    };
    auto const isVisible = [&](ts::Node const& node) { return not isHidden(hidden, node.startByte()); };
    auto const emit = [&](ts::Node const& node) {
        scopeManager.exitScopesIfNeeded(node.startByte());
        auto const kind = node.type();
        if (kind == kReflectExpression
            || kind == kSpliceExpression
            || kind == kSpliceTypeSpecifier
            || kind == kExpansionStatement) {
            std::string operand;
            std::string binding;
            std::string receiver;
            std::string collection;
            std::string collectionTarget;
            std::vector<std::string> bodyCalls;
            if (kind == kReflectExpression) {
                if (auto expression = node.namedChild(0))
                    operand = expression->text(source);
            } else if (kind == kSpliceExpression || kind == kSpliceTypeSpecifier) {
                if (auto specifier = node.namedChild(0)) {
                    if (auto expression = specifier->namedChild(0))
                        operand = expression->text(source);
                }

                if (kind == kSpliceExpression) {
                    if (auto parent = node.parent(); parent && parent->type() == kFieldExpression) {
                        if (auto object = parent->namedChild(0))
                            receiver = object->text(source);
                    }
                }
            } else {
                for (auto index = 0uz; index < node.childCount(); ++index) {
                    auto child = node.child(index);
                    if (!child || child->type() != kColon)
                        continue;

                    if (index > 0) {
                        if (auto const previous = node.child(index - 1); previous.has_value() && previous->isNamed()) {
                            auto declaration = *previous;
                            while (declaration.type() != kIdentifier && declaration.namedChildCount() == 1) {
                                auto const only = declaration.namedChild(0);
                                assert(only.has_value());
                                declaration = *only;
                            }

                            binding = declaration.text(source);
                        }
                    }

                    if (auto expression = node.child(index + 1); expression && expression->isNamed())
                        operand = expression->text(source);

                    break;
                }

                auto const last = node.namedChildCount();
                if (last > 0) {
                    auto body = node.namedChild(last - 1);
                    if (body && body->type() == kCompoundStatement) {
                        for (auto const& descendant : views::descendants(*body)) {
                            if (descendant.type() != kCallExpression)
                                continue;

                            if (auto target = descendant.childByFieldName(kFunction)) {
                                auto name = target->text(source);
                                if (!std::ranges::contains(bodyCalls, name))
                                    bodyCalls.push_back(std::move(name));
                            }
                        }
                    }
                }

                for (auto const& descendant : views::descendants(node)) {
                    if (descendant.type() != kCallExpression)
                        continue;

                    auto target = descendant.childByFieldName(kFunction);
                    if (!target)
                        continue;

                    auto const name = target->text(source);
                    for (auto const query : {
                             kNonstaticDataMembersOf,
                             kEnumeratorsOf,
                             kBasesOf,
                             kMembersOf,
                         }) {
                        if (name != query && !name.ends_with(std::string{kScopeSeparator} + query))
                            continue;

                        collection = query;
                        for (auto const& argument : views::descendants(descendant)) {
                            if (argument.type() == kReflectExpression) {
                                if (auto reflected = argument.namedChild(0))
                                    collectionTarget = reflected->text(source);

                                break;
                            }
                        }

                        break;
                    }

                    if (!collection.empty())
                        break;
                }
            }

            std::string constructKind = kSplice;
            if (kind == kReflectExpression) {
                constructKind = kReflection;
            } else if (kind == kExpansionStatement) {
                constructKind = kExpansion;
            }

            std::string form;
            if (kind == kSpliceTypeSpecifier) {
                form = kType;
            } else if (kind == kSpliceExpression) {
                form = kExpression;
            }

            ctx.compileTimeConstructs.push_back({
                .kind = std::move(constructKind),
                .source = node.text(source),
                .operand = std::move(operand),
                .binding = std::move(binding),
                .form = std::move(form),
                .receiver = std::move(receiver),
                .collection = std::move(collection),
                .collectionTarget = std::move(collectionTarget),
                .bodyCalls = std::move(bodyCalls),
                .location = detail::sourceRange(node),
            });
        }

        return dispatch(node, source, ctx, scopeManager);
    };

    // Bind comments before emitting declarations so trailing docs are available too.
    auto const walk = [&](auto selected) {
        auto const isEmitted = [&](ts::Node const& node) {
            return selected(node) && not isMarker(node) && isVisible(node);
        };

        return views::descendants(root) | std::views::filter(isEmitted) | ranges::tryEach(emit);
    };
    if (auto result = walk(isComment) | fn::and_then([&] { return walk(std::not_fn(isComment)); });
        not result.has_value())
        return std::unexpected(std::move(result).error());

    // Record each spelling before out-of-class definitions become members, so `Box<U>::put` keeps its owner.
    for (auto& function : ctx.functions)
        function.writtenNames.assign(function.locations.size(), function.name);

    ContextMerger::resolveMemberFunctions(ctx);
    for (auto& member : ctx.memberFunctions) {
        if (member.writtenNames.empty()) {
            member.writtenNames.assign(
                member.locations.size(),
                std::format("{}{}{}", member.className, constants::kNamespaceDelimiter, member.name)
            );
        }
    }

    callable_identity::assignIdentityKeys(ctx);
    specializations::link(ctx);
    ContextMerger::resolveRecordRelationships(ctx);
    if (resolution == DocumentationResolution::Immediate)
        resolveDocumentation(ctx);

    return ctx;
}

namespace {

/**
 * @brief Records namespace aliases, using-declarations, and using-directives visible at namespace or class scope.
 */
void
collectScopeBindings(
    ts::Node const& node,
    std::string_view source,
    Context& ctx,
    detail::ScopeManager const& scopeManager
)
{
    static constexpr auto kNamespaceAlias = "namespace_alias_definition";
    static constexpr auto kQualifiedIdentifier = "qualified_identifier";
    static constexpr auto kIdentifier = "identifier";
    static std::regex const kAliasPattern(
        R"(^\s*namespace\s+([A-Za-z_]\w*)\s*=\s*((?:::)?[A-Za-z_]\w*(?:::[A-Za-z_]\w*)*)\s*;\s*$)"
    );
    static std::regex const kEnumPattern(R"(^\s*using\s+enum\b)");
    static std::regex const kDirectivePattern(R"(^\s*using\s+namespace\b)");

    // Block-scope bindings end with their block, so they cannot affect documentation lookup.
    if (detail::ParserHelper::isLocalDeclaration(node))
        return;

    auto const spelling = node.text(source);
    auto scope = scopeManager.qualify("");
    scope.resize(scope.size() - constants::kNamespaceDelimiter.size());
    if (node.type() == kNamespaceAlias) {
        std::smatch match;
        if (std::regex_match(spelling, match, kAliasPattern)) {
            ctx.scopeBindings.push_back({
                .scope = scope,
                .name = match[1].str(),
                .target = match[2].str(),
                .location = detail::sourceRange(node),
                .namespaceAlias = true,
            });
        }

        return;
    }

    if (std::regex_search(spelling, kEnumPattern))
        return;

    if (std::regex_search(spelling, kDirectivePattern)) {
        for (auto const& child : views::namedChildren(node)) {
            if (child.type() == kQualifiedIdentifier || child.type() == kIdentifier) {
                ctx.scopeBindings.push_back({
                    .scope = scope,
                    .target = child.text(source),
                    .location = detail::sourceRange(node),
                    .namespaceDirective = true,
                });
            }
        }

        return;
    }

    for (auto const& child : views::namedChildren(node)) {
        if (child.type() != kQualifiedIdentifier)
            continue;

        auto const target = child.text(source);
        auto const end = type_identity::lastScopeSeparator(target);
        if (end == std::string::npos)
            continue;

        auto name = target.substr(end + constants::kNamespaceDelimiter.size());

        // `using Base::Base;` inherits constructors; it does not make `Base` name anything new.
        if (end > 0 && type_identity::baseName(std::string_view(target).substr(0, end)) == name)
            continue;

        ctx.scopeBindings.push_back({
            .scope = scope,
            .name = std::move(name),
            .target = target,
            .location = detail::sourceRange(child),
        });
    }
}

}  // namespace

std::expected<void, std::string>
Scanner::dispatch(ts::Node const& node, std::string_view source, Context& ctx, detail::ScopeManager& scopeManager)
{
    static constexpr auto kAccessSpecifier = "access_specifier";
    static constexpr auto kNamespaceAlias = "namespace_alias_definition";
    static constexpr auto kUsingDeclaration = "using_declaration";

    if (node.type() == kNamespaceAlias || node.type() == kUsingDeclaration)
        collectScopeBindings(node, source, ctx, scopeManager);

    auto const inRecordBody = [](ts::Node const& specifier) {
        return (specifier.parent() | fn::transform(ts::ofType(grammar::kFieldDeclarationList))).value_or(false);
    };
    if (node.type() == kAccessSpecifier && inRecordBody(node))
        scopeManager.setAccess(node.text(source));

    collectNamedType(node, source, ctx, scopeManager);
    auto const it = commands_.find(node.type());
    if (it != commands_.end())
        return it->second->execute(node, source, ctx, scopeManager);

    return {};
}

}  // namespace vibe
