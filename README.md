# <img src='./docs/logo.svg' width='40' valign="top" /> Vibe

[![build](https://github.com/godexsoft/vibe/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/godexsoft/vibe/actions/workflows/build.yml?query=branch%3Amain)
[![sanitizers](https://github.com/godexsoft/vibe/actions/workflows/sanitizers.yml/badge.svg?branch=main)](https://github.com/godexsoft/vibe/actions/workflows/sanitizers.yml?query=branch%3Amain)
[![clang-tidy](https://github.com/godexsoft/vibe/actions/workflows/tidy.yml/badge.svg?branch=main)](https://github.com/godexsoft/vibe/actions/workflows/tidy.yml?query=branch%3Amain)
[![codecov](https://codecov.io/gh/godexsoft/vibe/graph/badge.svg)](https://codecov.io/gh/godexsoft/vibe)<br />
[![mutants killed](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Fgodexsoft%2Fvibe%2Fbadge-data%2Fmutation.json)](https://github.com/godexsoft/vibe/actions/workflows/mutation.yml?query=branch%3Amain)
[![last fuzzed](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Fgodexsoft%2Fvibe%2Fbadge-data%2Ffuzz.json)](https://github.com/godexsoft/vibe/actions/workflows/fuzz.yml?query=branch%3Amain)
[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2Fgodexsoft%2Fvibe.svg?type=shield)](https://app.fossa.com/projects/git%2Bgithub.com%2Fgodexsoft%2Fvibe?ref=badge_shield)

> **If you liked it, then you shoulda put a lint on it.**

The Beyoncé Rule says "if you liked it, then you shoulda put a CI test on it": what CI does not check, nobody
is obliged to keep working. Vibe applies the same idea to your house rules: naming, layering, documentation,
anything your team cares about. Each rule becomes a lint that runs in CI, and the lint can fix what it finds.

Vibe parses C++ with Tree-sitter into a model of declarations, doc comments, and call graphs. Small Lua
scripts called _spells_ read that model. Describe a rule to an LLM, let it write the spell, and run it with
`vibe cast`: locally, in CI, or as a pre-commit hook. No clang plugin required.

Vibe reads source on a best-effort basis; it is not a compiler. It does not fully preprocess or resolve C++,
so treat its results accordingly. See [scope and limitations](docs/limitations.md).

## Install

```sh
nix run github:godexsoft/vibe -- spells                                   # try it with Nix
nix profile install github:godexsoft/vibe                                 # install with Nix
docker run --rm -v "$PWD:/src:ro" godexsoft/vibe:dev cast lint paths=src  # or use Docker
```

To build from source, see [Development](#development).
For a tagged Nix build to report its release version, opt into tag lookup:
`VIBE_LOOKUP_RELEASE_TAG=1 nix run --impure github:godexsoft/vibe/v0.1.0 -- --version`.

## Quick start

From the root of a C++ project:

```sh
vibe spells                                              # list the spells you can cast
vibe help lint                                           # show a spell's usage and parameters
vibe cast lint paths=src                                 # run every lint check
vibe cast check-doc paths=include                        # audit public API documentation
vibe cast html-doc paths=include root=. output=api-docs  # generate an HTML reference site
```

Spells take `key=value` arguments. The [spells guide](docs/spells.md) covers each one.

## Relics

Vibe saves the result of a scan in your user cache directory. Such a saved scan is called a relic. The next spell that scans
the same files loads it instead, as long as their content is the same. When some files changed, were added, or are gone, Vibe scans
only the new content and takes the rest from the relic that has the most of it.
Times do not matter, so a relic is still good after switching branches back and forth or for a new checkout in the same directory.
Every build of a release can use the relics of that release, and each development build only its own.

```sh
vibe relics        # list the relics of the project in the current directory, and whether they are current
vibe relics purge  # remove them
```

`vibe cast lint` also remembers which files were clean, and checks only files that changed, had findings, or use a declaration
that changed. [The spells guide](docs/spells.md#shared-lint-runner) explains how a check of your own can take part.

Each project keeps its 8 most recently used relics, up to 1 GB in total. Set `VIBE_RELIC_DIR` to store relics elsewhere, or
set it to nothing (`VIBE_RELIC_DIR= vibe cast ...`) to neither use nor save any. [Relics in CI](docs/spells.md#relics-in-ci)
shows how pull requests can use the relics of `main`.

## Fixits

Vibe has basic fixit support. A check can propose an edit along with each finding:

```sh
vibe cast lint fix=preview   # show the proposed edits
vibe cast lint fix=apply     # apply them, then lint again
vibe cast diff-review        # review findings on your diff; press f to pick fixes and apply them
```

Every edit is checked before anything is written. If a file changed since lint read it, or two fixes overlap,
nothing is written. In `diff-review` you can apply overlapping fixes one at a
time. Edits replace the smallest source range and preserve line endings; Vibe does not reformat code.

The bundled `pragma-once` check adds `#pragma once` and converts simple include guards. Vibe's own checks in
[`.spells/`](.spells) fix code layout, doc comment style, and implicit `std::optional` and `std::expected`
tests. To add a fix to your own check, return a `fix` with the finding or call `vibe.fixits.add`; see the
[Lua API](docs/lua_api.md).

## Write your own spell

This spell requires functions that return `bool` to read like questions:

```lua
-- Usage: vibe cast bool-names paths=src
local files = vibe.files.find({ vibe.args.paths or 'src' }, { '.*\\.(h|hpp|cpp)$' }):value()
local context = vibe.context.process(files, true):value()

local function readsLikeQuestion(name)
    for _, prefix in ipairs({ 'is', 'has', 'can', 'should', 'contains', 'matches' }) do
        if name == prefix or name:match('^' .. prefix .. '[%u_]') then return true end
    end
    return name:match('^operator') ~= nil
end

local findings = 0
for _, fn in ipairs(context.functions or {}) do
    local name = fn.name:match('([^:]+)$')
    if fn.returnType == 'bool' and not readsLikeQuestion(name) then
        local at = (fn.locations or {})[1] or fn.location
        vibe.log.warn(('%s:%d: name %s like a question'):format(at.file, at.start.line, name))
        findings = findings + 1
    end
end
return findings == 0
```

Save it as `.spells/bool-names.lua` and run `vibe cast bool-names`. A spell that returns `false` exits with
status 1, so it can gate CI or a pre-commit hook as it is.

To make it part of `vibe cast lint`, put it in `.spells/lib/lint_checks/` as a module with a `name` and a
`run(env)` function. The [spells guide](docs/spells.md#shared-lint-runner) describes the interface.

To vibecode a spell, give your agent the [Lua API](docs/lua_api.md), the [spells guide](docs/spells.md), and a
similar bundled spell. Then describe the rule, for example "fail if anything under `core/` calls into the `ui`
namespace".

## Bundled spells

| Spell                   | What it does                                                                     |
| ----------------------- | -------------------------------------------------------------------------------- |
| `lint`                  | Runs every lint check over one shared project, with optional fixits              |
| `lsp`                   | Lints files in your editor as you open and save them (experimental)              |
| `diff-review`           | Reviews your diff with lint findings: stage hunks, view code in context, fix     |
| `lint-doc`              | Reports broken documentation comments                                            |
| `check-doc`             | Audits public API documentation coverage                                         |
| `check-examples`        | Compiles the C++ examples in doc comments                                        |
| `check-use-after-move`  | Reports uses of a variable after `std::move`                                     |
| `check-optional-access` | Reports `std::optional` dereferences with no earlier check                       |
| `architecture`          | Checks include dependencies for cycles and module boundaries                     |
| `architecture-explorer` | Explores module, file, type, and call dependencies with source evidence in a TUI |
| `api-changes`           | Compares the public API against a saved baseline                                 |
| `change-impact`         | Lists the callers and derived records affected by a change                       |
| `html-doc`              | Generates a multipage HTML reference site with search                            |
| `xml-doc`               | Emits Doxygen-compatible XML for [Znai](docs/znai.md)                            |
| `llm-doc`               | Writes compact, source-linked context for coding agents                          |
| `project-map`           | Maps namespaces and records with Graphviz                                        |
| `symbol-jump`           | Emits a symbol index for fzf                                                     |
| `symbol-browser`        | Browses symbols in a terminal interface and opens the chosen one in your editor  |
| `project-browser`       | Explores namespaces, classes, functions, and concepts in a terminal interface    |

## Running spells

`vibe cast <name>` looks for `<name>.lua` in `spells/` and `.spells/`, then `~/.config/vibe/spells/`,
`~/.vibe/spells/`, and the bundled spells. `vibe spells` shows which one wins. Run any Lua file with
`vibe cast --spell path/to/spell.lua`.
`vibe help <name>` reads the winning spell's header comments and prints its usage, parameters,
and notes without running it. Pass a spell root before `help` to look in another project.

`vibe cast` exits with 0 on success and 1 on findings or failure. Before `cast`, `-j N` sets the size of the
shared thread pool and `-v` adds debug logging; after the spell name, `--log-file PATH` keeps a log. To use Vibe as a
pre-commit hook, see the [setup guide](docs/spells.md#pre-commit-hooks).

**Spells are executable Lua, not sandboxed rules.** Running a repository's spells or hooks can execute code
supplied by a contributor. Review spell changes before running them locally or in CI, and keep secrets and write
credentials out of jobs that run unreviewed code. See [trusting spells in CI](docs/spells.md#trusting-spells-in-ci).

## Development

Vibe builds with CMake inside a [Nix](https://nixos.org/) shell that provides the compilers and every
dependency. Run `nix develop .`, or `direnv allow` once with [direnv](https://direnv.net/). The `.#clang`,
`.#gcc`, `.#asan`, `.#ubsan`, and `.#tsan` shells select a toolchain or sanitizer.

```sh
cmake -B build -GNinja
cmake --build build
ctest --test-dir build --output-on-failure
```

Run `pre-commit run --all-files` before committing. The hooks for Vibe's own rules use `build/vibe`, so build it
first, and again after changes to the C++ code or a pull.

## Documentation

- [Spells guide](docs/spells.md) and [Lua API](docs/lua_api.md)
- [Source architecture](src/README.md)
- [Templates](docs/template_format.md), [LLM context](docs/llm_context.md), and [Znai](docs/znai.md)
- [C++ syntax support](docs/cpp_syntax_support.md) and [scope and limitations](docs/limitations.md)
- [Roadmap](ROADMAP.md)
- [Changelog](CHANGELOG.md)

## License

Vibe is available under the [MIT License](LICENSE.md). [Third-party notices](THIRD_PARTY_NOTICES.md) list the
dependencies and their licenses.

[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2Fgodexsoft%2Fvibe.svg?type=large)](https://app.fossa.com/projects/git%2Bgithub.com%2Fgodexsoft%2Fvibe?ref=badge_large)
