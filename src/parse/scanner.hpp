#pragma once

#include "core/types.hpp"
#include "util/string_hash.hpp"

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ts {

class Node;
class Tree;

}  // namespace ts

namespace vibe {
namespace detail {

class ScopeManager;
class ScannerCommand;

}  // namespace detail

/**
 * @brief Extracts a Context from one C++ source file.
 *
 * @code{.cpp}
 * // vibe: compile
 * vibe::Scanner scanner{vibe::SourceText{"int answer() { return 42; }"}};
 * [[maybe_unused]] auto context = scanner.scan().value();
 * @endcode
 *
 * @ingroup vibe_cpp_api
 */
class Scanner {
public:
    /**
     * @brief Creates a scanner for a source.
     *
     * @param source The C++ source text
     * @param path The file the source was read from, recorded in source locations
     */
    explicit Scanner(SourceText source, std::filesystem::path path = {});

    /**
     * @brief Destroys the scanner.
     */
    ~Scanner();

    Scanner(Scanner&&) noexcept;
    /**
     * @brief Moves a scanner.
     *
     * @return This scanner
     */
    Scanner&
    operator=(Scanner&&) noexcept;

    /**
     * @brief Parses the source and extracts its entities and documentation.
     *
     * @param resolution Whether to resolve documentation now or leave it for after merging
     * @return The extracted context, or a description of the failure
     */
    std::expected<Context, std::string>
    scan(DocumentationResolution resolution = DocumentationResolution::Immediate);

    /**
     * @brief Extracts the context from a syntax tree already parsed from this scanner's source.
     *
     * @param tree The tree of the source the scanner was created with
     * @param resolution Whether to resolve documentation references now or leave them for the merge
     * @return The extracted context or an error message
     */
    std::expected<Context, std::string>
    scan(ts::Tree const& tree, DocumentationResolution resolution);

private:
    void
    registerCommands();

    std::expected<Context, std::string>
    collect(ts::Node const& root, DocumentationResolution resolution);

    std::expected<void, std::string>
    dispatch(ts::Node const& node, std::string_view source, Context& ctx, detail::ScopeManager& scopeManager);

    SourceText source_;
    std::filesystem::path path_;
    std::unordered_map<std::string, std::unique_ptr<detail::ScannerCommand>, util::StringHash, std::equal_to<>>
        commands_;
};

}  // namespace vibe
