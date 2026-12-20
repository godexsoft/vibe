#pragma once

#include "core/types.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vibe::detail {

/**
 * @brief Tracks the scopes enclosing the scan position, to qualify names and give members their access.
 */
class ScopeManager {
public:
    /**
     * @brief The kind of an open scope.
     */
    enum class ScopeType { Namespace, Class, Struct, Union, Enum };

    /**
     * @brief An open scope, the byte range it covers, and the access in effect.
     *
     * An anonymous union also keeps its location.
     */
    struct ScopeItem {
        ScopeType type;
        std::string name;
        std::size_t start;
        std::size_t end;
        std::string access;
        std::optional<SourceRange> anonymousUnion;
    };

    void
    pushScope(ScopeType type, std::string name, std::size_t start, std::size_t end);

    void
    pushAnonymousUnion(SourceRange location);

    [[nodiscard]] std::optional<SourceRange>
    currentAnonymousUnion() const;

    void
    popScope();

    void
    exitScopesIfNeeded(std::size_t currentPos);

    [[nodiscard]] std::string
    getQualifiedName(std::string const& name) const;

    [[nodiscard]] std::string
    qualify(std::string_view name) const;

    [[nodiscard]] std::string
    getCurrentNamespace() const;

    [[nodiscard]] std::string
    getQualifiedCurrentNamespace() const;

    [[nodiscard]] std::optional<std::string>
    getCurrentClass() const;

    [[nodiscard]] bool
    isInsideClassOrStruct() const;

    void
    setAccess(std::string access);

    [[nodiscard]] std::string
    currentAccess() const;

    [[nodiscard]] std::vector<ScopeItem> const&
    scopes() const;

    void
    setMemberGroup(std::size_t declaration, SourceRange group);

    [[nodiscard]] std::optional<SourceRange>
    memberGroup(std::size_t declaration) const;

private:
    std::vector<ScopeItem> scopes_;
    std::unordered_map<std::size_t, SourceRange> memberGroups_;
};

}  // namespace vibe::detail
