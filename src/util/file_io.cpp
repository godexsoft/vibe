#include "util/file_io.hpp"

#include <unistd.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <random>
#include <span>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

namespace vibe::util {
namespace {

constexpr std::size_t kReadBufferSize = 16 * 1024;

constexpr auto kOpenFileError = "Failed to open file: {}";
constexpr auto kReadFileError = "Error reading file: {}";
constexpr auto kUnknownReadFileError = "Unknown error reading file: {}";
constexpr auto kCreateDirectoryError = "Failed to create directory: {} ({})";
constexpr auto kOpenOutputError = "Failed to open file for writing: {}";
constexpr auto kWriteContentError = "Error writing content to file: {}";
constexpr auto kReplaceFileError = "Failed to replace file: {} ({})";
constexpr auto kTemporaryExtension = ".vibe-tmp";
constexpr auto kWriteFileError = "Error writing file: {}";
constexpr auto kUnknownWriteFileError = "Unknown error writing file";

fs::path
temporarySibling(fs::path const& target)
{
    // Containers that share a directory can have equal process IDs, so the name also holds a random number.
    static auto const kProcess = std::format("{}-{:08x}", ::getpid(), std::random_device{}());
    static std::atomic_uint64_t nextId{};
    auto temporary = target;
    temporary += std::format(".{}-{}{}", kProcess, nextId.fetch_add(1, std::memory_order_relaxed), kTemporaryExtension);

    return temporary;
}

}  // namespace

std::expected<std::string, std::string>
readFileContents(std::filesystem::path const& filePath)
{
    try {
        std::ifstream file(filePath, std::ios::binary);
        if (!file)
            return std::unexpected(std::format(kOpenFileError, filePath.string()));

        std::string content;
        std::array<char, kReadBufferSize> buffer{};
        while (file.read(buffer.data(), buffer.size()))
            content.append(buffer.data(), buffer.size());

        if (file.bad() || !file.eof())
            return std::unexpected(std::format(kReadFileError, filePath.string()));

        content.append(buffer.data(), static_cast<std::size_t>(file.gcount()));
        return content;
    } catch (std::exception const& e) {
        return std::unexpected(e.what());
    } catch (...) {
        return std::unexpected(std::format(kUnknownReadFileError, filePath.string()));
    }
}

std::expected<void, std::string>
writeFileContents(OutputFile const& path, FileContents const& content)
{
    return writeFileContents(path, std::span(&content.value_of(), 1));
}

std::expected<void, std::string>
writeFileContents(OutputFile const& path, std::span<std::string const> pieces)
{
    auto const& target = path.value_of();
    try {
        if (target.has_parent_path()) {
            std::error_code error;
            fs::create_directories(target.parent_path(), error);
            if (error) {
                return std::unexpected(
                    std::format(kCreateDirectoryError, target.parent_path().string(), error.message())
                );
            }
        }

        // Write a sibling file and rename it over the target, so a rewrite always creates a
        // fresh file. Readers never see partial content, and APFS does not keep the extra
        // blocks it reserves when an existing file is truncated and refilled in chunks.
        std::error_code error;
        if (fs::is_directory(target, error))
            return std::unexpected(std::format(kOpenOutputError, target.string()));

        auto const temporary = temporarySibling(target);
        std::ofstream file(temporary, std::ios::binary);
        if (!file)
            return std::unexpected(std::format(kOpenOutputError, target.string()));

        for (auto const& piece : pieces)
            file.write(piece.data(), static_cast<std::streamsize>(piece.size()));

        file.close();
        if (!file) {
            fs::remove(temporary, error);
            return std::unexpected(std::format(kWriteContentError, target.string()));
        }

        bool const targetExists = fs::exists(target, error);
        if (error)
            return std::unexpected(std::format(kReplaceFileError, target.string(), error.message()));

        if (targetExists) {
            auto const permissions = fs::status(target, error).permissions();
            if (!error)
                fs::permissions(temporary, permissions, error);

            if (error) {
                auto const reason = error.message();
                fs::remove(temporary, error);
                return std::unexpected(std::format(kReplaceFileError, target.string(), reason));
            }
        }

        fs::rename(temporary, target, error);
        if (error) {
            auto const reason = error.message();
            fs::remove(temporary, error);
            return std::unexpected(std::format(kReplaceFileError, target.string(), reason));
        }

        return {};
    } catch (std::exception const& e) {
        return std::unexpected(std::format(kWriteFileError, e.what()));
    } catch (...) {
        return std::unexpected(kUnknownWriteFileError);
    }
}

bool
isTemporaryFile(fs::path const& path)
{
    return path.extension() == kTemporaryExtension;
}

}  // namespace vibe::util
