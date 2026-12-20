// Runs saved inputs through a fuzz target without libFuzzer, so builds without ENABLE_FUZZING, including GCC,
// replay the corpus and regressions. Arguments starting with '-' are libFuzzer flags and are ignored.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <print>
#include <span>
#include <string_view>
#include <vector>

extern "C" int
LLVMFuzzerTestOneInput(std::uint8_t const* data, std::size_t size);

extern "C" int
LLVMFuzzerInitialize(int* argc, char*** argv);

namespace {

constexpr auto kUnreadable = "cannot read {}";
constexpr auto kReplayed = "replayed {} input(s)";

std::vector<std::filesystem::path>
inputsUnder(std::filesystem::path const& path)
{
    if (not std::filesystem::is_directory(path))
        return {path};

    std::vector<std::filesystem::path> files;
    for (auto const& entry : std::filesystem::recursive_directory_iterator(path)) {
        if (entry.is_regular_file() and not entry.path().filename().string().starts_with('.'))
            files.push_back(entry.path());
    }

    std::ranges::sort(files);

    return files;
}

}  // namespace

int
main(int argc, char* argv[])
{
    LLVMFuzzerInitialize(&argc, &argv);
    std::size_t count = 0;
    for (std::string_view const argument : std::span(argv, argc).subspan(1)) {
        if (argument.starts_with('-'))
            continue;

        for (auto const& file : inputsUnder(argument)) {
            std::ifstream stream(file, std::ios::binary);
            if (not stream) {
                std::println(std::cerr, kUnreadable, file.string());
                return 1;
            }

            std::vector<std::uint8_t> const bytes{std::istreambuf_iterator<char>(stream), {}};
            LLVMFuzzerTestOneInput(bytes.data(), bytes.size());
            ++count;
        }
    }

    std::println(kReplayed, count);

    return count == 0 ? 1 : 0;
}
