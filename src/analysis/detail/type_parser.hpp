#pragma once

#include "analysis/type_ref.hpp"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace vibe::analysis::detail {

/**
 * @brief Parses a tokenized C++ type spelling without requiring a full compiler.
 */
class TypeParser {
public:
    explicit TypeParser(std::vector<std::string_view> tokens);
    ~TypeParser();

    TypeParser(TypeParser const&) = delete;
    TypeParser&
    operator=(TypeParser const&) = delete;

    std::optional<TypeRef>
    parseAll();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief Splits a type spelling into identifiers, numbers, and punctuation; `>>` becomes two tokens.
 */
std::vector<std::string_view>
tokenize(std::string_view text);

}  // namespace vibe::analysis::detail
