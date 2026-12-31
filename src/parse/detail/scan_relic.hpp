#pragma once

#include "core/types.hpp"
#include "parse/source_processing.hpp"
#include "relic/scan_key.hpp"
#include "relic/store.hpp"

#include <chrono>
#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace vibe::parse::detail {

/**
 * @brief The relic that belongs to a scan of files in the state they have now.
 */
class ScanRelic {
public:
    /**
     * @brief Identifies the relic by everything the result of the scan depends on, before any file is read.
     *
     * @param files The files to scan
     * @param options The scan options
     * @return The relic, which need not exist yet, or why the result of this scan cannot be saved
     */
    static std::expected<ScanRelic, std::string>
    identify(std::vector<SourceFile> const& files, SourceProcessingOptions const& options);

    /**
     * @brief Whether the relic exists.
     *
     * @return Whether `load` would find it, unless it is damaged
     */
    [[nodiscard]] bool
    isSaved() const;

    /**
     * @brief Answers the scan from the relic, repeating the warnings it gave.
     *
     * The files whose trees the options keep are read and parsed again.
     *
     * @return The result, or nothing when the files have to be scanned
     */
    [[nodiscard]] std::optional<ProcessedSources>
    load() const;

    /**
     * @brief Saves the result of the scan, unless a file may have changed since `identify`.
     *
     * @param context The merged context
     * @param warnings The warnings the scan gave, in file order
     * @return Nothing on success, or why the result was not saved
     */
    [[nodiscard]] std::expected<void, std::string>
    save(Context const& context, std::vector<std::string> const& warnings) const;

private:
    ScanRelic(
        relic::Store store,
        SourceProcessingOptions options,
        relic::ScanKey key,
        std::chrono::system_clock::time_point time
    );

    [[nodiscard]] std::optional<std::vector<ProcessedFile>>
    parseKeptFiles() const;

    relic::Store store_;
    SourceProcessingOptions options_;
    relic::ScanKey key_;
    std::chrono::system_clock::time_point time_;
};

}  // namespace vibe::parse::detail
