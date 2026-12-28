#include "context/documentation_resolver.hpp"

#include "context/detail/documentation_resolver_types.hpp"
#include "context/symbol_resolver.hpp"
#include "core/constants.hpp"
#include "core/profile.hpp"
#include "core/types.hpp"
#include "parse/detail/function.hpp"
#include "parse/detail/grammar.hpp"
#include "parse/detail/helpers.hpp"
#include "parse/source_processing.hpp"
#include "util/file_io.hpp"
#include "util/monadic_pipe.hpp"
#include "util/treesitter_views.hpp"

#include <fn/transform.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe {

constexpr auto kRelativePathPrefix = "./ ";
constexpr auto kHorizontalWhitespace = " \t";

namespace {

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;
using namespace symbol_resolution;

std::optional<std::string>
readVariableSelector(std::string const& selector)
{
    if (isQualifiedName(selector))
        return selector;

    auto source = selector;
    if (!source.ends_with(';'))
        source += ';';

    auto const ast = parse::parseCpp(SourceText{source});
    if (not ast.has_value() || ast->rootNode().hasError() || ast->rootNode().namedChildCount() != 1)
        return std::nullopt;

    auto const declaration = ast->rootNode().namedChild(0);
    if (not declaration.has_value() || declaration->type() != parse::detail::grammar::kDeclaration)
        return std::nullopt;

    auto const declarators = ts::views::fieldChildren(*declaration, parse::detail::grammar::kDeclaratorField)
        | std::ranges::to<std::vector>();
    if (declarators.size() != 1 || detail::parseFunctionSelector(selector).has_value())
        return std::nullopt;

    return detail::ParserHelper::declaratorName(declarators.front()) | fn::transform(ts::textIn(source));
}

void
attach(Comment& comment, Candidate const& owner)
{
    if (!comment.explicitDocumentation.has_value())
        return;

    if (not owner.doc->has_value())
        *owner.doc = comment.explicitDocumentation->doc;

    if (auto const* location = (owner.primary != nullptr) ? owner.primary : primaryLocation(*owner.locations))
        comment.ownerLocation = *location;

    comment.is_assigned = true;
}

std::pair<Resolution, FileInfo*>
findFile(
    std::filesystem::path const& target,
    std::filesystem::path const& origin,
    std::vector<FileInfo>& files,
    bool allowRelativeSuffix
)
{
    auto const path = target.empty() ? origin : origin.parent_path() / target;
    auto const normalized = path.lexically_normal();
    auto const exact = std::ranges::find_if(files, [&](FileInfo const& file) {
        return std::filesystem::path(file.name).lexically_normal() == normalized;
    });
    if (exact != files.end())
        return {Resolution::Found, &*exact};

    if (target.empty() || target.is_absolute() || (target.has_parent_path() && !allowRelativeSuffix))
        return {Resolution::Missing, nullptr};

    // The caller attaches documentation through the returned file pointer.
    FileInfo* owner = nullptr;  // NOLINT(misc-const-correctness)
    auto const suffix = target.lexically_normal().generic_string();
    for (auto& file : files) {
        auto const candidate = std::filesystem::path(file.name).lexically_normal().generic_string();
        if (!candidate.ends_with(suffix)
            || (candidate.size() > suffix.size() && candidate[candidate.size() - suffix.size() - 1] != '/'))
            continue;

        if (owner != nullptr)
            return {Resolution::Ambiguous, nullptr};

        owner = &file;
    }

    return {owner == nullptr ? Resolution::Missing : Resolution::Found, owner};
}

Resolution
attachFile(Comment& comment, std::vector<FileInfo>& files)
{
    if (!comment.explicitDocumentation.has_value())
        return Resolution::Invalid;

    auto const [result, owner] = findFile(comment.explicitDocumentation->target, comment.location.file, files, false);
    if (owner != nullptr)
        attach(comment, {.locations = &owner->locations, .doc = &owner->doc});

    return result;
}

Resolution
attachNamed(Comment& comment, TargetIndex const& index)
{
    if (!comment.explicitDocumentation.has_value())
        return Resolution::Invalid;

    auto const& target = *comment.explicitDocumentation;
    auto selector = target.target;
    std::optional<Function> signature;
    if (target.kind == DocumentationTarget::Function && !isQualifiedName(selector)) {
        signature = detail::parseFunctionSelector(selector);
        if (not signature.has_value())
            return Resolution::Invalid;

        selector = signature->name;
    } else if (target.kind == DocumentationTarget::Variable) {
        auto name = readVariableSelector(selector);
        if (not name.has_value())
            return Resolution::Invalid;

        selector = std::move(*name);
    } else if (target.kind == DocumentationTarget::Macro) {
        auto const paren = selector.find('(');
        if (paren != std::string::npos)
            selector.resize(paren);
    }

    if (selector.empty())
        return Resolution::Invalid;

    auto const match = findNamed(
        index,
        SymbolSelector{selector},
        ScopeName{target.scope},
        SourceFile{comment.location.file},
        target.kind,
        signature,
        false,
        comment.location.start.byte
    );
    if (match.resolution == Resolution::Found)
        attach(comment, *match.candidate);

    return match.resolution;
}

using PageIndex = std::unordered_map<std::string_view, std::vector<AuthoredPage*>>;
using AnchorIndex = std::unordered_map<std::string_view, std::vector<std::pair<AuthoredPage*, AuthoredAnchor*>>>;
using MarkdownIndex = std::unordered_map<std::filesystem::path, AuthoredPage const*>;

void
resolveReference(
    DocumentationReference& reference,
    TargetIndex const& index,
    PageIndex const& pages,
    AnchorIndex const& anchors,
    MarkdownIndex const& markdown,
    std::vector<FileInfo>& files,
    std::string_view scope
)
{
    static constexpr auto kDocumentationReferenceNotFound = "Documentation reference not found";
    static constexpr auto kAmbiguousDocumentationReference = "Ambiguous documentation reference";
    static constexpr auto kUnsupportedDocumentationReference = "Unsupported documentation reference";

    if (reference.isCode || reference.isBold || reference.isEmphasis)
        return;

    reference.targetLocation.reset();
    reference.targetPage.reset();
    reference.targetAnchor.reset();
    reference.diagnostic.reset();

    auto const& target = reference.target;
    if (!reference.hasExplicitLabel)
        reference.label = target;

    if (!reference.isSubpage) {
        if (auto const found = anchors.find(target); found != anchors.end()) {
            if (found->second.size() != 1 || pages.contains(target)) {
                reference.diagnostic = std::format("Ambiguous authored anchor reference '{}'", target);
            } else {
                auto const& [page, anchor] = found->second.front();
                reference.targetLocation = anchor->location;
                if (page != nullptr && !page->diagnostic.has_value())
                    reference.targetPage = page->id;

                reference.targetAnchor = anchor->id;
                if (!reference.hasExplicitLabel && !anchor->title.empty())
                    reference.label = anchor->title;
            }

            return;
        }
    }

    if (auto const page = pages.find(target); page != pages.end()) {
        if (page->second.size() == 1) {
            auto const& destination = *page->second.front();
            reference.targetLocation = destination.location;
            reference.targetPage = target;
            if (!reference.hasExplicitLabel && !destination.title.empty())
                reference.label = destination.title;
        } else {
            reference.diagnostic = std::format("Ambiguous authored page reference '{}'", target);
        }

        return;
    }

    if (reference.isSubpage) {
        reference.diagnostic = std::format("Authored subpage not found '{}'", target);
        return;
    }

    if (!target.contains('(') && target.find_first_of(kRelativePathPrefix) != std::string::npos) {
        auto const [result, file] = findFile(target, reference.location.file, files, true);
        if (file != nullptr && !file->locations.empty()) {
            reference.targetLocation = file->locations.front();
            if (auto const article = markdown.find(reference.targetLocation->file.lexically_normal());
                article != markdown.end()) {
                reference.targetPage = article->second->id;
                reference.targetLocation = article->second->location;
                if (!reference.hasExplicitLabel)
                    reference.label = article->second->title;
            }
        } else if (result == Resolution::Ambiguous) {
            reference.diagnostic = std::format("Ambiguous documentation file reference '{}'", target);
        } else {
            reference.diagnostic = std::format("Documentation file reference not found '{}'", target);
        }

        return;
    }

    auto const match = findReferenceSymbol(
        index,
        SymbolSelector{target},
        ScopeName{scope},
        SourceFile{reference.location.file},
        reference.location.start.byte
    );
    auto const* location = match.candidate == nullptr ? nullptr : match.candidate->primary;
    if (match.resolution == Resolution::Found && location != nullptr) {
        reference.targetLocation = *location;
    } else {
        std::string_view description = kDocumentationReferenceNotFound;
        if (match.resolution == Resolution::Ambiguous) {
            description = kAmbiguousDocumentationReference;
        } else if (match.resolution == Resolution::Invalid) {
            description = kUnsupportedDocumentationReference;
        }

        reference.diagnostic = std::format("{} '{}'", description, target);
    }
}

bool
hasContent(Document const& doc)
{
    return doc.brief.has_value()
        || doc.description.has_value()
        || !doc.params.empty()
        || !doc.templateParams.empty()
        || !doc.examples.empty()
        || !doc.tags.empty()
        || !doc.seeAlso.empty()
        || !doc.briefAnchors.empty()
        || !doc.descriptionAnchors.empty()
        || !doc.images.empty()
        || std::ranges::any_of(doc.includedCode, [](auto const& include) { return include.code.has_value(); });
}

bool
isSnippetMarker(std::string_view line, std::string_view marker)
{
    static constexpr auto kLineCommentOpen = "//";
    static constexpr auto kBlockCommentOpen = "/*";
    static constexpr auto kHtmlCommentOpen = "<!--";
    static constexpr auto kCommentPrefixCharacters = " \t/!*";

    line.remove_prefix(std::min(line.find_first_not_of(kHorizontalWhitespace), line.size()));
    if (line.starts_with(kLineCommentOpen) || line.starts_with(kBlockCommentOpen)) {
        line.remove_prefix(2);
    } else if (line.starts_with(kHtmlCommentOpen)) {
        line.remove_prefix(4);
    } else if (line.starts_with('#')) {
        line.remove_prefix(1);
    } else {
        return false;
    }

    auto const start = line.find_first_not_of(kCommentPrefixCharacters);
    if (start == std::string_view::npos)
        return false;

    line.remove_prefix(start);
    while (line.starts_with('[')) {
        auto const end = line.find(']');
        if (end == std::string_view::npos)
            return false;

        if (line.substr(0, end + 1) == marker)
            return true;

        line.remove_prefix(end + 1);
        line.remove_prefix(std::min(line.find_first_not_of(kHorizontalWhitespace), line.size()));
    }

    return false;
}

std::optional<SourceRange>
includedRange(std::string_view text, std::filesystem::path const& path, IncludedCode& include)
{
    if (!include.block.has_value()) {
        auto const last = text.rfind('\n');
        return SourceRange{
            .file = path,
            .end = {
                .byte = text.size(),
                .line = static_cast<std::size_t>(std::ranges::count(text, '\n')) + 1,
                .column = last == std::string_view::npos ? text.size() + 1 : text.size() - last,
            },
        };
    }

    std::optional<SourcePosition> start;
    std::optional<SourcePosition> end;
    auto const marker = '[' + *include.block + ']';
    auto offset = 0uz;
    for (auto row = 1uz; offset < text.size(); ++row) {
        auto const newline = text.find('\n', offset);
        auto const lineEnd = newline == std::string_view::npos ? text.size() : newline;
        if (isSnippetMarker(text.substr(offset, lineEnd - offset), marker)) {
            if (end.has_value()) {
                include.diagnostic =
                    std::format("Snippet '{}' has more than two markers in '{}'", *include.block, include.file);
                return std::nullopt;
            }

            if (!start.has_value()) {
                start = SourcePosition{.byte = std::min(lineEnd + 1, text.size()), .line = row + 1};
            } else {
                end = SourcePosition{.byte = offset, .line = row};
            }
        }

        offset = lineEnd + 1;
    }

    if (!start.has_value() || !end.has_value()) {
        include.diagnostic = std::format("Snippet '{}' needs two markers in '{}'", *include.block, include.file);
        return std::nullopt;
    }

    return SourceRange{.file = path, .start = *start, .end = *end};
}

void
trimIncludedIndent(std::string& code)
{
    static constexpr auto kTrimWhitespace = " \t\r";

    auto common = std::string::npos;
    for (auto start = 0uz; start < code.size();) {
        auto const end = code.find('\n', start);
        auto const lineEnd = end == std::string::npos ? code.size() : end;
        auto const content = code.find_first_not_of(kTrimWhitespace, start);
        if (content != std::string::npos && content < lineEnd)
            common = std::min(common, content - start);

        start = lineEnd + static_cast<std::size_t>(end != std::string::npos);
    }

    if (common == std::string::npos || common == 0)
        return;

    std::string trimmed;
    for (auto start = 0uz; start < code.size();) {
        auto const end = code.find('\n', start);
        auto const lineEnd = end == std::string::npos ? code.size() : end;
        auto const indentation = code.find_first_not_of(kHorizontalWhitespace, start);
        auto const leading = (indentation == std::string::npos ? lineEnd : std::min(indentation, lineEnd)) - start;
        auto const removed = std::min(common, leading);
        trimmed.append(code, start + removed, lineEnd - start - removed);
        if (end != std::string::npos)
            trimmed += '\n';

        start = lineEnd + static_cast<std::size_t>(end != std::string::npos);
    }

    code = std::move(trimmed);
}

void
resolveIncludedCode(Context& context)
{
    std::unordered_map<std::filesystem::path, std::expected<std::string, std::string>> sources;
    visitDocumentation(context, [&](Document& doc, std::string_view) {
        for (auto& include : doc.includedCode) {
            if (!include.valid)
                continue;

            include.code.reset();
            include.targetLocation.reset();
            include.diagnostic.reset();
            auto const target = include.file == "this" ? std::filesystem::path{} : std::filesystem::path(include.file);
            auto const [result, file] = findFile(target, include.location.file, context.files, true);
            if (file == nullptr) {
                include.diagnostic = result == Resolution::Ambiguous
                    ? std::format("Ambiguous included source '{}'", include.file)
                    : std::format("Included source '{}' was not scanned", include.file);
                continue;
            }

            auto const path = std::filesystem::path(file->name);
            auto [entry, inserted] = sources.try_emplace(path);
            if (inserted)
                entry->second = util::readFileContents(path);

            auto const& text = entry->second;
            if (!text.has_value()) {
                include.diagnostic = std::format("Cannot read included source '{}': {}", include.file, text.error());
                continue;
            }

            include.targetLocation = includedRange(*text, path, include);
            if (include.targetLocation.has_value()) {
                auto const& range = *include.targetLocation;
                include.code = text->substr(range.start.byte, range.end.byte - range.start.byte);
                if (include.trimLeft)
                    trimIncludedIndent(*include.code);
            }
        }
    });
}

void
appendDescription(Document& effective, Document const& source)
{
    static constexpr auto kParagraphSeparator = "\n\n";

    if (!source.description.has_value())
        return;

    auto offset = 0uz;
    if (effective.description.has_value()) {
        *effective.description += kParagraphSeparator;
        offset = effective.description->size();
        *effective.description += *source.description;
    } else {
        effective.description = source.description;
        effective.locations.description = source.locations.description;
    }

    auto const shifted = [&](auto item) {
        item.offset += offset;
        return item;
    };
    auto const placed = [](auto const& item) { return item.offset.has_value(); };
    auto const shiftedPlaced = [&](auto item) {
        *item.offset += offset;
        return item;
    };
    effective.descriptionReferences.append_range(source.descriptionReferences | std::views::transform(shifted));
    effective.descriptionAnchors.append_range(source.descriptionAnchors | std::views::transform(shifted));
    effective.images.append_range(source.images | std::views::filter(placed) | std::views::transform(shiftedPlaced));
    effective.includedCode
        .append_range(source.includedCode | std::views::filter(placed) | std::views::transform(shiftedPlaced));
}

void
appendCopiedTags(Document& effective, Document const& source)
{
    static constexpr auto kReturn = "return";

    for (auto const& [name, description] : source.params) {
        if (!effective.params.try_emplace(name, description).second)
            continue;

        if (auto const references = source.paramReferences.find(name); references != source.paramReferences.end())
            effective.paramReferences.insert(*references);

        if (auto const location = source.locations.params.find(name); location != source.locations.params.end())
            effective.locations.params.insert(*location);

        if (auto const direction = source.parameterDirections.find(name); direction != source.parameterDirections.end())
            effective.parameterDirections.insert(*direction);
    }

    for (auto const& [name, description] : source.templateParams) {
        if (effective.templateParams.try_emplace(name, description).second) {
            if (auto const references = source.templateParamReferences.find(name);
                references != source.templateParamReferences.end())
                effective.templateParamReferences.insert(*references);

            if (auto const location = source.locations.templateParams.find(name);
                location != source.locations.templateParams.end())
                effective.locations.templateParams.insert(*location);
        }
    }

    for (auto const [index, tag] : std::views::enumerate(source.tags)) {
        if ((tag.kind == kReturn || !tag.name.empty())
            && std::ranges::any_of(effective.tags, [&](auto const& existing) {
                   return existing.kind == tag.kind && existing.name == tag.name;
               }))
            continue;

        effective.tags.push_back(tag);
        effective.tagReferences.push_back(
            index < source.tagReferences.size() ? source.tagReferences[index] : std::vector<DocumentationReference>{}
        );
    }

    effective.examples.append_range(source.examples);
    effective.locations.examples.append_range(source.locations.examples);
    effective.seeAlso.append_range(source.seeAlso);
    auto const unplaced = [](auto const& item) { return !item.offset.has_value(); };
    effective.images.append_range(source.images | std::views::filter(unplaced));
    effective.includedCode.append_range(source.includedCode | std::views::filter(unplaced));
}

void
resolveCopies(Context& context, TargetIndex const& index, PageIndex const& pages)
{
    static constexpr auto kDocumentationCopyTargetNotFound = "Documentation copy target not found";
    static constexpr auto kAmbiguousDocumentationCopyTarget = "Ambiguous documentation copy target";
    static constexpr auto kInvalidDocumentationCopyTarget = "Invalid documentation copy target";
    static constexpr auto kDocumentationCopyTargetHasNoDocumentation = "Documentation copy target has no documentation";

    using detail::CopyState;
    std::unordered_map<Document*, detail::CopyEntry> entries;
    visitDocumentation(context, [&](Document& doc, std::string_view scope) {
        doc.resolvedCopy.reset();
        if (!doc.copyDirectives.empty())
            entries.emplace(&doc, detail::CopyEntry{.scope = scope});
    });

    auto locate = [&](DocumentationCopy& copy, std::string_view scope) -> Document* {
        auto const& target = copy.target;
        auto const match = findSymbol(
            index,
            SymbolSelector{target},
            ScopeName{scope},
            SourceFile{copy.location.file},
            false,
            copy.location.start.byte
        );
        // Copy resolution recurses through the mutable source document.
        Document* source = nullptr;  // NOLINT(misc-const-correctness)
        auto result = match.resolution;
        if (match.candidate != nullptr) {
            auto& doc = *match.candidate->doc;
            if (doc.has_value())
                source = &*doc;
        } else if (result == Resolution::Missing) {
            if (auto const found = pages.find(target); found != pages.end()) {
                result = found->second.size() == 1 ? Resolution::Found : Resolution::Ambiguous;
                if (result == Resolution::Found)
                    source = &found->second.front()->doc;
            } else if (target.find_first_of(kRelativePathPrefix) != std::string::npos && !target.contains('(')) {
                auto const [status, file] = findFile(target, copy.location.file, context.files, true);
                result = status;
                if (file != nullptr && file->doc.has_value())
                    source = &*file->doc;
            }
        }

        if (source == nullptr) {
            std::string_view message = kDocumentationCopyTargetNotFound;
            if (result == Resolution::Ambiguous) {
                message = kAmbiguousDocumentationCopyTarget;
            } else if (result == Resolution::Invalid) {
                message = kInvalidDocumentationCopyTarget;
            } else if (result == Resolution::Found) {
                message = kDocumentationCopyTargetHasNoDocumentation;
            }

            copy.diagnostic = std::format("{} '{}'", message, target);
        }

        return source;
    };

    auto const resolve = [&](auto&& self, Document& local) -> bool {
        auto const entry = entries.find(&local);
        if (entry == entries.end() || entry->second.state == CopyState::Resolved)
            return true;

        auto& state = entry->second.state;
        if (state == CopyState::Visiting || state == CopyState::Cyclic)
            return false;

        state = CopyState::Visiting;
        Document effective = local;
        effective.copyDirectives.clear();
        effective.description.reset();
        effective.descriptionReferences.clear();
        effective.locations.description.reset();
        std::erase_if(effective.images, [](auto const& image) { return image.offset.has_value(); });
        std::erase_if(effective.includedCode, [](auto const& include) { return include.offset.has_value(); });
        bool localDescriptionAppended = false;
        bool cyclic = false;
        for (auto& copy : local.copyDirectives) {
            copy.targetLocation.reset();
            copy.diagnostic.reset();
            if (!localDescriptionAppended
                && local.locations.description.has_value()
                && local.locations.description->start.byte < copy.location.start.byte) {
                appendDescription(effective, local);
                localDescriptionAppended = true;
            }

            auto* source = locate(copy, entry->second.scope);
            if (source == nullptr)
                continue;

            if (!self(self, *source)) {
                cyclic = true;
                copy.diagnostic = std::format("Cyclic documentation copy '{}'", copy.target);
                continue;
            }

            auto const& donor = source->resolvedCopy ? *source->resolvedCopy : *source;
            if (!hasContent(donor)) {
                copy.diagnostic = std::format("Documentation copy target has no documentation '{}'", copy.target);
                continue;
            }

            copy.targetLocation = source->location;
            if (copy.kind != DocumentationCopyKind::Details && !effective.brief.has_value()) {
                effective.brief = donor.brief;
                effective.briefReferences = donor.briefReferences;
                effective.briefAnchors = donor.briefAnchors;
                effective.locations.brief = donor.locations.brief;
            }

            if (copy.kind != DocumentationCopyKind::Brief) {
                appendDescription(effective, donor);
                appendCopiedTags(effective, donor);
            }
        }

        if (!localDescriptionAppended)
            appendDescription(effective, local);

        local.resolvedCopy = std::make_shared<Document>(std::move(effective));
        state = cyclic ? CopyState::Cyclic : CopyState::Resolved;
        return !cyclic;
    };
    visitDocumentation(context, [&](Document& doc, std::string_view) {
        if (entries.contains(&doc))
            resolve(resolve, doc);
    });
}

void
resolveSubpages(std::vector<AuthoredPage>& allPages, PageIndex const& pages)
{
    for (auto& parent : allPages) {
        if (parent.diagnostic.has_value())
            continue;

        for (auto& link : parent.doc.descriptionReferences) {
            if (!link.isSubpage || not link.targetPage.has_value())
                continue;

            auto& child = *pages.at(*link.targetPage).front();
            auto ancestor = &parent;
            while (ancestor != &child && ancestor->parentPage.has_value())
                ancestor = pages.at(*ancestor->parentPage).front();

            if (ancestor == &child || child.isMainPage) {
                link.diagnostic = std::format("Cyclic or invalid authored subpage '{}'", child.id);
            } else if (child.parentPage.has_value() && *child.parentPage != parent.id) {
                link.diagnostic = std::format("Authored subpage '{}' already has a parent", child.id);
            } else {
                child.parentPage = parent.id;
                continue;
            }

            link.targetPage.reset();
            link.targetLocation.reset();
        }
    }
}

void
attachExplicitDocumentation(Context& context, TargetIndex const& index)
{
    static constexpr auto kDocumentationTargetNotFound = "Documentation target not found";
    static constexpr auto kAmbiguousDocumentationTarget = "Ambiguous documentation target";
    static constexpr auto kUnsupportedDocumentationSelector = "Unsupported documentation selector";

    for (auto& comment : context.comments) {
        if (comment.is_assigned || not comment.explicitDocumentation.has_value())
            continue;

        auto const& target = *comment.explicitDocumentation;
        auto const result =
            target.kind == DocumentationTarget::File ? attachFile(comment, context.files) : attachNamed(comment, index);
        if (result == Resolution::Found) {
            comment.attachmentDiagnostic.reset();
        } else {
            std::string_view description = kDocumentationTargetNotFound;
            if (result == Resolution::Ambiguous) {
                description = kAmbiguousDocumentationTarget;
            } else if (result == Resolution::Invalid) {
                description = kUnsupportedDocumentationSelector;
            }

            comment.attachmentDiagnostic = std::format("{} '{}'", description, target.target);
        }
    }
}

void
resolveDocumentLinks(
    Context& context,
    TargetIndex const& index,
    PageIndex const& pages,
    AnchorIndex const& anchors,
    MarkdownIndex const& markdown
)
{
    visitDocumentation(context, [&](Document& doc, std::string_view scope) {
        for (auto* references : {&doc.briefReferences, &doc.descriptionReferences, &doc.seeAlso}) {
            for (auto& reference : *references)
                resolveReference(reference, index, pages, anchors, markdown, context.files, scope);
        }

        for (auto* descriptions : {&doc.paramReferences, &doc.templateParamReferences}) {
            for (auto& [name, references] : *descriptions) {
                for (auto& reference : references) {
                    resolveReference(reference, index, pages, anchors, markdown, context.files, scope);
                }
            }
        }

        for (auto& references : doc.tagReferences) {
            for (auto& reference : references)
                resolveReference(reference, index, pages, anchors, markdown, context.files, scope);
        }
    });
    resolveSubpages(context.pages, pages);
}

}  // namespace

