# On-demand code analysis

This layer answers semantic questions for lint and inspection spells. [The analysis Doxygen topic](../core/topics.hpp) is `vibe_analysis`.

`Project::load` scans and merges source files, keeping only the trees selected by its options. `Project::file` can parse another file when requested. `Project::update` makes a new project from the changed files and the kept results of the others; the old project stays as it is, so nodes and flows taken from it remain valid. `model_index.*` indexes the merged declarations. `resolver.*`, `type_ref.*`, and `syntax.*` answer questions about names, calls, expressions, and types in a source tree. `flow.*` builds a statement-level control-flow graph for one function or lambda and supports fact propagation across branches and loops. `discovery.*` follows includes from target files. `node_key.hpp` keys caches by syntax node.

Indexes, per-file resolvers, and flows are built on first use and cached for the project's lifetime. Several threads may query one `Project`: each holds `File::mutex` around queries on that file, the shared scope lookup caches are locked internally, and type rules and flow policy must not change while a `Project::Concurrent` guard is alive. `project:parallel` in `src/lua/detail/project_bindings.cpp` runs one Lua state per worker thread on this basis. Unknown or ambiguous answers should remain explicit so a spell can decide whether it has enough evidence to report a finding.

When extending a lint feature, prefer the existing project queries over repeating name or type resolution in Lua. Keep syntax-node lifetime tied to the project's retained or reparsed tree.
