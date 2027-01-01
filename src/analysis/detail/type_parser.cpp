#include "analysis/detail/type_parser.hpp"

#include "analysis/type_ref.hpp"

#include <cctype>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vibe::analysis::detail {
namespace {

constexpr auto kScopeSeparator = "::";
constexpr auto kRvalueReference = "&&";
constexpr auto kEllipsis = "...";
constexpr auto kOpenParenthesis = "(";
constexpr auto kCloseParenthesis = ")";
constexpr auto kOpenAngleBracket = "<";
constexpr auto kPointerMarker = "*";
constexpr auto kReferenceMarker = "&";
constexpr auto kOpenBracket = "[";
constexpr auto kCloseBracket = "]";
constexpr auto kComma = ",";
constexpr auto kCloseAngleBracket = ">";

bool
isIdentifierChar(char ch)
{
    return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_' || ch == '$';
}

}  // namespace

std::vector<std::string_view>
tokenize(std::string_view text)
{
    static constexpr auto kLineCommentOpen = "//";
    static constexpr auto kBlockCommentOpen = "/*";
    static constexpr auto kBlockCommentClose = "*/";
    static constexpr auto kArrowOperator = "->";

    std::vector<std::string_view> tokens;
    std::size_t index = 0;
    while (index < text.size()) {
        auto const ch = text[index];
        if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            ++index;
            continue;
        }

        // Comments between a declaration's parts end up in the type text the model stores.
        if (text.substr(index, 2) == kLineCommentOpen) {
            auto const end = text.find('\n', index);
            index = end == std::string_view::npos ? text.size() : end + 1;
            continue;
        }

        if (text.substr(index, 2) == kBlockCommentOpen) {
            auto const end = text.find(kBlockCommentClose, index + 2);
            index = end == std::string_view::npos ? text.size() : end + 2;
            continue;
        }

        if (isIdentifierChar(ch)) {
            auto const start = index;
            while (index < text.size() && isIdentifierChar(text[index]))
                ++index;

            tokens.push_back(text.substr(start, index - start));
            continue;
        }

        if (text.substr(index, 2) == kScopeSeparator
            || text.substr(index, 2) == kRvalueReference
            || text.substr(index, 2) == kArrowOperator) {
            tokens.push_back(text.substr(index, 2));
            index += 2;
            continue;
        }

        if (text.substr(index, 3) == kEllipsis) {
            tokens.push_back(text.substr(index, 3));
            index += 3;
            continue;
        }

        tokens.push_back(text.substr(index, 1));
        ++index;
    }

    return tokens;
}

namespace {

std::unordered_set<std::string_view> const kBuiltinWords{
    "void",
    "bool",
    "char",
    "wchar_t",
    "char8_t",
    "char16_t",
    "char32_t",
    "short",
    "int",
    "long",
    "float",
    "double",
    "signed",
    "unsigned",
};

std::unordered_set<std::string_view> const kElaborated{"typename", "struct", "class", "enum", "union"};

}  // namespace

class TypeParser::Impl {
public:
    explicit Impl(std::vector<std::string_view> tokens)
        : tokens_(std::move(tokens))
    {
    }

    std::optional<TypeRef>
    parseAll()
    {
        auto type = parseType();
        if (!type || pos_ != tokens_.size())
            return std::nullopt;

        return type;
    }

