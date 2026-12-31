#include "context/detail/direct_lookup.hpp"

#include "context/callable_identity.hpp"
#include "context/symbol_resolver.hpp"
#include "context/type_identity.hpp"
#include "core/constants.hpp"
#include "core/types.hpp"

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vibe::symbol_resolution::detail {
namespace {

constexpr auto kScopeDelimiter = constants::kNamespaceDelimiter;

std::string
selectorIdentity(Function const& selector, std::string_view qualifiedName, TargetIndex const& index)
{
    auto qualifiedSelector = selector;
    qualifiedSelector.name = std::string(qualifiedName);

    return index.types.has_value()
        ? callable_identity::canonicalKey(qualifiedSelector, *index.types)
        : callable_identity::signatureKey(qualifiedSelector);
}

bool
matchesSignature(
    Candidate const& candidate,
    Function const& selector,
    std::string_view qualifiedName,
    std::string const& selectorKey,
    TargetIndex const& index
)
{
    if (candidate.identityKey == selectorKey)
        return true;

    auto const scope = type_identity::enclosingScope(qualifiedName);

    if (candidate.isConst != selector.isConst
        || candidate.qualifiers->isVolatile != selector.qualifiers.isVolatile
        || candidate.qualifiers->refQualifier != selector.qualifiers.refQualifier
        || candidate.qualifiers->isVariadic != selector.qualifiers.isVariadic)
        return false;

    if (selector.qualifiers.isTemplate) {
        if (!candidate.qualifiers->isTemplate
            || !callable_identity::hasSameTemplateShape(*candidate.templateParameters, selector.templateParams))
            return false;
    }

    if (!selector.qualifiers.requiresClauses.empty()
        && candidate.qualifiers->requiresClauses != selector.qualifiers.requiresClauses)
        return false;

    return std::ranges::equal(
        *candidate.parameters, selector.parameters, [&](Parameter const& lhs, Parameter const& rhs) {
            return lhs.type == rhs.type
                || (index.types.has_value()
                    && index.types->parameterType(
                           type_identity::TypeSpelling{lhs.type}, ScopeName{scope}, *candidate.templateParameters
                       )
                        == index.types->parameterType(
                            type_identity::TypeSpelling{rhs.type}, ScopeName{scope}, selector.templateParams
                        ));
        }
    );
}

}  // namespace

Match
findNamedDirect(
    TargetIndex const& index,
    std::string_view selector,
    std::string_view scope,
    std::filesystem::path const& file,
    std::optional<DocumentationTarget> kind,
    std::optional<Function> const& signature,
    bool preferRecordName
)
{
    if (selector.empty())
        return {.resolution = Resolution::Invalid};

    auto const absolute = selector.starts_with(kScopeDelimiter);
    if (absolute || kind == DocumentationTarget::Macro)
        scope = {};

    for (;;) {
        auto const parent = type_identity::lastScopeSeparator(scope);

        // A bare injected class name refers to the type, even when constructors share its name.
        if (preferRecordName
            && !kind.has_value()
            && !signature.has_value()
            && parent != std::string_view::npos
            && selector == scope.substr(parent + kScopeDelimiter.size())) {
            if (auto const records = index.names.find(DocumentationTarget::Record); records != index.names.end()) {
                if (auto const record = records->second.find(scope); record != records->second.end())
                    return {.resolution = Resolution::Found, .candidate = &record->second.front()};
            }
        }

        auto const name = absolute ? std::string(selector) : std::format("{}{}{}", scope, kScopeDelimiter, selector);
        std::vector<std::pair<DocumentationTarget, Candidate const*>> matching;
        std::string selectorKey;  // Computed once per name; a key is never empty.
        bool foundName = false;
        for (auto const& [candidateKind, names] : index.names) {
            if ((kind && candidateKind != *kind) || (signature && candidateKind != DocumentationTarget::Function))
                continue;

            auto const macro = candidateKind == DocumentationTarget::Macro;
            if (macro && (absolute || !scope.empty() || selector.contains(kScopeDelimiter)))
                continue;

            auto const found = macro ? names.find(selector) : names.find(name);
            if (found == names.end())
                continue;

            foundName = true;
            if (signature && selectorKey.empty())
                selectorKey = selectorIdentity(*signature, name, index);

            for (auto const& entry : found->second) {
                if (!signature || matchesSignature(entry, *signature, name, selectorKey, index))
                    matching.emplace_back(candidateKind, &entry);

                if (candidateKind == DocumentationTarget::Record
                    || candidateKind == DocumentationTarget::Concept
                    || candidateKind == DocumentationTarget::Enumeration
                    || candidateKind == DocumentationTarget::Namespace)
                    break;  // Multiple declarations of the same named type can occur in a
                            // source-only context.
            }
        }

        if (foundName) {
            if (matching.empty())
                return {.resolution = Resolution::Missing};

            auto const candidateKind = matching.front().first;
            if (matching.size() > 1
                && !file.empty()
                && (candidateKind == DocumentationTarget::Macro || candidateKind == DocumentationTarget::Variable)
                && std::ranges::all_of(matching, [&](auto const& item) { return item.first == candidateKind; })) {
                std::erase_if(matching, [&](auto const& item) {
                    return std::ranges::none_of(*item.second->locations, [&](SourceRange const& location) {
                        return location.file == file;
                    });
                });
            }

            if (matching.size() != 1)
                return {.resolution = Resolution::Ambiguous};

            return {.resolution = Resolution::Found, .candidate = matching.front().second};
        }

        if (parent == std::string_view::npos)
            break;

        scope = scope.substr(0, parent);
    }

    return {.resolution = Resolution::Missing};
}

}  // namespace vibe::symbol_resolution::detail
