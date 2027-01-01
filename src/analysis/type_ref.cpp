#include "analysis/type_ref.hpp"

#include "analysis/detail/type_parser.hpp"

#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vibe::analysis {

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

namespace {

void
appendArgs(std::string& text, std::vector<TypeRef> const& args)
{
    static constexpr auto kCommaSpace = ", ";

    text += '<';
    for (auto const [index, arg] : std::views::enumerate(args)) {
        if (index > 0)
            text += kCommaSpace;

        text += arg.text();
    }

    text += '>';
}

}  // namespace

std::string
TypeRef::head() const
{
    std::string text;
    for (auto const& component : components) {
        if (!text.empty())
            text += kScopeSeparator;

        text += component.name;
    }

    return text;
}

std::string
TypeRef::shortName() const
{
    return components.empty() ? std::string() : components.back().name;
}

std::vector<TypeRef> const&
TypeRef::args() const
{
    static std::vector<TypeRef> const kNone;
    return components.empty() ? kNone : components.back().args;
}

bool
TypeRef::isAuto() const
{
    static constexpr auto kAuto = "auto";
    static constexpr auto kDecltypeAuto = "decltype(auto)";

    return (components.size() == 1 && components.front().name == kAuto) || opaque == kDecltypeAuto;
}

bool
TypeRef::isConst() const
{
    return pointers.empty() ? baseConst : pointers.back();
}

std::string
TypeRef::text() const
{
    static constexpr auto kSpacedConst = " const";
    static constexpr auto kSpacedVolatile = " volatile";
    static constexpr auto kPointerConst = "* const";

    if (isValue)
        return opaque;

    std::string text;
    if (!opaque.empty()) {
        text = opaque;
    } else {
        if (global)
            text += kScopeSeparator;

        for (auto const [index, component] : std::views::enumerate(components)) {
            if (index > 0)
                text += kScopeSeparator;

            text += component.name;
            if (component.hasArgs)
                appendArgs(text, component.args);
        }
    }

    if (baseConst)
        text += kSpacedConst;

    if (baseVolatile)
        text += kSpacedVolatile;

    for (auto const isConstPointer : pointers)
        text += isConstPointer ? kPointerConst : kPointerMarker;

    if (reference == Reference::LValue)
        text += kReferenceMarker;

    if (reference == Reference::RValue)
        text += kRvalueReference;

    if (pack)
        text += kEllipsis;

    return text;
}

TypeRef
TypeRef::decayed() const
{
    TypeRef copy = *this;
    copy.reference = Reference::None;
    if (copy.pointers.empty()) {
        copy.baseConst = false;
        copy.baseVolatile = false;
    } else {
        copy.pointers.back() = false;
    }

    return copy;
}

bool
TypeRef::isSameAs(TypeRef const& other) const
{
    return text() == other.text();
}

std::optional<TypeRef>
parseType(std::string_view text)
{
    auto tokens = detail::tokenize(text);
    if (tokens.empty())
        return std::nullopt;

    return detail::TypeParser(std::move(tokens)).parseAll();
}

TypeRef
substitute(TypeRef const& type, std::unordered_map<std::string, TypeRef> const& bindings)
{
    if (bindings.empty() || type.isValue)
        return type;

    if (type.components.size() == 1 && !type.components.front().hasArgs && !type.global) {
        if (auto const found = bindings.find(type.components.front().name); found != bindings.end()) {
            TypeRef result = found->second;
            result.baseConst = result.baseConst || type.baseConst;
            result.baseVolatile = result.baseVolatile || type.baseVolatile;
            result.pointers.append_range(type.pointers);
            if (type.reference != TypeRef::Reference::None) {
                result.reference =
                    type.reference == TypeRef::Reference::LValue || result.reference == TypeRef::Reference::LValue
                    ? TypeRef::Reference::LValue
                    : TypeRef::Reference::RValue;
            }

            result.pack = false;
            return result;
        }
    }

    TypeRef result = type;

    // `T::value_type` with T bound: splice the bound type's components in front of the rest.
    if (result.components.size() > 1 && !result.global && !result.components.front().hasArgs) {
        if (auto const found = bindings.find(result.components.front().name);
            found != bindings.end() && found->second.opaque.empty() && found->second.pointers.empty()) {
            auto rest = std::vector<TypeRef::Component>(result.components.begin() + 1, result.components.end());
            result.components = found->second.components;
            result.global = found->second.global;
            result.components.append_range(rest);
        }
    }

    for (auto& component : result.components) {
        for (auto& arg : component.args)
            arg = substitute(arg, bindings);
    }

    return result;
}

std::optional<TypeRef>
removePointer(TypeRef const& type)
{
    if (type.pointers.empty())
        return std::nullopt;

    TypeRef result = type;
    result.pointers.pop_back();
    result.reference = TypeRef::Reference::LValue;
    result.alias.reset();

    return result;
}

}  // namespace vibe::analysis
