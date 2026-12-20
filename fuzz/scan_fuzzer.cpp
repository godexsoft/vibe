#include "context/context_merger.hpp"
#include "core/types.hpp"
#include "parse/source_processing.hpp"

#include <spdlog/spdlog.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

// A first byte below the number of extensions picks the file kind; any other input is scanned as a C++ source,
// so real source files work as seeds unchanged.
constexpr std::array kExtensions = {".cpp", ".hpp", ".md"};

constexpr auto kFirstFile = "first";
constexpr auto kSecondFile = "second";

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
    auto input = std::string_view(reinterpret_cast<char const*>(data), size);
    std::string_view extension = kExtensions.front();
    if (not input.empty() and static_cast<std::uint8_t>(input.front()) < kExtensions.size()) {
        extension = kExtensions.at(static_cast<std::uint8_t>(input.front()));
        input.remove_prefix(1);
    }

    // The same source under two names exercises the merger's handling of entities declared in several files.
    std::vector<vibe::Context> contexts;
    for (auto const* name : {kFirstFile, kSecondFile}) {
        auto context = vibe::parse::extractContext(
            vibe::SourceText{std::string(input)},
            std::string(name) + std::string(extension),
            vibe::DocumentationResolution::Deferred
        );
        if (not context.has_value())
            return 0;

        contexts.push_back(std::move(*context));
    }

    [[maybe_unused]] auto const merged =
        vibe::ContextMerger::merge(std::move(contexts), vibe::DistributeGroupDocs{true});

    return 0;
}