    /**
     * @brief Parses one type; stops before a `,` or `>` that ends a template argument.
     */
    std::optional<TypeRef>
    parseType()
    {
        static constexpr auto kConst = "const";
        static constexpr auto kVolatile = "volatile";
        static constexpr auto kConstexpr = "constexpr";
        static constexpr auto kStatic = "static";
        static constexpr auto kInline = "inline";
        static constexpr auto kMutable = "mutable";
        static constexpr auto kExtern = "extern";
        static constexpr auto kThreadLocal = "thread_local";
        static constexpr auto kRegister = "register";
        static constexpr auto kDecltype = "decltype";
        static constexpr auto kTemplate = "template";

        auto const typeStart = pos_;
        TypeRef type;
        auto const cv = [&](bool& isConst, bool& isVolatile) {
            while (pos_ < tokens_.size()) {
                if (peek() == kConst) {
                    isConst = true;
                } else if (peek() == kVolatile) {
                    isVolatile = true;
                } else if (
                    peek() == kConstexpr
                    || peek() == kStatic
                    || peek() == kInline
                    || peek() == kMutable
                    || peek() == kExtern
                    || peek() == kThreadLocal
                    || peek() == kRegister
                ) {
                    // Storage and declaration specifiers are not part of the type.
                } else {
                    break;
                }

                ++pos_;
            }
        };
        cv(type.baseConst, type.baseVolatile);
        while (pos_ < tokens_.size() && kElaborated.contains(peek()))
            ++pos_;

        if (pos_ >= tokens_.size())
            return std::nullopt;

        if (peek() == kDecltype) {
            auto const start = pos_;
            ++pos_;
            if (not skipBalanced(kOpenParenthesis, kCloseParenthesis).has_value())
                return std::nullopt;

            type.opaque = join(start, pos_);
        } else if (kBuiltinWords.contains(peek())) {
            std::string words;
            while (pos_ < tokens_.size() && (kBuiltinWords.contains(peek()) || peek() == kConst)) {
                if (peek() == kConst) {
                    type.baseConst = true;
                } else {
                    if (!words.empty())
                        words += ' ';

                    words += peek();
                }

                ++pos_;
            }

            type.components.push_back({.name = std::move(words)});
        } else {
            if (peek() == kScopeSeparator) {
                type.global = true;
                ++pos_;
            }

            while (true) {
                if (pos_ >= tokens_.size() || !isIdentifierChar(peek().front()))
                    return std::nullopt;

                if (peek() == kTemplate) {
                    ++pos_;
                    continue;
                }

                TypeRef::Component component{.name = std::string(peek())};
                ++pos_;
                if (pos_ < tokens_.size() && peek() == kOpenAngleBracket) {
                    ++pos_;
                    component.hasArgs = true;
                    if (not parseArgs(component.args).has_value())
                        return std::nullopt;
                }

                type.components.push_back(std::move(component));
                if (pos_ < tokens_.size() && peek() == kScopeSeparator) {
                    ++pos_;
                    continue;
                }

                break;
            }
        }

        cv(type.baseConst, type.baseVolatile);

        // A function type or a pointer to function keeps its spelling.
        if (pos_ < tokens_.size() && peek() == kOpenParenthesis) {
            while (pos_ < tokens_.size() && !isArgumentEnd())
                skipOne();

            type = TypeRef{.opaque = join(typeStart, pos_)};
            return type;
        }

        while (pos_ < tokens_.size()) {
            if (isMemberPointer()) {
                // `int Foo::*` points to a member; it has no pointee spelled as a name, so keep the text.
                while (pos_ < tokens_.size() && peek() != kPointerMarker)
                    ++pos_;

                ++pos_;
                while (pos_ < tokens_.size() && (peek() == kConst || peek() == kVolatile))
                    ++pos_;

                return TypeRef{.opaque = join(typeStart, pos_)};
            }

            if (peek() == kPointerMarker) {
                ++pos_;
                bool isConst = false;
                bool isVolatile = false;
                cv(isConst, isVolatile);
                type.pointers.push_back(isConst);
            } else if (peek() == kReferenceMarker) {
                ++pos_;
                type.reference = TypeRef::Reference::LValue;
            } else if (peek() == kRvalueReference) {
                ++pos_;
                type.reference = TypeRef::Reference::RValue;
            } else if (peek() == kEllipsis) {
                ++pos_;
                type.pack = true;
            } else if (peek() == kOpenBracket) {
                // An array decays to a pointer to its element for the queries spells make.
                if (not skipBalanced(kOpenBracket, kCloseBracket).has_value())
                    return std::nullopt;

                type.pointers.push_back(false);
            } else {
                break;
            }
        }

        return type;
    }

private:
    [[nodiscard]] std::string_view
    peek() const
    {
        return tokens_[pos_];
    }

