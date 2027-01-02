#pragma once

#include "core/types.hpp"
#include "relic/file_scan.hpp"
#include "relic/saved_scan.hpp"
#include "relic/scan_key.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace vibe::relic {

/**
 * @brief The project root used when none is named.
 */
inline constexpr auto kDefaultProjectRoot = ".";

/**
 * @brief How much one project may keep.
 */
struct Limits {
    /**
     * @brief The default for `count`.
     */
    static constexpr auto kDefaultCount = 8uz;

    /**
     * @brief The default for `bytes`, one gigabyte.
     */
    static constexpr std::uintmax_t kDefaultBytes = 1'000'000'000;

    /**
     * @brief The number of relics.
     */
    std::size_t count{kDefaultCount};

    /**
     * @brief Their total size in bytes.
     */
    std::uintmax_t bytes{kDefaultBytes};
};

/**
 * @brief Describes a relic without loading its context.
 */
struct Summary {
    /**
     * @brief The size on disk in bytes.
     */
    std::uintmax_t bytes{};

    /**
     * @brief Identifies the scan; empty when the relic is damaged or has another format.
     */
    std::optional<ScanKey> key;
};

/**
 * @brief What a purge removed.
 */
struct Purged {
    /**
     * @brief The number of relics.
     */
    std::size_t count{};

    /**
     * @brief Their total size in bytes.
     */
    std::uintmax_t bytes{};
};

/**
 * @brief The relics of one project, one file for each request.
 *
 * Any number of processes can use the same relics at once: a relic is replaced in one step, and the last one saved wins.
 * A store holds no open files.
 */
class Store {
public:
    /**
     * @brief Finds the relics of a project, without creating directories or files.
     *
     * `VIBE_RELIC_DIR` replaces the user's cache directory; setting it to nothing turns relics off.
     *
     * @param root The project root; the current directory unless one is named
     * @return The store, or why the project has none
     */
    [[nodiscard]] static std::expected<Store, std::string>
    open(std::filesystem::path const& root = kDefaultProjectRoot);

    /**
     * @brief Uses a given directory.
     *
     * @param root The canonical project root
     * @param directory The directory for the relics; it is created by the first `save`
     */
    Store(std::filesystem::path root, std::filesystem::path directory);

    /**
     * @brief The project root.
     *
     * @return The canonical path
     */
    [[nodiscard]] std::filesystem::path const&
    root() const;

    /**
     * @brief Where the relics are.
     *
     * @return The directory, which may not exist yet
     */
    [[nodiscard]] std::filesystem::path const&
    directory() const;

    /**
     * @brief Whether a file belongs to the project, after following symbolic links.
     *
     * @param file The path of the file
     * @return Whether it lies below the project root
     */
    [[nodiscard]] bool
    contains(std::filesystem::path const& file) const;

    /**
     * @brief Loads the result of a scan.
     *
     * @param key Identifies the scan
     * @return The result, or nothing when there is no usable relic with exactly this key
     */
    [[nodiscard]] std::optional<SavedScan>
    load(ScanKey const& key) const;

    /**
     * @brief Loads the latest answer to a request, if it still holds.
     *
     * @param request What the scan is asked for
     * @param isCurrent Whether the answer still holds, given the state it was saved in; asked before the context is read
     * @return The result, or nothing when there is no usable relic
     */
    [[nodiscard]] std::optional<SavedScan>
    load(ScanRequest const& request, std::function<bool(ScanState const&)> const& isCurrent) const;

    /**
     * @brief Loads the results of single files whose text has not changed, from the relic that has the most of them.
     *
     * That relic may answer another request, such as one for fewer files.
     *
     * @param key Identifies the scan that needs the results
     * @return The results by path; none when no relic helps
     */
    [[nodiscard]] FileScans
    loadFiles(ScanKey const& key) const;

    /**
     * @brief Whether a relic with exactly this key exists, without loading its context.
     *
     * @param key Identifies the scan
     * @return Whether `load` would find it, unless its context is damaged
     */
    [[nodiscard]] bool
    has(ScanKey const& key) const;

    /**
     * @brief Saves the result of a scan, then drops the least recently used relics beyond the limits.
     *
     * @param key Identifies the scan
     * @param context The merged context
     * @param warnings The warnings the scan gave, in file order
     * @param files What `encodeFileScan` returned for each file of the request, or nothing to leave them out
     * @param limits How much to keep; the new relic always stays
     * @return Nothing on success, or why the relic could not be saved
     */
    [[nodiscard]] std::expected<void, std::string>
    save(
        ScanKey const& key,
        Context const& context,
        std::vector<std::string> const& warnings,
        std::vector<std::string> files = {},
        Limits const& limits = {}
    ) const;

    /**
     * @brief Loads what `saveMarks` saved.
     *
     * @return The marks, the latest first; none when there are none or they are damaged
     */
    [[nodiscard]] std::vector<std::uint64_t>
    loadMarks() const;

    /**
     * @brief Saves marks, which tell that something with a certain hash is known, such as a file without findings.
     *
     * Earlier marks stay, up to a million in total. When two processes save at once, the marks of one can get lost.
     *
     * @param marks The marks that were used or made now
     * @return Nothing on success, or why they could not be saved
     */
    [[nodiscard]] std::expected<void, std::string>
    saveMarks(std::vector<std::uint64_t> marks) const;

    /**
     * @brief Describes the relics.
     *
     * @return The relics, most recently used first; none when the directory does not exist
     */
    [[nodiscard]] std::vector<Summary>
    list() const;

    /**
     * @brief Removes all relics, including incomplete ones.
     *
     * @return What was removed, or why a file could not be removed
     */
    [[nodiscard]] std::expected<Purged, std::string>
    purge() const;

private:
    [[nodiscard]] std::filesystem::path
    pathOf(ScanRequest const& request) const;

    void
    dropExcess(std::filesystem::path const& saved, Limits const& limits) const;

    std::filesystem::path root_;
    std::filesystem::path directory_;
};

}  // namespace vibe::relic
