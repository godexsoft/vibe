# Changelog

## 0.2.0

### Breaking changes

- The functions of `vibe` are grouped into modules, and the old names are gone. Spells written for 0.1.0 need the new names:

  | 0.1.0                                             | 0.2.0                                                    |
  | ------------------------------------------------- | -------------------------------------------------------- |
  | `vibe.message("info", text)`, `"warn"`, `"error"` | `vibe.log.info(text)`, `vibe.log.warn`, `vibe.log.error` |
  | `vibe.fatal`, `vibe.status`                       | `vibe.log.fatal`, `vibe.log.status`                      |
  | `vibe.addFixit`, `vibe.fixits`                    | `vibe.fixits.add`, `vibe.fixits.list`                    |
  | `vibe.applyFixits`, `vibe.clearFixits`            | `vibe.fixits.apply`, `vibe.fixits.clear`                 |
  | `vibe.insert`, `vibe.replace`, `vibe.replaceSpan` | the same names in `vibe.fixits`                          |
  | `vibe.findFiles`, `vibe.readFile`                 | `vibe.files.find`, `vibe.files.read`                     |
  | `vibe.writeFile`, `vibe.writeFilesParallel`       | `vibe.files.write`, `vibe.files.writeAll`                |
  | `vibe.extractContext`, `vibe.processSources`      | `vibe.context.extract`, `vibe.context.process`           |
  | `vibe.mergeContexts`                              | `vibe.context.merge`                                     |
  | `vibe.parseCpp`, `vibe.parseType`                 | `vibe.cpp.parse`, `vibe.cpp.parseType`                   |
  | `vibe.compilationDatabase`, `vibe.branchStates`   | the same names in `vibe.cpp`                             |
  | `vibe.renderTemplate`, `vibe.renderTemplateFile`  | `vibe.templates.render`, `vibe.templates.renderFile`     |
  | `vibe.renderCachedTemplateFile`                   | `vibe.templates.renderCached`                            |
  | `vibe.renderTemplatesParallel`                    | `vibe.templates.renderAll`                               |
  | `vibe.freezeTable`                                | `vibe.templates.freeze`                                  |
  | `vibe.isInteractive`                              | `vibe.tui.isInteractive`                                 |

- `lint` writes its findings to stdout instead of stderr, as one line each: `src/a.cpp:12:5: warning: use std::make_unique [no-raw-new]`.
- `lint` has two new checks that run by default, `no-raw-new` and `prefer-string-view`, and `no-raw-loops` finds more counted loops. Use `checks=*:-no-raw-new:-prefer-string-view` to leave the new ones out.

### New

- Vibe saves its scans as _relics_ and reuses them, so only new and changed files are scanned. `vibe relics` lists them, and `vibe relics purge` removes them.
- `lint` remembers which files were clean and checks only those that can have new findings. `clean=check` checks all of them.
- `vibe cast lsp` is an experimental language server that shows findings and offers fixes in your editor.
- `vibe cast --format json` writes findings and fixes as JSON.
- On a terminal, findings come with colors and the line of source they are about.
- Spells report what they find with `vibe.findings.add`, keep a project up to date with `project:update`, and wait for input and changed files with `vibe.events`.
- `VIBE_PROFILE=1` shows where the time of a spell goes, with the time of each lint check.

### Faster

- Merging, documentation links, and name lookup take much less time in large projects.
- `symbol-jump`, `symbol-browser`, and `project-browser` load only what they show.

### Fixed

- `lint files=... symbols=...` no longer misses findings when the two name the same file differently.
- Calls of macros with a body, such as `TEST(Suite, Name) { ... }`, no longer count as functions that code can call.

## 0.1.0

First public release of Vibe, a C++ source analysis tool with Lua spells.

- Run bundled and project defined checks, including documentation, architecture, use after move, and optional access checks.
- Generate HTML and XML API references, an LLM context bundle, and project maps.
- Browse symbols and dependencies in a terminal interface, and review lint findings on a Git diff.
- Install with Nix or run the multi architecture Docker image.

Vibe reads C++ on a best effort basis; it does not replace a compiler or fully preprocess source files.
