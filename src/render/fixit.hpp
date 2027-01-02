#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace vibe::render {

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

}  // namespace vibe::render
