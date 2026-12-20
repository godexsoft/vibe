#pragma once

#include "core/types.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vibe::detail {

/**
 * @brief Namespace aliases from all inputs, keyed by qualified alias name, and the scanned namespaces.
 */
struct NamespaceAliases {
    std::unordered_map<std::string, std::vector<Context::ScopeBinding const*>> byName;
    std::unordered_set<std::string> namespaces;
};

/**
 * @brief Where a merged callable is stored, and which occurrence its displayed spelling comes from.
 */
struct CallableEntry {
    /**
     * @brief Position in the merged callable list.
     */
    std::size_t position{};

    /**
     * @brief Whether the spelling's occurrence is documented.
     */
    bool documented{};

    /**
     * @brief Whether the spelling's occurrence is declared inside its class, using the class's own parameter names.
     */
    bool inClass{};

    /**
     * @brief File of the spelling's occurrence.
     */
    std::filesystem::path file;

    /**
     * @brief Start byte of the spelling's occurrence.
     */
    std::size_t byte{};
};

using CallableIndex = std::unordered_map<std::string, CallableEntry>;

/**
 * @brief The merged context and, per entity kind, where each canonical key is stored in it.
 */
struct MergeState {
    Context context;
    std::unordered_map<std::string, std::size_t> namespaces;
    std::unordered_map<std::string, std::size_t> classes;
    std::unordered_map<std::string, std::size_t> structs;
    std::unordered_map<std::string, std::size_t> unions;
    std::unordered_map<std::string, std::size_t> concepts;
    std::unordered_map<std::string, std::size_t> enums;
    std::unordered_map<std::string, std::size_t> aliases;
    std::unordered_map<std::string, std::size_t> variables;
    std::unordered_map<std::string, std::size_t> files;
    std::unordered_map<std::string, std::size_t> macros;
    std::unordered_map<std::string, std::size_t> modules;
    CallableIndex functions;
    CallableIndex memberFunctions;
};

/**
 * @brief A member group's documentation donor, the earliest documented member, and the members that inherit from it.
 */
struct MemberGroupDocs {
    Document const* donor{};
    std::size_t donorByte{};
    std::vector<std::optional<Document>*> undocumented;
};

}  // namespace vibe::detail
