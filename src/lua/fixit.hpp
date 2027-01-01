#pragma once

#include "render/finding_report.hpp"
#include "render/fixit.hpp"

#include <sol/table.hpp>

#include <cstddef>
#include <expected>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace vibe::lua {

/**
 * @brief Fixes registered during one spell execution.
 */
class FixitSession {
public:
    /**
     * @brief Registers a fix and captures the source it targets.
     * @param spec The Lua fix specification
     */
    void
    add(sol::table const& spec);

    /**
     * @brief Validates and previews or applies all registered fixes.
     * @param mode `preview`, `apply`, or empty for no action
     * @param format Only `Text` prints the edits; a JSON report contains them already
     * @return Success, or the first conflict or write error
     */
    [[nodiscard]] std::expected<void, std::string>
    finish(std::string const& mode, render::ReportFormat format = render::ReportFormat::Text) const;

    /**
     * @brief Lists the registered fixes.
     * @return The grouped fixes in registration order
     */
    [[nodiscard]] std::vector<render::Fixit> const&
    fixes() const;

    /**
     * @brief Applies selected fixes using the same validation as `fix=apply`.
     * @param ids One-based positions in fixes()
     * @return Success, or an unknown ID, the first conflict, or a write error
     */
    [[nodiscard]] std::expected<void, std::string>
    applySelected(std::vector<std::size_t> const& ids) const;

    /**
     * @brief Clears fixes and their source snapshots before a fresh lint run.
     */
    void
    clear();

private:
    std::vector<render::Fixit> fixes_;
    std::map<std::filesystem::path, std::string> originals_;
};

}  // namespace vibe::lua
