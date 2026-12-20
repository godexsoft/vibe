#include "util/detail/message_format.hpp"

#include "util/detail/message_format_types.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace vibe::output::detail {
namespace {

constexpr auto kReset = "\033[0m";

constexpr std::array kLevelStyles{
    LevelStyle{.level = "debug", .symbol = "·", .badge = "\033[90m", .text = "\033[90m"},
    LevelStyle{.level = "info", .symbol = "ℹ", .badge = "\033[1;94m", .text = ""},
    LevelStyle{.level = "warn", .symbol = "▲", .badge = "\033[1;93m", .text = ""},
    LevelStyle{.level = "error", .symbol = "✖", .badge = "\033[1;97;41m", .text = "\033[91m"},
    LevelStyle{.level = "fatal", .symbol = "✖", .badge = "\033[1;93;41m", .text = "\033[1;91m"},
};

/**
 * @brief Continuation lines start under the text, after the badge and its separating space.
 */
constexpr auto kContinuationIndent = "    ";

std::optional<LevelStyle>
styleOf(std::string_view level)
{
    auto const found = std::ranges::find(kLevelStyles, level, &LevelStyle::level);
    if (found == kLevelStyles.end())
        return std::nullopt;

    return *found;
}

std::string
plainMessage(std::string_view level, std::string_view text)
{
    if (level.empty())
        return std::string(text);

    return std::format("{}: {}", level, text);
}

std::string
indentContinuationLines(std::string_view text)
{
    std::string indented;
    indented.reserve(text.size());
    for (auto const ch : text) {
        indented += ch;
        if (ch == '\n')
            indented += kContinuationIndent;
    }

    return indented;
}

/**
 * @brief A copy of text with line breaks and tabs as spaces, so it stays on one terminal line.
 */
std::string
singleLine(std::string_view text)
{
    std::string line(text);
    std::ranges::replace_if(line, [](char ch) { return ch == '\n' || ch == '\r' || ch == '\t'; }, ' ');

    return line;
}

}  // namespace

std::string
formatMessage(std::string_view level, std::string_view text, Decoration decoration)
{
    auto const style = styleOf(level);
    if (decoration == Decoration::Plain || !style.has_value())
        return plainMessage(level, text);

    auto const body = indentContinuationLines(text);
    auto const closing = style->text.empty() ? "" : kReset;

    return std::format("{} {} {} {}{}{}", style->badge, style->symbol, kReset, style->text, body, closing);
}

std::string
formatStatus(
    std::string_view frame,
    std::string_view section,
    std::string_view detail,
    std::size_t columns,
    Decoration decoration
)
{
    auto shownSection = singleLine(section);
    auto shownDetail = singleLine(detail);

    // The badge column takes three cells and one more stays free, so the cursor never wraps.
    static constexpr std::size_t kReserved = 4;
    if (columns > kReserved) {
        auto const available = columns - kReserved;
        if (shownSection.size() > available)
            shownSection.resize(available);

        auto const separatorSize = !shownSection.empty() && !shownDetail.empty() ? 2uz : 0uz;
        auto const detailSpace =
            available > shownSection.size() + separatorSize ? available - shownSection.size() - separatorSize : 0uz;
        if (shownDetail.size() > detailSpace)
            shownDetail.resize(detailSpace);
    }

    auto const separator = !shownSection.empty() && !shownDetail.empty() ? ": " : "";
    if (decoration == Decoration::Plain)
        return std::format(" {} {}{}{}", frame, shownSection, separator, shownDetail);

    return std::format(" \033[96m{}{} \033[1m{}{}{}{}", frame, kReset, shownSection, separator, kReset, shownDetail);
}

}  // namespace vibe::output::detail
