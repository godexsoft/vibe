# Source architecture

Vibe is a C++ executable that runs Lua spells over C++ source. `main.cpp` wires command parsing, process setup, command execution, and exit status. The directories below own the work behind that entry point. [The Doxygen group definitions](core/topics.hpp) give the same map in generated API documentation.

```text
main.cpp → app → lua (spells)
                   ├→ parse → context → analysis
                   │    ↕
                   │  relic (saved scans)
                   ├→ live (editor messages, changed files)
                   └→ render
core supplies the shared model and execution resources.
util supplies Tree-sitter, files, Markdown, and diagnostics.
```

This is a runtime path, not a complete include graph. For example, analysis uses context's lookup rules and parse's trees; rendering consumes core's model. A spell asks for what it needs: a documentation spell may only use the merged `Context`, while a lint spell may retain trees and ask `Project` for types or flow.

| Directory                      | Responsibility                               | Start here                                 |
| ------------------------------ | -------------------------------------------- | ------------------------------------------ |
| [app](app/README.md)           | CLI commands, spell lookup, startup and exit | `application.hpp`, `command_line.hpp`      |
| [core](core/README.md)         | Shared model and execution resources         | `types.hpp`, `execution.hpp`               |
| [util](util/README.md)         | Tree-sitter and general infrastructure       | `treesitter_node.hpp`, `file_io.hpp`       |
| [parse](parse/README.md)       | Per-file syntax and documentation extraction | `source_processing.hpp`, `scanner.hpp`     |
| [relic](relic/README.md)       | Saved scans of unchanged projects            | `store.hpp`, `scan_key.hpp`                |
| [live](live/README.md)         | Editor messages and changed files            | `event_source.hpp`, `file_watch.hpp`       |
| [context](context/README.md)   | Cross-file merging and name resolution       | `context_merger.hpp`, `scope_lookup.hpp`   |
| [analysis](analysis/README.md) | Lazy semantic queries and control flow       | `project.hpp`, `resolver.hpp`, `flow.hpp`  |
| [render](render/README.md)     | JSON conversion and templates                | `serialization.hpp`, `template_engine.hpp` |
| [lua](lua/README.md)           | Spell runtime and Lua bindings               | `lua_script_runner.hpp`, `lua_api.hpp`     |

The C++ API comments document individual contracts. The [Lua API](../docs/lua_api.md) documents what spells see; [spells](../docs/spells.md) describes the bundled Lua programs. When changing a model field, check extraction, merging, serialization, Lua conversion, and output templates that consume it.
