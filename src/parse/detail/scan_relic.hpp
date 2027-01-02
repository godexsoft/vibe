#pragma once

#include "core/types.hpp"
#include "parse/detail/scanned_file.hpp"
#include "parse/source_processing.hpp"
#include "relic/file_scan.hpp"
#include "relic/scan_key.hpp"
#include "relic/store.hpp"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace vibe::parse::detail {

/**
 * @brief The relic that belongs to a scan of files.
 */
class ScanRelic {
public:
    /**
     * @brief Identifies the relic by everything the result of the scan depends on besides the text of the files.
     *
     * @param files The files to scan
     * @param options The scan options
     * @return The relic, which need not exist yet, or why the result of this scan cannot be saved
     */
    static std::expected<ScanRelic, std::string>
    identify(std::vector<SourceFile> const& files, SourceProcessingOptions const& options);

    /**
     * @brief Whether the relic exists for a text of the files.
     *
     * @param textHashes The `util::checksum` of the text of each file, in order
     * @return Whether `load` would find it while the files have this text, unless it is damaged
     */
    [[nodiscard]] bool
    isSaved(std::vector<std::uint64_t> const& textHashes) const;

    /**
     * @brief Answers the scan from the relic, repeating the warnings it gave.
     *
     * Reads all files to compare their text, and parses those whose trees the options keep.
     *
     * @return The result, or nothing when the files have to be scanned
     */
    [[nodiscard]] std::optional<ProcessedSources>
    load() const;

    /**
     * @brief Finds results of files that an earlier scan of the same text gave, whatever other files it had.
     *
     * @param textHashes The `util::checksum` of the text of each file, in order
     * @return The results by path; files without one have to be scanned
     */
    [[nodiscard]] relic::FileScans
    loadFiles(std::vector<std::uint64_t> const& textHashes) const;

    /**
     * @brief Saves the result of the scan.
     *
     * @param context The merged context
     * @param files The result of each file, in order
     * @return Nothing on success, or why the result was not saved
     */
    [[nodiscard]] std::expected<void, std::string>
    save(Context const& context, std::vector<ScannedFile const*> const& files) const;

private:
    ScanRelic(relic::Store store, SourceProcessingOptions options, relic::ScanRequest request, std::string build);

    [[nodiscard]] relic::ScanKey
    keyOf(std::vector<std::uint64_t> const& textHashes) const;

    // The files whose trees the options keep, or nothing when the text of any file has changed.
    [[nodiscard]] std::optional<std::vector<ProcessedFile>>
    readKeptFiles(std::vector<std::uint64_t> const& textHashes) const;

    relic::Store store_;
    SourceProcessingOptions options_;
    relic::ScanRequest request_;
    std::string build_;
};

}  // namespace vibe::parse::detail
