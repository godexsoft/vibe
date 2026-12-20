#pragma once

#include <sol/table.hpp>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vibe::lua {

/**
 * @brief One replacement of a half-open byte range in an original source file.
 */
struct FixitEdit {
    /**
     * @brief The source file to change.
     */
    std::filesystem::path file;

    /**
     * @brief The first byte to replace.
     */
    std::size_t start{};

    /**
     * @brief The first byte after the replaced range.
     */
    std::size_t end{};

    /**
     * @brief The replacement text.
     */
    std::string text;

    /**
     * @brief Original text supplied by a node-based helper, if any.
     */
    std::optional<std::string> expected;
};

/**
 * @brief Edits that a spell proposes as one fix.
 */
struct Fixit {
    /**
     * @brief A short description for review.
     */
    std::string title;

    /**
     * @brief The edits belonging to the fix.
     */
    std::vector<FixitEdit> edits;
};

/**
 * @brief Fixes registered during one spell execution.
 */
class FixitSession {
public:
    /**
     * @brief Registers a fix and captures the source it targets.
     * @param spec The Lua fix specification
     */
    void
    add(sol::table const& spec);

    /**
     * @brief Validates and previews or applies all registered fixes.
     * @param mode `preview`, `apply`, or empty for no action
     * @return Success, or the first conflict or write error
     */
    [[nodiscard]] std::expected<void, std::string>
    finish(std::string const& mode) const;

    /**
     * @brief Lists the registered fixes.
     * @return The grouped fixes in registration order
     */
    [[nodiscard]] std::vector<Fixit> const&
    fixes() const;

    /**
     * @brief Applies selected fixes using the same validation as `fix=apply`.
     * @param ids One-based positions in fixes()
     * @return Success, or an unknown ID, the first conflict, or a write error
     */
    [[nodiscard]] std::expected<void, std::string>
    applySelected(std::vector<std::size_t> const& ids) const;

    /**
     * @brief Clears fixes and their source snapshots before a fresh lint run.
     */
    void
    clear();

private:
    std::vector<Fixit> fixes_;
    std::map<std::filesystem::path, std::string> originals_;
};

}  // namespace vibe::lua
