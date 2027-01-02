#pragma once

#include "core/types.hpp"
#include "util/string_hash.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vibe {

/**
 * @brief Tells whether the declarations that some text can refer to are still the same.
 *
 * Code refers to other files by name. So an answer about a file, such as the type of an expression, can only change when
 * a declaration changes whose name is in the file, or in a declaration that is reached this way: a call leads to a
 * function, its return type to an alias, and the alias to a class. A digest covers all of them, and also what code uses
 * without naming it, such as `operator*` and using-directives.
 *
 * Namesakes count as one, whatever their scope. Locations, documentation, and function bodies do not count.
 */
class DeclarationDigests {
public:
    /**
     * @brief Collects the declarations by name.
     *
     * @param context The merged context of the project
     */
    explicit DeclarationDigests(Context const& context);

    /**
     * @brief Digests every declaration that a text can refer to.
     *
     * Several threads may call this at once.
     *
     * @param text The text of a file
     * @return The digest; the same in every process as long as the declarations are the same
     */
    [[nodiscard]] std::uint64_t
    of(std::string_view text) const;

private:
    struct Name {
        std::uint64_t digest{};
        std::vector<std::size_t> references;
    };

    std::size_t
    idOf(std::string_view name);

    [[nodiscard]] std::vector<std::size_t>
    idsIn(std::string_view text) const;

    [[nodiscard]] std::optional<std::size_t>
    ownerId(std::string_view owner) const;

    std::unordered_map<std::string, std::size_t, util::StringHash, std::equal_to<>> ids_;
    std::vector<Name> names_;
    std::vector<std::size_t> unnamedUses_;
    std::map<std::string, std::size_t> operators_;
    std::uint64_t directives_{};
};

}  // namespace vibe
