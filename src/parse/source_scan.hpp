#pragma once

#include "core/types.hpp"
#include "parse/detail/scanned_file.hpp"
#include "parse/source_processing.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vibe::parse {

/**
 * @brief What an update of a `SourceScan` found.
 */
struct SourceUpdate {
    /**
     * @brief The merged context of all files, and the kept trees of the files scanned by this update.
     */
    ProcessedSources sources;

    /**
     * @brief The files that are new or have another text than before, in input order.
     */
    std::vector<std::filesystem::path> changed;
};

/**
 * @brief Scans files and remembers the result of each, so that a change needs only the changed files scanned again.
 */
class SourceScan {
public:
    /**
     * @brief Starts without files.
     *
     * @param options What to resolve and which trees to keep; a relic is only written by `save`
     */
    explicit SourceScan(SourceProcessingOptions options);

    /**
     * @brief Brings the scan up to date.
     *
     * The merged context is the same as that of a new scan of @p files. After a failure the next update scans all files.
     *
     * @param files All files to scan, each once; files of earlier updates that are missing here are dropped
     * @param touched The files whose text may have changed, spelled as in @p files; new files need not be named
     * @return What changed, nothing when all texts are the same as before, or the first failure
     */
    std::expected<std::optional<SourceUpdate>, std::string>
    update(std::vector<SourceFile> const& files, std::vector<std::filesystem::path> const& touched);

    /**
     * @brief Saves the result of the last update as a relic, so that a later scan of the same files can load it.
     *
     * The relic belongs to the scanned text, so files that changed since then do not matter.
     *
     * @param files The files of the last update
     * @param context The merged context of that update
     * @return Nothing when there is a relic for the scanned text now, or why there is none
     */
    [[nodiscard]] std::expected<void, std::string>
    save(std::vector<SourceFile> const& files, Context const& context) const;

    /**
     * @brief Whether the last update saw this text in a file.
     *
     * @param path The file, spelled as in the update
     * @param source The text
     * @return Whether the file is part of the scan and had this text
     */
    [[nodiscard]] bool
    hasText(std::filesystem::path const& path, std::string_view source) const;

private:
    // What became of one file: nothing when its text is the same as before.
    using Result = std::expected<std::optional<detail::ScannedFile>, std::string>;

    std::expected<std::optional<SourceUpdate>, std::string>
    scan(std::vector<SourceFile> const& files, std::vector<std::filesystem::path> const& touched);

    // The first scan, which takes the results of unchanged files from a relic.
    [[nodiscard]] std::vector<Result>
    scanAll(std::vector<SourceFile> const& files) const;

    [[nodiscard]] std::vector<std::uint64_t>
    textHashes(std::vector<SourceFile> const& files) const;

    std::expected<Context, std::string>
    merge(std::vector<SourceFile> const& files);

    SourceProcessingOptions options_;
    std::unordered_map<std::string, detail::ScannedFile> scanned_;
};

}  // namespace vibe::parse
