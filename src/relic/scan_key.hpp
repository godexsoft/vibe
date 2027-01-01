#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * @brief Saves the results of scans, so that unchanged projects load without scanning.
 * @ingroup vibe_relic
 */
namespace vibe::relic {

/**
 * @brief What a scan was asked for. Everything that shapes its result besides the files' content belongs here.
 */
struct ScanRequest {
    /**
     * @brief The working directory, which relative paths and the IDs of Markdown pages depend on.
     */
    std::string workingDirectory;

    /**
     * @brief The base directory for the IDs of Markdown pages.
     */
    std::string markdownRoot;

    /**
     * @brief Whether a member group shares its documentation with its undocumented members.
     */
    bool distributeGroupDocs{};

    /**
     * @brief Whether documentation references are resolved.
     */
    bool resolveDocumentation{};

    /**
     * @brief The files as spelled for the scan, in order; locations in the result repeat these spellings.
     */
    std::vector<std::string> files;

    /**
     * @brief Compares all fields.
     *
     * @return Whether both ask for the same scan
     */
    bool
    operator==(ScanRequest const&) const = default;
};

/**
 * @brief What the answer to a request depends on.
 */
struct ScanState {
    /**
     * @brief The build of Vibe, from `buildIdentity`.
     */
    std::string build;

    /**
     * @brief The `util::checksum` of the text of each requested file, in the same order.
     */
    std::vector<std::uint64_t> files;

    /**
     * @brief Compares all fields.
     *
     * @return Whether a scan would give the same result in both states
     */
    bool
    operator==(ScanState const&) const = default;
};

/**
 * @brief Identifies the result of a scan.
 */
struct ScanKey {
    /**
     * @brief What was asked for. A new relic replaces an older one of the same request.
     */
    ScanRequest request;

    /**
     * @brief The state it was answered in.
     */
    ScanState state;

    /**
     * @brief Compares all fields.
     *
     * @return Whether both identify the same result
     */
    bool
    operator==(ScanKey const&) const = default;
};

/**
 * @brief Identifies a build of Vibe, so that only the code that would recreate a relic reads it.
 *
 * All builds of a release are the same. Development builds can share a version, so their executable counts too.
 *
 * @param version The version of the build
 * @param executable The executable of the build
 * @return The identity, or nothing when the executable matters and cannot be read
 */
std::optional<std::string>
buildIdentity(std::string_view version, std::optional<std::filesystem::path> const& executable);

/**
 * @brief Identifies this build of Vibe.
 *
 * The first call decides for the whole process, so call it early in one that may outlive its executable.
 *
 * @return The identity, or nothing when it is unknown
 */
std::optional<std::string>
buildIdentity();

}  // namespace vibe::relic
