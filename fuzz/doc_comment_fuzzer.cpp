#include "core/types.hpp"
#include "parse/detail/doc_extractor.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace {

constexpr std::size_t kHostByte = 100;
constexpr std::size_t kHostLine = 10;
constexpr std::size_t kHostColumn = 5;
constexpr auto kHostFile = "host.cpp";
constexpr auto kScope = "ns";
constexpr auto kBlockOpen = "/**";
constexpr auto kBlockClose = "*/";
constexpr auto kLineOpen = "///";
constexpr auto kTrailingOpen = "///<";

// A first byte below kForms picks how the rest is wrapped; any other input is a complete comment, so real
// comments work as seeds unchanged.
enum class Form : std::uint8_t { Raw, Block, Lines, Trailing, Count };

constexpr auto kForms = static_cast<std::uint8_t>(Form::Count);

std::string
wrap(Form form, std::string_view body)
{
    switch (form) {
        case Form::Block:
            return std::format("{}{}{}", kBlockOpen, body, kBlockClose);
        case Form::Lines: {
            std::string lines = kLineOpen;
            for (auto const character : body) {
                lines += character;
                if (character == '\n')
                    lines += kLineOpen;
            }

            return lines;
        }
        case Form::Trailing:
            return std::format("{}{}", kTrailingOpen, body);
        default:
            return std::string(body);
    }
}

// The comment sits at a fixed place in an imagined host file, as the extractor sees it during a scan.
vibe::SourceRange
hostedRange(std::string_view comment)
{
    auto const newlines = static_cast<std::size_t>(std::ranges::count(comment, '\n'));
    auto const lastNewline = comment.rfind('\n');

    return {
        .file = kHostFile,
        .start = {.byte = kHostByte, .line = kHostLine, .column = kHostColumn},
        .end = {
            .byte = kHostByte + comment.size(),
            .line = kHostLine + newlines,
            .column = newlines == 0 ? kHostColumn + comment.size() : comment.size() - lastNewline,
        },
    };
}

}  // namespace

// Diagnostics such as "no supported content" are expected for most inputs; printing them slows fuzzing.
extern "C" int
LLVMFuzzerInitialize(int* /*argc*/, char*** /*argv*/)
{
    spdlog::set_level(spdlog::level::off);
    return 0;
}

extern "C" int
LLVMFuzzerTestOneInput(std::uint8_t const* data, std::size_t size)
{
    auto const input = std::string_view(reinterpret_cast<char const*>(data), size);
    auto const selected = not input.empty() and static_cast<std::uint8_t>(input.front()) < kForms;
    auto const comment = selected ? wrap(static_cast<Form>(input.front()), input.substr(1)) : std::string(input);
    auto const range = hostedRange(comment);

    [[maybe_unused]] auto const line = vibe::parse::detail::isLineDocComment(comment);
    [[maybe_unused]] auto const trailing = vibe::parse::detail::isTrailingDocComment(comment);
    [[maybe_unused]] auto const document = vibe::parse::detail::extractDocument(comment, range);
    [[maybe_unused]] auto const page = vibe::parse::detail::extractAuthoredPage(comment, range, kScope);
    [[maybe_unused]] auto const explicitDocs =
        vibe::parse::detail::extractExplicitDocumentation(comment, range, kScope);

    return 0;
}
