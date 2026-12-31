#pragma once

/**
 * @defgroup vibe_layers Application layers
 * Vibe starts in the command-line application, runs a Lua spell, and gives it source discovery, parsing,
 * cross-file context, optional semantic analysis, and rendering. The groups below describe the boundaries
 * between those parts. See `src/README.md` and the README in each source directory for contributor guides.
 */

/**
 * @defgroup vibe_app Command-line application
 * Parses commands, finds spells, configures shared execution and logging, and reports spell outcomes.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_core Core model and execution
 * Defines the source and documentation model shared by all layers, strong path and text types, and the
 * process-wide worker pool. This layer has no knowledge of Lua or output formats.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_util Supporting utilities
 * Owns Tree-sitter handles and queries, file and pattern helpers, Markdown conversion, and diagnostics.
 * These are mechanisms used by the other layers, rather than application policy.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_parse Source extraction
 * Parses each C++ file independently into a Context and extracts Doxygen comments and authored pages.
 * Multi-file processing hands those contexts to the context layer for merging and reference resolution.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_relic Saved scans
 * Saves the merged context of a scan in the user's cache directory, and restores it while no file changed. It knows the
 * model, but not how files are scanned.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_live Live events
 * Waits for editor messages and changed files, for spells that keep running.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_context Cross-file context
 * Merges declarations and definitions, normalizes type and callable identities, and resolves names,
 * relationships, and documentation references across scanned files.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_analysis On-demand code analysis
 * Builds a project over the merged model and source trees. A spell can ask for declaration and call
 * resolution, types, or statement-level control flow; the corresponding indexes are built on demand.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_render Output and templates
 * Serializes the model for Lua and Inja, renders templates, and handles output-specific escaping.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_lua Lua scripting API
 * Run documentation spells and use the `vibe` functions exposed to Lua for file discovery, parsing, rendering, and
 * output.
 * @ingroup vibe_layers
 */

/**
 * @defgroup vibe_treesitter Tree-sitter parsing
 * Parse C++ and doc comment source with the Tree-sitter wrappers, then traverse nodes and run syntax queries.
 * @ingroup vibe_util
 */

/**
 * @defgroup vibe_templates Template engine
 * Render documentation with Inja templates, cached template files, and Vibe template callbacks.
 * @ingroup vibe_render
 */

/**
 * @defgroup vibe_cpp_api C++ documentation API
 * Scan source files, work with the extracted documentation model, and generate reports from C++.
 * @ingroup vibe_layers
 */
