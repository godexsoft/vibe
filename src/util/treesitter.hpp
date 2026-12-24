#pragma once

#include "util/treesitter_node.hpp"

#include <tree_sitter/api.h>

#include <cstdint>
#include <memory>
#include <string_view>

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
/**
 * @brief The C++ grammar linked from tree-sitter-cpp.
 *
 * @return The statically allocated grammar
 */
TSLanguage const*
tree_sitter_cpp();

/**
 * @brief The doc comment grammar linked from tree-sitter-doxygen.
 *
 * @return The statically allocated grammar
 */
TSLanguage const*
tree_sitter_doxygen();
}
// NOLINTEND(readability-identifier-naming)

namespace ts {

/**
 * @brief Returns the C++ grammar.
 *
 * @return A handle to the C++ grammar
 */
[[nodiscard]] inline Language
cppLanguage()
{
    return Language(tree_sitter_cpp());
}

/**
 * @brief Returns the doc comment grammar.
 *
 * @return A handle to the doc comment grammar
 */
[[nodiscard]] inline Language
docCommentLanguage()
{
    return Language(tree_sitter_doxygen());
}

/**
 * @brief An owning handle to a parsed syntax tree.
 * @ingroup vibe_treesitter
 */
class Tree {
public:
    /**
     * @brief Creates an empty handle that owns no tree.
     */
    Tree()
        : tree_(nullptr, ts_tree_delete)
    {
    }

    /**
     * @brief Takes ownership of a parsed tree.
     *
     * @param tree The tree to own, or null
     */
    explicit Tree(TSTree* tree)
        : tree_(tree, ts_tree_delete)
    {
    }

    Tree(Tree&&) noexcept = default;
    Tree&
    operator=(Tree&&) noexcept = default;

    /**
     * @brief Returns the underlying tree without releasing ownership.
     *
     * @return The tree, or null
     */
    [[nodiscard]] TSTree*
    raw() const
    {
        return tree_.get();
    }

    /**
     * @brief Checks whether the handle owns a tree.
     *
     * @return Whether a tree is present
     */
    [[nodiscard]] bool
    hasTree() const
    {
        return tree_ != nullptr;
    }

    /**
     * @brief Returns the root of the tree.
     *
     * @return The root node; the tree must be valid and outlive it
     */
    [[nodiscard]] Node
    rootNode() const
    {
        return Node(ts_tree_root_node(tree_.get()));
    }

private:
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree_;
};

/**
 * @brief A Tree-sitter parser that can be reused for several sources.
 * @ingroup vibe_treesitter
 */
class Parser {
public:
    /**
     * @brief Creates a parser with no language set.
     */
    Parser()
        : parser_(ts_parser_new(), ts_parser_delete)
    {
    }

    Parser(Parser const&) = delete;
    Parser&
    operator=(Parser const&) = delete;

    Parser(Parser&&) noexcept = default;
    Parser&
    operator=(Parser&&) noexcept = default;

    /**
     * @brief Parses source text with a grammar.
     *
     * @param source The text to parse; nodes of the result refer to its byte offsets
     * @param language The grammar to parse with
     * @return The tree, which is invalid if parsing was cancelled
     */
    Tree
    parseString(std::string_view source, Language const& language)
    {
        ts_parser_set_language(parser_.get(), language.raw());

        return Tree(
            ts_parser_parse_string(parser_.get(), nullptr, source.data(), static_cast<uint32_t>(source.length()))
        );
    }

private:
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser_;
};

}  // namespace ts
