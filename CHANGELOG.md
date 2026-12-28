# Changelog

## 0.1.0

First public release of Vibe, a C++ source analysis tool with Lua spells.

- Run bundled and project defined checks, including documentation, architecture, use after move, and optional access checks.
- Generate HTML and XML API references, an LLM context bundle, and project maps.
- Browse symbols and dependencies in a terminal interface, and review lint findings on a Git diff.
- Install with Nix or run the multi architecture Docker image.

Vibe reads C++ on a best effort basis; it does not replace a compiler or fully preprocess source files.
