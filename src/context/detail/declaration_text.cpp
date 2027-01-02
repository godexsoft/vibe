#include "context/detail/declaration_text.hpp"

#include "core/types.hpp"
#include "util/ranges.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace vibe::detail {
namespace {

std::string_view
withoutLeadingSpace(std::string_view text)
{
    static constexpr auto kSpace = " \t\r\n";

    return text.substr(std::min(text.find_first_not_of(kSpace), text.size()));
}

}  // namespace

std::string
lookupName(std::string_view name)
{
    static constexpr auto kScope = ':';
    static constexpr auto kOpen = '<';
    static constexpr auto kClose = '>';

    if (auto const operators = operatorsIn(name); !operators.empty())
        return std::string(kOperator).append(operators.back());

    // `Box<ns::A>::size` names `size`, and `Box<ns::A>` names `Box`.
    auto depth = 0;
    std::string outside;
    std::ranges::copy_if(name, std::back_inserter(outside), [&](char character) {
        depth += character == kOpen ? 1 : 0;
        auto const isOutside = depth == 0;
        depth -= character == kClose ? 1 : 0;

        return isOutside;
    });
    auto const last = std::string_view(outside).substr(outside.rfind(kScope) + 1);

    return std::string((wordsIn(last) | util::ranges::first).value_or(std::string_view{}));
}

std::vector<std::string_view>
operatorsIn(std::string_view text)
{
    auto const restAfter = [&](std::string_view word) {
        return withoutLeadingSpace(text.substr(static_cast<std::size_t>(word.data() + word.size() - text.data())));
    };

    return wordsIn(text)
        | std::views::filter([](std::string_view word) { return word == kOperator; })
        | std::views::transform(restAfter)
        | std::ranges::to<std::vector>();
}

std::string
typesOf(std::vector<TemplateParameter> const& parameters)
{
    std::string text;
    std::ranges::for_each(parameters, [&](TemplateParameter const& parameter) {
        appendDeclarationText(parameter.type, text);
        appendDeclarationText(parameter.defaultValue, text);
        text += typesOf(parameter.templateParams);
    });

    return text;
}

std::string
typesOf(std::vector<Parameter> const& parameters)
{
    std::string text;
    std::ranges::for_each(parameters, [&](Parameter const& parameter) { appendDeclarationText(parameter.type, text); });

    return text;
}

std::string
basesOf(RecordDetails const& record)
{
    std::string text;
    std::ranges::for_each(record.bases, [&](BaseClass const& base) {
        appendDeclarationText(base.type, text);
        appendDeclarationText(base.qualifiedName, text);
    });

    return text;
}

}  // namespace vibe::detail
