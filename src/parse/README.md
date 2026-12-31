# Source extraction

Parsing converts one source file into declarations, relationships, documentation comments, and authored pages. [The source extraction Doxygen topic](../core/topics.hpp) is `vibe_parse`.

`source_processing.*` provides the public entry points. `parseCpp` returns a Tree-sitter tree; `extractContext` scans source text or a pre-parsed tree. `processSources` reads files in parallel, extracts per-file contexts, merges them, and can retain selected trees for later analysis. `source_scan.*` does this work: it keeps the result of each file, so that an update scans only changed files and merges again. `scanner.*` dispatches syntax nodes to handlers in `detail/`; `detail/doc_attachment.*` attaches comments to declarations, and `detail/doc_extractor.*` interprets Doxygen comments and Markdown pages. `detail/context_extraction.*` turns one source or page into a context, and `detail/grammar.hpp` contains syntax helpers.

One scanner sees one file. Cross-file declarations, inherited relationships, and documentation references are settled after extraction by `context/`. Callers can defer documentation resolution when they only need declarations. If a new C++ construct changes the model, add its extraction in `detail/`, then check how it merges and how Lua and rendering expose it.
