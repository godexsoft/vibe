#pragma once

#include <spdlog/spdlog.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace vibe::testing {

/**
 * @brief Owns a temporary test directory and removes it when the scope ends.
 */
class TempFsGuard {
public:
    explicit TempFsGuard(std::string baseName = "lua_api_test_tmp")
        : root_(std::filesystem::temp_directory_path() / baseName)
    {
        std::filesystem::remove_all(root_);
        std::filesystem::create_directories(root_);
        spdlog::debug("Created temp directory: {}", root_.string());
    }

    ~TempFsGuard()
    {
        std::error_code error;
        std::filesystem::remove_all(root_, error);
        if (error) {
            spdlog::error("Failed to remove temp directory {}: {}", root_.string(), error.message());
        } else {
            spdlog::debug("Removed temp directory: {}", root_.string());
        }
    }

    TempFsGuard(TempFsGuard const&) = delete;
    TempFsGuard&
    operator=(TempFsGuard const&) = delete;
    TempFsGuard(TempFsGuard&&) = delete;
    TempFsGuard&
    operator=(TempFsGuard&&) = delete;

    [[nodiscard]] std::filesystem::path
    root() const
    {
        return root_;
    }

    std::filesystem::path
    createFile(std::filesystem::path const& relativePath, std::string const& content = "")
    {
        auto const fullPath = root_ / relativePath;
        std::filesystem::create_directories(fullPath.parent_path());
        std::ofstream file(fullPath);
        if (!file)
            throw std::runtime_error("Failed to create temp file: " + fullPath.string());

        file << content;
        spdlog::debug("Created temp file: {}", fullPath.string());

        return fullPath;
    }

    std::filesystem::path
    createDir(std::filesystem::path const& relativePath)
    {
        auto const fullPath = root_ / relativePath;
        std::filesystem::create_directories(fullPath);
        spdlog::debug("Created temp directory: {}", fullPath.string());

        return fullPath;
    }

private:
    std::filesystem::path root_;
};

}  // namespace vibe::testing
