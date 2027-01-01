#pragma once

#include "lua/fixit.hpp"
#include "render/finding.hpp"

#include <sol/state_view.hpp>
#include <sol/table.hpp>

#include <vector>

namespace vibe::lua {

/**
 * @brief Findings registered during one spell execution.
 */
class FindingSession {
public:
    /**
     * @brief Registers a finding, and its fixit if it has one.
     *
     * @param spec The Lua finding specification
     * @param fixits Receives the fixit
     */
    void
    add(sol::table const& spec, FixitSession& fixits);

    /**
     * @brief Lists the registered findings for a spell.
     *
     * @param lua The state to create the list in
     * @return A table for each finding in registration order, with the fields of its specification
     */
    [[nodiscard]] sol::table
    list(sol::state_view lua) const;

    /**
     * @brief Forgets the registered findings, so that they are not reported.
     */
    void
    clear();

    /**
     * @brief Hands over the registered findings, and forgets them.
     *
     * @return The findings in registration order
     */
    [[nodiscard]] std::vector<render::Finding>
    take();

private:
    std::vector<render::Finding> findings_;
};

}  // namespace vibe::lua
