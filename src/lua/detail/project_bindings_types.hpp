#pragma once

#include "analysis/flow.hpp"
#include "analysis/project.hpp"
#include "util/treesitter.hpp"

#include <sol/protected_function.hpp>
#include <sol/reference.hpp>
#include <sol/state.hpp>

#include <memory>

namespace vibe::lua::detail {

/**
 * @brief A project as Lua holds it, with the context table built on first request.
 */
struct LuaProject {
    std::shared_ptr<analysis::Project> project;
    sol::reference context;
};

/**
 * @brief A flow as Lua holds it; it keeps its project and tree alive.
 */
struct LuaFlow {
    std::shared_ptr<analysis::Project> project;
    analysis::Project::File* file{};
    analysis::Flow const* flow{};
    std::shared_ptr<ts::Tree const> tree;
};

/**
 * @brief A worker's Lua state and the function its module's `worker` made there; `run` is released first.
 */
struct WorkerState {
    sol::state lua;
    sol::protected_function run;
};

}  // namespace vibe::lua::detail
