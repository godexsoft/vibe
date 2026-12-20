#include "render/html_escape.hpp"

#include <string>
#include <string_view>

namespace vibe::render {

std::string
escapeHtml(std::string_view text)
{
    static constexpr auto kAmp = "&amp;";
    static constexpr auto kLt = "&lt;";
    static constexpr auto kGt = "&gt;";
    static constexpr auto kQuot = "&quot;";
    static constexpr auto kApostropheEntity = "&#39;";

    std::string escaped;
    escaped.reserve(text.size());
    for (char const character : text) {
        switch (character) {
            case '&':
                escaped += kAmp;
                break;
            case '<':
                escaped += kLt;
                break;
            case '>':
                escaped += kGt;
                break;
            case '"':
                escaped += kQuot;
                break;
            case '\'':
                escaped += kApostropheEntity;
                break;
            default:
                escaped += character;
                break;
        }
    }

    return escaped;
}

}  // namespace vibe::render
