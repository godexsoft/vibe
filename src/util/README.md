# Supporting utilities

This directory holds reusable mechanisms used by the application layers. [The utility Doxygen topic](../core/topics.hpp) is `vibe_util`; `vibe_treesitter` collects the Tree-sitter wrapper API.

`treesitter*.hpp` owns grammar handles, parsed trees, nodes, cursors, and syntax queries. Nodes refer to a tree and its source text, so callers must keep both alive while using them. `file_io.*` and `file_pattern.*` handle input and file matching. `markdown.*` converts Markdown used in documentation. `output.*` installs logging and handles messages. `sharded_cache.hpp` is a string-keyed cache for many threads. The remaining small headers cover ranges, hashing, string patterns, and error propagation. `detail/` holds implementation helpers for these facilities.

Put general-purpose adapters here when they have no knowledge of `Context`, spell policy, or output format. A new semantic rule belongs in `context/` or `analysis/`; a new CLI behavior belongs in `app/`.
