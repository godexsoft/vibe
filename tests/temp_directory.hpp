#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace vibe::testing {

/**
 * @brief Owns a unique temporary directory and removes it when the test ends.
 */
class TempDirectory {
public:
    explicit TempDirectory(std::string const& name = "vibe_test")
    {
        static std::atomic_uint64_t nextId{};
        auto const base = std::filesystem::temp_directory_path();
        for (;;) {
            auto const id = nextId.fetch_add(1, std::memory_order_relaxed);
            auto const tick = std::chrono::steady_clock::now().time_since_epoch().count();
            root_ = base / std::format("{}_{}_{}", name, tick, id);
            std::error_code error;
            if (std::filesystem::create_directory(root_, error))
                break;

            if (error && error != std::errc::file_exists)
                throw std::filesystem::filesystem_error("create temporary directory", root_, error);
        }
    }

    ~TempDirectory() noexcept
    {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
    }

    TempDirectory(TempDirectory const&) = delete;
    TempDirectory&
    operator=(TempDirectory const&) = delete;
    TempDirectory(TempDirectory&&) = delete;
    TempDirectory&
    operator=(TempDirectory&&) = delete;

    [[nodiscard]] std::filesystem::path const&
    root() const noexcept
    {
        return root_;
    }

    // Fixture setup is useful even when the returned path is ignored.
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    std::filesystem::path
    createDir(std::filesystem::path const& relativePath) const
    {
        auto const path = root_ / relativePath;
        std::filesystem::create_directories(path);

        return path;
    }

    // Fixture setup is useful even when the returned path is ignored.
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    std::filesystem::path
    createFile(std::filesystem::path const& relativePath, std::string const& content = "") const
    {
        auto const path = root_ / relativePath;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream file(path);
        if (!file)
            throw std::runtime_error("Failed to create temp file: " + path.string());

        file << content;

        return path;
    }

private:
    std::filesystem::path root_;
};

}  // namespace vibe::testing