    [[nodiscard]] bool
    isMemberPointer() const
    {
        auto index = pos_;
        while (index + 1 < tokens_.size()
               && isIdentifierChar(tokens_[index].front())
               && tokens_[index + 1] == kScopeSeparator) {
            index += 2;
            if (index < tokens_.size() && tokens_[index] == kPointerMarker)
                return true;
        }

        return false;
    }

    [[nodiscard]] bool
    isArgumentEnd() const
    {
        return depth_ > 0 && (peek() == kComma || peek() == kCloseAngleBracket);
    }

    void
    skipOne()
    {
        if (peek() == kOpenParenthesis) {
            skipBalanced(kOpenParenthesis, kCloseParenthesis);
        } else if (peek() == kOpenBracket) {
            skipBalanced(kOpenBracket, kCloseBracket);
        } else if (peek() == kOpenAngleBracket) {
            skipBalanced(kOpenAngleBracket, kCloseAngleBracket);
        } else {
            ++pos_;
        }
    }

    std::optional<std::size_t>
    skipBalanced(std::string_view open, std::string_view close)
    {
        if (pos_ >= tokens_.size() || peek() != open)
            return std::nullopt;

        int depth = 0;
        while (pos_ < tokens_.size()) {
            if (peek() == open) {
                ++depth;
            } else if (peek() == close) {
                --depth;
                if (depth == 0) {
                    ++pos_;
                    return pos_;
                }
            }

            ++pos_;
        }

        return std::nullopt;
    }

    [[nodiscard]] std::string
    join(std::size_t start, std::size_t end) const
    {
        std::string text;
        for (auto index = start; index < end; ++index) {
            auto const token = tokens_[index];
            if (!text.empty() && isIdentifierChar(text.back()) && isIdentifierChar(token.front()))
                text += ' ';

            text += token;
        }

        return text;
    }

    std::optional<std::size_t>
    parseArgs(std::vector<TypeRef>& args)
    {
        ++depth_;
        if (pos_ < tokens_.size() && peek() == kCloseAngleBracket) {
            ++pos_;
            --depth_;
            return pos_;
        }

        while (pos_ < tokens_.size()) {
            auto const start = pos_;
            auto type = parseType();
            if (!type || pos_ >= tokens_.size() || (peek() != kComma && peek() != kCloseAngleBracket)) {
                // Not a type: keep the argument's text as a value.
                pos_ = start;
                int parens = 0;
                while (pos_ < tokens_.size()) {
                    if (peek() == kOpenParenthesis || peek() == kOpenBracket) {
                        ++parens;
                    } else if (peek() == kCloseParenthesis || peek() == kCloseBracket) {
                        --parens;
                    } else if (parens == 0 && (peek() == kComma || peek() == kCloseAngleBracket)) {
                        break;
                    } else if (peek() == kOpenAngleBracket && parens == 0) {
                        skipBalanced(kOpenAngleBracket, kCloseAngleBracket);
                        continue;
                    }

                    ++pos_;
                }

                if (pos_ >= tokens_.size())
                    return std::nullopt;

                type = TypeRef{.isValue = true, .opaque = join(start, pos_)};
            }

            args.push_back(std::move(*type));
            if (peek() == kComma) {
                ++pos_;
                continue;
            }

            ++pos_;  // '>'
            --depth_;
            return pos_;
        }

        return std::nullopt;
    }

    std::vector<std::string_view> tokens_;
    std::size_t pos_{};
    int depth_{};
};

TypeParser::TypeParser(std::vector<std::string_view> tokens)
    : impl_(std::make_unique<Impl>(std::move(tokens)))
{
}

TypeParser::~TypeParser() = default;

std::optional<TypeRef>
TypeParser::parseAll()
{
    return impl_->parseAll();
}

}  // namespace vibe::analysis::detail
