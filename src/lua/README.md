# Lua spell runtime

This layer connects Lua spells to the C++ application. [The Lua Doxygen topic](../core/topics.hpp) is `vibe_lua`; the [Lua API reference](../../docs/lua_api.md) describes the spell-facing values and functions.

`lua_script_runner.*` creates the Lua state, registers the `vibe` table, runs a spell, and distinguishes success from reported findings. `lua_api.*` exposes file discovery, parsing, source processing, rendering, and other native operations. `finding_session.*` and `fixit.*` keep the findings and fixes that a spell registers until it ends. `lua_types.*` defines result and argument types. `detail/` contains conversions and bindings for the merged project, Tree-sitter objects, native analysis context, and terminal UI.

Bindings translate ownership, errors, and C++ values into Lua. A spell receives results through `LuaResult`; callers must handle a failed result before using its value. Keep semantic logic in C++ `context/` or `analysis/` where spells can share it, and keep binding code focused on adapting that logic to the public Lua API.