void
resolveDocumentation(Context& context)
{
    static constexpr auto kDuplicateAuthoredPage = "Duplicate authored page";
    static constexpr auto kDoubleHyphen = "--";
    static constexpr auto kIdentifierCharacters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    static constexpr auto kInvalidAuthoredAnchorID = "Invalid authored anchor ID";

    PageIndex pages;
    AnchorIndex anchors;
    MarkdownIndex markdown;
    for (auto& page : context.pages) {
        page.parentPage.reset();
        // Resolution can run again after contexts are merged.
        if (page.diagnostic.has_value() && page.diagnostic->starts_with(kDuplicateAuthoredPage))
            page.diagnostic.reset();

        if (not page.diagnostic.has_value())
            pages[page.id].push_back(&page);

        for (auto& anchor : page.anchors) {
            anchor.diagnostic.reset();
            if (anchor.id.empty()
                || anchor.id.starts_with('-')
                || anchor.id.ends_with('-')
                || anchor.id.contains(kDoubleHyphen)
                || anchor.id.find_first_not_of(kIdentifierCharacters) != std::string::npos) {
                anchor.diagnostic = kInvalidAuthoredAnchorID;
            } else {
                anchors[anchor.id].emplace_back(&page, &anchor);
            }
        }
    }

    visitDocumentation(context, [&](Document& doc, std::string_view) {
        for (auto* entries : {&doc.briefAnchors, &doc.descriptionAnchors}) {
            for (auto& anchor : *entries) {
                anchor.diagnostic.reset();
                if (anchor.id.empty()
                    || anchor.id.starts_with('-')
                    || anchor.id.ends_with('-')
                    || anchor.id.contains(kDoubleHyphen)
                    || anchor.id.find_first_not_of(kIdentifierCharacters) != std::string::npos) {
                    anchor.diagnostic = kInvalidAuthoredAnchorID;
                } else {
                    anchors[anchor.id].emplace_back(nullptr, &anchor);
                }
            }
        }
    });
    for (auto const& [id, entries] : anchors) {
        if (entries.size() > 1 || pages.contains(id)) {
            for (auto const& [page, anchor] : entries)
                anchor->diagnostic = std::format("Duplicate authored anchor ID '{}'", id);
        }
    }

    for (auto const& [id, entries] : pages) {
        if (entries.size() > 1) {
            for (auto* page : entries)
                page->diagnostic = std::format("Duplicate authored page ID '{}'", id);
        }
    }

    for (auto const& page : context.pages) {
        if (page.isMarkdown && !page.diagnostic.has_value())
            markdown.emplace(page.location.file.lexically_normal(), &page);
    }

    bool hasReferencesToResolve = false;
    bool hasCopiesToResolve = false;
    bool hasIncludesToResolve = false;
    auto inspectDocument = [&](Document const& doc) {
        hasReferencesToResolve |=
            !doc.briefReferences.empty() || !doc.descriptionReferences.empty() || !doc.seeAlso.empty();
        auto const isNonEmpty = [](auto const& references) { return !references.empty(); };
        hasReferencesToResolve |= std::ranges::any_of(doc.paramReferences | std::views::values, isNonEmpty)
            || std::ranges::any_of(doc.templateParamReferences | std::views::values, isNonEmpty)
            || std::ranges::any_of(doc.tagReferences, isNonEmpty);

        hasCopiesToResolve |= !doc.copyDirectives.empty();
        hasIncludesToResolve |= !doc.includedCode.empty();
    };
    visitDocumentation(context, [&](Document const& doc, std::string_view) { inspectDocument(doc); });
    std::unordered_set<DocumentationTarget> requested;
    for (auto const& comment : context.comments) {
        if (!comment.is_assigned && comment.explicitDocumentation.has_value()) {
            auto const& target = *comment.explicitDocumentation;
            requested.insert(target.kind);
            if (target.doc.has_value())
                inspectDocument(*target.doc);
        }
    }

    auto const requiresSymbolIndex = hasReferencesToResolve || hasCopiesToResolve;
    if (requested.empty() && !requiresSymbolIndex && !hasIncludesToResolve)
        return;

    // Resolve names against the complete merged context before attaching detached comments.
    auto const index = [&] {
        core::profile::Timer const timer("doc: target index");
        return buildTargetIndex(context, requiresSymbolIndex, requested);
    }();
    {
        core::profile::Timer const timer("doc: explicit attachment");
        attachExplicitDocumentation(context, index);
    }
    if (hasReferencesToResolve) {
        core::profile::Timer const timer("doc: resolve links");
        resolveDocumentLinks(context, index, pages, anchors, markdown);
    }

    if (hasIncludesToResolve) {
        core::profile::Timer const timer("doc: included code");
        resolveIncludedCode(context);
    }

    if (hasCopiesToResolve) {
        core::profile::Timer const timer("doc: copies");
        resolveCopies(context, index, pages);
    }
}

}  // namespace vibe
