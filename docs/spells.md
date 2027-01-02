# Vibe spells

Spells are the bundled Lua workflows. Each spell uses the Lua API; its templates
or analysis logic define the output. Their findings and generated output reflect
Vibe's [best-effort source model](limitations.md).

`vibe cast <name>` runs the nearest `<name>.lua` among these directories, searched
in order:

1. `spells/` in the spell root, the current directory unless one is named;
2. `.spells/` in the spell root, for a project's own spells;
3. `~/.config/vibe/spells/`, or `$XDG_CONFIG_HOME/vibe/spells/` when that is set;
4. `~/.vibe/spells/`;
5. `$VIBE_BUNDLED_SPELLS`, when set;
6. `share/vibe/spells` beside an installed `vibe` binary.

A spell in the root therefore wins over a user spell of the same name. A new Lua
file in any of these directories is available by name without changing the CLI;
files in their subdirectories, such as `lib/` and `templates/`, are what spells
load, not spells. `vibe spells` shows every spell a cast can name, the file it runs,
the first line of its header comment, and the files of the same name it hides:

```sh
./build/vibe spells
./build/vibe ../my-project spells
```

`vibe help <name>` displays the nearest spell's header documentation without executing it:

```sh
./build/vibe help architecture
./build/vibe ../my-project help architecture
```

The help command prints the first comment as a summary, `Usage:` or `Example:` lines as
invocations, the `key=value` parameters found in those lines, and the remaining header comments
as notes. Values in usage lines are examples, not necessarily defaults. Add a `Usage:` comment
near the top of a custom spell to make it appear in help.

## Trusting spells in CI

Vibe runs spells as ordinary Lua with access to files, processes, and the environment
of the user or CI runner. It does not sandbox them. A contributor can add or change a
spell, a library it loads, or the hook or workflow that runs it. Treat those changes
like changes to any other executable script: inspect them before running them on
your machine or in a privileged job.

The bundled `lint` spell also executes a project's `.spells/lint-config.lua` and
loads every module under `.spells/lib/lint_checks/` during check discovery. Naming
only bundled checks does not prevent that project code from running. Project spells
in `spells/` or `.spells/` can also take precedence over bundled spells; use
`vibe spells` to see which file a name resolves to.

For pull requests from contributors whose code you have not reviewed:

- Require maintainer approval before running workflows from outside contributors,
  and review changes to spells, their loaded files, hooks, and workflows before
  approving a run. Approval allows that code to execute; it is not a sandbox.
- Run Vibe in a job without secrets or write credentials. Give `GITHUB_TOKEN` only
  the permissions the job needs (for a read-only check, `permissions: { contents: read }`).
  Prefer an isolated, short-lived runner for code you do not trust.
- Do not use `pull_request_target` to check out and execute an untrusted pull
  request's code. If you need checks before reviewing project scripts, run a
  trusted spell that reads the pull request as data and does not load any of its
  Lua files; the bundled `lint` spell does load project Lua files.

See GitHub's guidance on [fork workflow approvals](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/approve-runs-from-forks)
and [running untrusted code with `pull_request_target`](https://docs.github.com/en/actions/reference/security/securely-using-pull_request_target).

The container image sets `VIBE_BUNDLED_SPELLS` to the spells shipped in the
image. Mount a project at `/src`; its `spells/` and `.spells/` then take precedence
over the bundled versions. On macOS, `tools/build-container.sh` builds the Linux
image with Nix in Docker and loads it locally. On Linux, run `nix build .#image`
and `docker load -i result`. For example:

```sh
docker run --rm -v "$PWD:/src:ro" godexsoft/vibe:dev cast lint-doc paths=src
```

For a terminal browser, allocate a TTY and keep standard input open:

```sh
docker run --rm -it -v "$PWD:/src:ro" godexsoft/vibe:dev cast project-browser paths=src
```

To render HTML while keeping the source mount read-only, mount a separate output
directory:

```sh
mkdir -p vibe-html
docker run --rm -v "$PWD:/src:ro" -v "$PWD/vibe-html:/out:rw" \
  godexsoft/vibe:dev cast html-doc paths=src output=/out
```

The image includes Vibe and its spells, but no C++ compiler or compilation
database. Docker selects the matching architecture when you pull the image.

## Relics in CI

A CI job starts on a clean machine, so without help it scans and checks the whole project every time. When `main` keeps its
[relics](../README.md#relics) in the cache of the CI system, the jobs of pull requests can load them instead. For GitHub Actions, save this as
`.github/workflows/lint.yml` and change `VIBE_VERSION` and the arguments of `lint`:

```yaml
name: Lint

on:
  pull_request:
  push:
    branches: [main]

permissions:
  contents: read

env:
  VIBE_VERSION: 0.2.0

jobs:
  lint:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v7

      - name: Restore the relics of main
        if: github.event_name == 'pull_request'
        uses: actions/cache/restore@v6
        with:
          path: ${{ runner.temp }}/relics
          key: vibe-relics-${{ env.VIBE_VERSION }}-${{ github.sha }}
          restore-keys: vibe-relics-${{ env.VIBE_VERSION }}-

      - name: Lint
        run: |
          mkdir -p "$RUNNER_TEMP/relics"
          docker run --rm --user "$(id -u):$(id -g)" \
            -v "$PWD:/src:ro" \
            -v "$RUNNER_TEMP/relics:/relics" -e VIBE_RELIC_DIR=/relics \
            "godexsoft/vibe:$VIBE_VERSION" cast lint paths=src

      - name: Save the relics for pull requests
        if: ${{ !cancelled() && github.ref == 'refs/heads/main' }}
        uses: actions/cache/save@v6
        with:
          path: ${{ runner.temp }}/relics
          key: vibe-relics-${{ env.VIBE_VERSION }}-${{ github.sha }}
```

- Only pushes to `main` save relics, and each starts with none, so the cache entries do not grow. Pull requests can read the
  entries of `main` but cannot change them.
- The version is part of the key because only the same release can use a relic. After an update of Vibe, jobs scan again until `main` has
  saved a relic with the new version. Do not use `latest` or `dev` here: what they name changes, and the key would not.
- Relics belong to a project directory, so mount the project at the same place in both kinds of runs. Give `lint` the same
  arguments, because other settings of a check make it check all files.
- On GitHub, a repository has 10 GB for its cache by default. Entries that nobody used for 7 days are removed, and beyond the limit those
  unused for the longest time.

A pull request then scans only the files it changes, and `lint` [checks only files](#shared-lint-runner) that changed, had
findings on `main`, or use a declaration that changed. Every push to `main` starts without relics, so it checks all files.

## Pre-commit hooks

Install `vibe` on your `PATH` first, for example with `nix profile install` or
`cmake --install`. The [hook manifest](../.pre-commit-hooks.yaml) uses
`language: system`, so pre-commit runs that installed binary. After the fresh
public repository has a release tag, add this to your project's
`.pre-commit-config.yaml`, replacing the tag:

```yaml
repos:
  - repo: https://github.com/godexsoft/vibe
    rev: RELEASE_TAG
    hooks:
      - id: vibe-lint-doc
        args: [paths=include:src]
      - id: vibe-check-doc
        args: [paths=include:src, public_paths=include]
```

Run `pre-commit install` in the project. The hooks scan the configured paths
when a C++ file is staged; they do not receive staged file names. Set `paths=`
to directories that exist in your project. The optional `vibe-lint-doc-style`
hook requires a project-owned `.spells/lint-doc-style.lua` and is not part of
the bundled spell set.

To cast from another directory, name the spell root before `cast`, or pass a
spell's file with `--spell`:

```sh
./build/vibe cast html-doc                          # spells/html-doc.lua
./build/vibe . cast html-doc                        # the same
../vibe/build/vibe ../vibe cast html-doc      # ../vibe/spells/html-doc.lua
../vibe/build/vibe cast --spell my-spell.lua     # any Lua file
```

Paths given to a spell, such as `paths=` or `output=`, are relative to the
current directory, not to the spell root. A spell finds its own templates and
libraries through `vibe.spellDir`, so the bundled spells work from any
directory.

A spell starts with a comment whose first line summarizes it, which `vibe spells`
shows. It should return `true` when it completes successfully. A checker can
return `false` when it completed but found user-level issues;
this produces a nonzero exit code without reporting a Lua execution failure.

Pass spell settings as `key=value` arguments after the spell name. They appear
in Lua as strings in `vibe.args`; duplicate or malformed keys are rejected.
Bundled spells take their configuration from `key=value` arguments.
For example:

```sh
./build/vibe cast html-doc paths=../project/src root=../project output=output/project
```

The Python checkers in `tools/` validate generated output for Vibe development.

| Purpose                        | Script                                               | Output                                          |
| ------------------------------ | ---------------------------------------------------- | ----------------------------------------------- |
| Multipage HTML reference       | [`html-doc.lua`](../spells/html-doc.lua)             | `output/html/`                                  |
| Compact LLM context            | [`llm-doc.lua`](../spells/llm-doc.lua)               | `output/llm/`                                   |
| Doxygen XML for Znai           | [`xml-doc.lua`](../spells/xml-doc.lua)               | `output/xml/`                                   |
| Shared C++ lint runner         | [`lint.lua`](../spells/lint.lua)                     | Terminal diagnostics for selected checks        |
| Public API documentation audit | [`check-doc.lua`](../spells/check-doc.lua)           | Terminal report                                 |
| Broken documentation check     | [`lint-doc.lua`](../spells/lint-doc.lua)             | Terminal diagnostics                            |
| C++ example compilation        | [`check-examples.lua`](../spells/check-examples.lua) | Terminal diagnostics and generated `.cpp` files |
| C++ symbol picker              | [`symbol-jump.lua`](../spells/symbol-jump.lua)       | TSV on stdout                                   |
| Graphviz project map           | [`project-map.lua`](../spells/project-map.lua)       | DOT and SVG                                     |

Vibe's own house-style spells, including layout, documentation style, magic literals,
raw concurrency, schema coverage, and explicit optional checks, live in
[`.spells/`](../.spells/) and are examples for project-specific checks.

`lint-magic-literals` suggests a named `kConstant` for string and numeric literals.
It skips empty strings and `"{}"`, include paths, enum values, direct literals
inside named `const` or `constexpr` initializers, integer values `0`–`4` (and
their negatives), floating values `0.0`, `1.0`, and `100.0`, bit-field widths,
format arguments passed directly to the `std::format` family, literals inside
GoogleTest assertions (`EXPECT_*`, `ASSERT_*`) and the failure messages streamed
after them, and raw strings that span lines, which embed sources or documents. It still
reports other presentation text, parser names,
schema keys, and literals passed to calls inside a constant initializer.
Run it with `paths=src:include`;
findings include the source line and column.

`lint-raw-concurrency` keeps concurrency on the shared stdexec execution context.
It reports `#include` of `<thread>`, `<future>`, `<pthread.h>`, and `<threads.h>`;
the `std` names `thread`, `jthread`, `this_thread`, `async`, `launch`, `future`,
`shared_future`, `promise`, and `packaged_task`, including members such as
`std::thread::hardware_concurrency`; identifiers that start with `pthread_` or
`thrd_`; and the stdexec contexts that start their own threads,
`exec::static_thread_pool`, `exec::single_thread_context`, and
`exec::timed_thread_context`. Mutexes, atomics, and stdexec algorithms stay
allowed. Comments and strings never match, because the check reads the parsed
tree. The `ignores` table in [Vibe's lint configuration](../.spells/lint-config.lua) exempts
`src/core/execution.hpp` and `src/core/execution.cpp`, which own the shared pool
and timer.

`lint-schema-coverage` keeps a data model and its serializers in step. It walks
every record reachable from `schema_root` through data member types, including
nested records and template arguments such as `std::vector<Item>`, and reports
each non-static data member that no file in `schema_files` reads with `.` or `->`.
Reads count through local references and range-for variables, because the check
asks the project for each receiver's type; a read whose receiver type is unknown,
as in a generic lambda, counts for every model member of that name. A member or
record documented with `@internal` is exempt, and the walk does not continue past
an internal record. Without `schema_root` the check does nothing; the `settings`
table in [`lint.lua`](../spells/lint.lua) points it at `::vibe::Context` and
`src/render/context_schema.hpp`, so every model field reaches spells and
templates or is marked as an implementation detail.

`lint-code-layout` requires each initializer after the first to start on its
own line with a comma aligned to the colon:

```cpp
Example::Example()
    : first_(1)
    , second_{3}
{}
```

It also rejects `private:` labels before a class's first `public:` or
`protected:` label, where members are already private by default.

Its `bool-name` rule asks functions that return `bool` to read like questions.
A name passes when it starts with `is`, `has`, `can`, `should`, `contains`, or
`matches` as a whole word, as in `isReady` or `has_value`, but not `island`.
Operators pass. Pass `bool_prefixes=try,goto` to accept more prefixes.

Its `string-format` rule flags a chain of three or more operands joined with
`+` when one of them is recognizably a string: a string literal, a call to
`std::string`, `std::to_string`, or `std::format`, a `.string()`, `.str()`, or
`.substr()` call, or a name declared as `std::string` in the enclosing function
or lambda. Write such strings with `std::format` instead:

```cpp
auto message = "Spell '" + name + "' not found";            // flagged
auto message = std::format("Spell '{}' not found", name);   // preferred
```

The rule cannot see types, so chains of names declared elsewhere, such as
members or `auto` variables, go unchecked.

The same rule flags a local `std::ostringstream` or `std::stringstream` that is
only written with `<<` and then read with `.str()`:

```cpp
std::ostringstream message;                                 // flagged
message << err.what() << '\n' << program.help().str();
return message.str();

return std::format("{}\n{}", err.what(), program.help().str());   // preferred
```

A stream that is passed elsewhere, reset with `.str("")`, read with `>>`, or
filled from another stream's `rdbuf()` is left alone.

By default, `html-doc` publishes the sample project. `llm-doc` scans Vibe's
`src` and `tests`, while `check-doc` audits headers under `src`. Pass
`key=value` arguments such as `paths=` and `output=` to select other projects
and outputs.

## Doxygen XML compatibility

`xml-doc` writes an `index.xml` and per-compound XML files for consumers
that read Doxygen's symbol index, member definitions, descriptions, and parameter
lists, such as Znai's `include-doxygen-doc` nodes. It spells types the way
Doxygen does (`Type< Arg > const &`) and links names that resolve to documented
records and member types, because Znai selects an overload by that spelling.
For libfn, run it on the staged headers with their inline ABI namespace removed,
expand the macros libfn's Doxygen configuration predefines, and point `output`
at the build's `xml/` directory:

```sh
./build/vibe cast xml-doc paths=/path/to/docs_include output=/path/to/build/xml \
    'predefined=DEDUCED_RETURN(x)=decltype(auto)'
```

| Argument     | Meaning                                                   | Default         |
| ------------ | --------------------------------------------------------- | --------------- |
| `paths`      | `:`-separated source directories or files                 | `src`           |
| `output`     | Directory for `index.xml` and the compound files          | `output/xml`    |
| `predefined` | `;`-separated macros to expand, as Doxygen's `PREDEFINED` | none            |
| `strip`      | `:`-separated path prefixes removed from locations        | the input paths |

With this XML, Znai builds the whole libfn site and resolves every overload
selector on its pages, and libfn's coverage check passes. Its signature check
still reports listings where the pages record Doxygen 1.12 omissions that the
XML now carries: `constexpr` on variables and some operators, initializers, and
some trailing return types. Those pages need updating when libfn switches.
Names brought in by a using-declaration, such as `fn::unexpected`, are not
linked.

[Publishing with Znai](znai.md) walks through building a site from this XML,
writing selectors that match it, and the libfn setup.

## Multipage HTML reference

```sh
./build/vibe cast html-doc paths=src root=.
python3 tools/check_html_site.py output/html
```

`check_html_site.py` reports broken local links and fragments. `ctest` runs it on
the site generated from `tests/fixtures/html_routes`, and runs
`check_llm_context.py` on Vibe's own LLM context.

The same sources always produce the same files, byte for byte. Each build lists
what it wrote in `.generated-files` inside the output directory; the next build
into that directory removes listed files it no longer writes, such as pages of
removed symbols, and leaves files it did not create.

The generator uses [`spells/templates/html_site/`](../spells/templates/html_site/).
The site has searchable symbols, collapsible class and namespace hierarchies,
browsable inheritance diagrams powered by a locally bundled Cytoscape.js,
browsable source files, source links, member visibility controls, inherited
members, topics, and authored pages. It also scans Markdown files below the
project root. GitHub-style `NOTE`, `TIP`, `IMPORTANT`, `WARNING`, and `CAUTION`
alerts in Markdown render as styled callouts. Pages use bundled syntax
highlighting and work as local files without a server.
Entity URLs follow their qualified names, such as `sample/detail/my_class.html`.
Source views follow repository paths under `sources/`.
Open `relationships.html` to explore class inheritance. Class pages link to a
diagram focused on that class. Separate controls expand base and derived classes
by zero to five hops; the viewer renders at most 200 classes and 500 links.
Select an arrow to see its access, virtual inheritance, written base type, and
source location.
Open `usage.html` to explore class usage in the same bounded view. Separate
controls expand classes this class uses and classes that use it by zero to five
hops. Select an arrow to inspect the fields, member signatures, and calls that
establish the link, with source links where available.
An `@callgraph` directive on a function embeds an interactive graph of its
outgoing calls, including calls inside local lambdas, on the documentation page.
Unresolved calls are shown as dashed nodes. The graph uses the shared
function-path data and has a link to the full call-path viewer. Select an arrow
in either graph to see each call site's source link, known condition, and whether
it is inside a loop. A blue dotted arrow means every call site is conditional;
a purple arrow means at least one call site is inside a loop.
Construction links target a documented constructor when its argument count
identifies one; constructions without a resolved body retain a separate node.
The full call-path viewer has separate caller and callee hop controls (zero to five)
and limits the rendered
view to 200 functions and 500 calls to keep large projects responsive. It opens
at `main` when the project has one, unless the URL selects another function.
Open `namespace-map.html` to explore a namespace's types and other entities,
their membership, inheritance, and resolved aliases. Namespace pages link to
their map; the viewer can include nested namespaces and filter functions or
variables. Large namespaces open as grouped overviews; search for an entity to
inspect its direct type relationships, or select a counted group to browse its
members page by page.

Pass `paths` with colon-separated source directories, `root` with the
repository root, and `output` with the destination. `root_namespace` controls
the namespace prefix hidden in displayed names. By default, full names are shown.
`readme` selects the overview page's Markdown file.
`exclude_markdown` skips colon-separated root-relative files or directories
when collecting authored Markdown pages; it does not exclude scanned C++ files.
Projects can set `exclude_markdown = { "samples", "generated" }` in
`.spells/doc-settings.lua` at the `root` directory. Both `html-doc` and `llm-doc`
read this file. An explicit
`exclude_markdown=` argument replaces that list, including when empty.
The `llm-doc` spell accepts `paths`, `root`, `output`, and `root_namespace`;
`check-doc` accepts `paths` and `public_paths`; `lint-doc` and `symbol-jump`
accept `paths`; `project-map` accepts `paths` and `output`.

The entity styles live in [`entity.css`](../spells/templates/html_site/entity.css).

To document Vibe's own C++ code and project guides instead, run from the
repository root:

```sh
./build/vibe cast html-doc paths=src root=. root_namespace=::vibe \
  output=output/vibe
python3 tools/check_html_site.py output/vibe
```

Open `output/vibe/index.html` for the overview or `pages.html` for the
README, roadmap, and guides.

## LLM context

```sh
./build/vibe cast llm-doc
python3 tools/check_llm_context.py output/llm
```

The generator uses [`spells/templates/llm_context/`](../spells/templates/llm_context/).
It writes a compact codebase map, a searchable symbol catalog, and bounded
Markdown shards. See [the LLM context guide](llm_context.md) for configuration,
retrieval, and a starter prompt.

## Documentation completeness

```sh
./build/vibe cast check-doc
```

The checker prints `file:line` violations for public header declarations in
`src` by default.
It skips private and protected members, `detail` scopes, and
defaulted or deleted callables. Public callables need documentation for named
parameters and non-void returns; templates need documentation for their named
template parameters. Pass
`paths` for scan directories and
`public_paths` for public header directories.
A function or member function with a nonempty `@return` or `@retval` description
does not also need a brief or general description.
The spell returns a findings status and a nonzero exit code when it reports
missing documentation.

## Compile C++ examples

`check-examples` is an example to adapt to a project's build system, compiler,
and documentation examples. The command below assumes a suitable compilation
database at `build/compile_commands.json`; it is not a drop-in CI check.

```sh
./build/vibe cast check-examples paths=src:include compile_commands=build/compile_commands.json
```

`check-examples` scans fenced `cpp`, `c++`, and `cxx` blocks and
`@code` blocks from doc comments. It compiles blocks whose first
nonempty line is `// vibe: compile`. Pass `all=true` to compile every
discovered C++ block, as Vibe's optional manual pre-commit hook does for `src`. For example:

```cpp
/**
 * @code{.cpp}
 * // vibe: compile
 * Widget widget;
 * widget.refresh();
 * @endcode
 */
```

Each marked block becomes a separate translation
unit in `output/examples/`. The generated unit includes its original source file
to preserve declarations and includes, renames any existing `main`, and wraps
the example in a new `main` unless it defines one itself. The spell reuses the
source file's entry in `compile_commands.json` and runs its compiler with
`-c` to produce an object file; headers use the nearest C++ compilation entry. Pass `output=PATH`
to keep generated files elsewhere. A failing example produces a nonzero exit
status and compiler diagnostics at the original comment line.

Generate the compilation database with CMake's
`-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`, or pass the path to an existing database.
The spell checks compilation, including templates and
types used in the example; it does not link or execute examples. Files that
require a particular macro environment or cannot be included as a translation
unit may need a project-specific spell.

## Shared lint runner

```sh
./build/vibe cast lint paths=src
./build/vibe cast lint paths=src checks=code-layout:doc-style
./build/vibe cast lint paths=src checks=*:-magic-literals:-use-after-move
```

`lint` runs the selected checks with one file scan and one project. `checks`
lists check names separated by colons, or `*` followed by `-name` exclusions;
the default `*` runs every check. Unknown names and malformed selections fail
before scanning. Bundled checks are `doc`, `doc-coverage`, `optional-access`,
`use-after-move`, `pragma-once`, `no-raw-loops`, `no-raw-new`, and
`prefer-string-view`. `pragma-once` requires
`#pragma once` as the exact first line of every header and rejects `#ifndef`
guards. `no-raw-loops` reports counted loops and suffix-trimming
`while` loops as candidates for ranges or algorithms. A counted loop advances a
variable by one up to a name, a number, or a size, also when the variable comes
from outside the loop. The check also finds whitespace trimming at string ends
and counted Tree sitter C API scans. It keeps loops whose counter only limits
how often the body repeats, and stateful parser, worklist, tree traversal,
mutable iterator, and coupled cursor loops. `no-raw-new` reports every `new` expression except placement
`new`, because nothing owns the result until it reaches a smart pointer.
`prefer-string-view` reports `char const*` parameters of functions and lambdas. It
allows parameters whose type something else decides: those of `extern "C"` and C
variadic functions, literal operators, and overloads beside one that takes a
`std::string_view`. Use `NOLINT` where a C function needs the terminating null.

`vibe cast --format json lint` writes the findings and fixits as
[JSON](lua_api.md#findings-as-json) for other programs.

All `lint` checks accept `// NOLINT` on the finding's line and
`// NOLINTNEXTLINE` immediately above it. Use `// NOLINTBEGIN` and
`// NOLINTEND` around a region. Add a comma-separated list of Vibe check names
in parentheses to limit a directive, for example
`// NOLINTNEXTLINE(no-raw-loops, code-layout) reason for the exception`.
Without a list, the directive covers every check. Text after a directive is
allowed as an explanation. Region endpoints use the same check list.
An unmatched `NOLINTBEGIN` or `NOLINTEND` is a lint finding; an unclosed
region does not suppress the rest of the file.

The remaining raw loops were reviewed by iteration purpose. Parser and text
scans retain quote, nesting, escape, or cursor state (`analysis/detail/type_parser.cpp`,
`parse/detail/doc_extractor.cpp`, `util/markdown.cpp`). Tree and graph walks
follow parent links, work queues, or a fixed point (`analysis/flow.cpp`,
`analysis/resolver.cpp`). Mutable iterator loops insert or erase elements,
or advance with an error code (`app/command_line.cpp`, `analysis/discovery.cpp`).
Lua table conversion now uses a one based integer range. Bounded depth loops
stop on semantic conditions rather than just the numeric bound.
These cases do not have a direct range substitution that preserves their
control flow; new rules target the simpler structural patterns above.
Every module in `spells/lib/lint_checks/` and `<root>/.spells/lib/lint_checks/`
is a check; adding a file is enough to include it in `*`. Vibe's own modules add
`code-layout`, `bool-names`, `string-format`, `magic-literals`, `no-cout`,
`prefer-has-value`, `raw-concurrency`, `schema-coverage`, and `doc-style` there.
Each module exports `name`, `run(env)`, and flags such as `tree` or
`documentation` when it needs those inputs. `run` returns a list of findings with the
fields of [`vibe.findings.add`](lua_api.md#findings); give `endLine` and `endColumn` when the
check knows them, so that editors mark the right code. Messages that a check prints itself
are not findings: `NOLINT` and editors ignore them. A returned finding may carry a
`fix`, a `vibe.fixits.add` spec that the runner registers, so `fix=preview`,
`fix=apply`, and `diff-review view=fixits` offer it. `prefer-has-value` reports
`std::optional` and `std::expected` values tested implicitly as an `if`
condition and fixes them to an explicit `has_value()` test.

`lint` remembers which files are clean, beside the [relics](../README.md#relics) of the project, and skips them
the next time. A check says with `scope` what its findings in a file depend on:

| `scope`          | A clean file is checked again when                                                                                                    |
| ---------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| `"file"`         | its path or text changes                                                                                                              |
| `"declarations"` | its path or text changes, or a declaration whose name is in the file, or in the types of another declaration that is reached this way |
| none             | always: every run checks all files, for checks that compare files or read others                                                      |

Files with findings or fixits are always checked. A new version of Vibe, a change in any spell of the project, and
other settings of the check make it check all files again. Leave `scope` out when in doubt: a wrong one hides findings.
A check with a scope gets only the files it has to check in `env.targets`, reports findings only in these, and must not
depend on files that `env.project` does not hold. `clean=check` checks all files anyway, as do options that
write a report. Of the bundled checks, `doc` and `doc-coverage` have no scope.

Vibe's project spell names and the bundled names use the same runner:

| Spell                   | Checks                                       |
| ----------------------- | -------------------------------------------- |
| `lint-code-layout`      | `code-layout`, `bool-names`, `string-format` |
| `lint-magic-literals`   | `magic-literals`                             |
| `lint-raw-concurrency`  | `raw-concurrency`                            |
| `lint-schema-coverage`  | `schema-coverage`                            |
| `lint-doc-style`        | `doc-style`                                  |
| `prefer-has-value`      | `prefer-has-value`                           |
| `lint-doc`              | `doc`                                        |
| `check-doc`             | `doc-coverage`                               |
| `check-optional-access` | `optional-access`                            |
| `check-use-after-move`  | `use-after-move`                             |

`architecture` and `check-examples` remain separate spells.

`paths` names the directories to check, `files` reads target files from a
newline-delimited list instead, and `exclude` removes paths from either.

The optional [`.spells/lint-config.lua`](../.spells/lint-config.lua) returns
default `paths`, project `ignores`, and per-check `settings`. Vibe uses it to scan
`src:tests`, skip deliberate fixture violations, count test assertion macros as
optional checks, and configure schema coverage. Command-line arguments override
`paths` and settings. A file that every check ignores
is not parsed. A rule does not apply when `paths` names a directory below it, so
`vibe cast lint paths=tests/fixtures/optional_access` checks those files;
`ignores=off` disables every rule. Vibe's project spell names load `lint.lua`, so
they follow the same rules. Each
check accepts its spell's options, such as `bool_prefixes`, `public_paths`,
`check_macros`, and `move_calls`. `symbols` adds files that the checks use for
declaration lookup, and `discover=includes` adds the targets' transitive
project includes when a flow check runs; checks report only on the targets.
The runner resolves documentation and keeps syntax trees only when selected
checks need them. `optional-access` and `use-after-move` each set their own exit
and assertion calls before running, so one's settings do not affect the other.
When both run, name their reports with `optional_report` and `move_report`
instead of `report`.

## Profiling a spell

Set `VIBE_PROFILE` to any value to see where the time of a spell goes:

```sh
VIBE_PROFILE=1 vibe cast lint paths=src
```

Vibe prints the stages to stderr, each with its total time and number of calls: one report after `vibe.project`,
`project:update`, or `vibe.context.process`, and one for what the spell did afterwards. `lint` adds a stage for each
check that had files to check. Stages that run on several threads add up their time, so a stage can take longer than the
spell. Stages marked `(wall)` show elapsed time. A stage can be part of another one. Results that checks share, such as
types, count for the check that asks first. Spells add stages of their own with
[`vibe.profile.add`](lua_api.md#progress-and-messages).

## Editor diagnostics

`lsp` is an experimental language server. It runs the `lint` checks on a C++ file when you open or save it, shows the
findings in the editor, and offers their fixits as quick fixes.
Each finding comes with its rule and, where the check knows it, the exact code it is about; otherwise its whole line is marked.

```sh
vibe cast lsp paths=include:src
```

Your editor starts this command in the project directory. `paths` names the directories of your project, as for `lint`;
the default is `src`. The server runs every check that `lint` runs, including `doc`, `doc-coverage`, and the checks of your
project, with the ignore rules of `.spells/lint-config.lua`. `checks` selects some of them. In Neovim 0.11 or later:

```lua
vim.lsp.config("vibe", { cmd = { "vibe", "cast", "lsp" }, filetypes = { "cpp" }, root_markers = { ".git" } })
vim.lsp.enable("vibe")
```

The server keeps one project in memory. A save scans only the saved file. When a declaration changed, the server also checks
the other open files. It notices files that another program changes, such as `git checkout`, within a few
seconds. It checks a file when it is saved. Fixes stay in the right place while you edit, but new findings wait for the next save.

After 30 seconds without a change, and when the editor stops it, the server saves its scan as a [relic](../README.md#relics), so that the
next start needs no scan. `save_after=SECONDS` changes the time.

## Broken documentation

```sh
./build/vibe cast lint-doc
```

`lint-doc` checks documented `@param` and `@tparam` names against C++ declarations,
including macros and template parameters of enclosing records. It also reports
unresolved documentation references, invalid includes, and other diagnostics
from the parser. Inline `@see` or `@sa` in prose is flagged because these start
a see-also paragraph; use `@ref` for an inline symbol link. It does not require missing documentation to be added. By default
it scans `src`; pass `paths` with colon-separated source directories.
The spell returns failure when it finds broken documentation, so it can be used
as a CI check.

## Doc comment style

```sh
./build/vibe cast lint-doc-style paths=src:include
```

`lint-doc-style` checks source comment formatting, command spelling, and tag order.
It follows Vibe's house rules, including exceptions
for `///<` member comments and one-line doc comment markers. It reads source text
through the Lua API, so it does not require parsed declarations. By default it
scans `src`; pass colon-separated `paths` to select
other directories. Findings give file, line, category, and suggested correction.

## C++ code layout

```sh
./build/vibe cast lint-code-layout paths=src
```

`lint-code-layout` uses the parsed C++ tree to check spacing rules. A
member with a standalone preceding comment needs a blank line after its
declaration when another member follows; a trailing inline comment is exempt.
The documentation of an enumeration is either all behind the enumerators, as `///<`, or all above
them. It goes behind when every comment is a single-line summary that fits into 120 columns;
one that does not fit moves all of them above, with a blank line after each enumerator. The fixes
convert in both directions. While `doc-style` still has fixes for these comments, only those are
offered, so a second `fix=apply` may be needed.
A function or lambda body with more than two nonblank lines and an earlier statement
needs a blank line before its final top-level `return`. A multiline `if`
statement needs a blank line before the next statement, whether or not it uses
braces. An `if` that fits entirely on one line is exempt. A `for` or `while`
loop needs a blank line before the next statement. Inside a function body, a
comment on its own line needs a blank line before it, unless it starts the body
or follows another comment. Findings
include the file, line, rule, and suggested correction. `paths` accepts
colon-separated source directories.

## Symbol jump with fzf

Run [`tools/symbol-jump.sh`](../tools/symbol-jump.sh) from the Vibe repository
root after installing `fzf`:

```sh
EDITOR=vim tools/symbol-jump.sh src tests
```

The arguments are source directories. With no arguments, the picker scans `src`.
Search by
qualified name or kind, then press Enter to open the selected source line in
`$VISUAL`, `$EDITOR`, or `vi` (in that order). Declarations and definitions are
separate choices when both locations exist.

For scripting, `./build/vibe cast symbol-jump` writes sorted TSV to stdout
with `name`, `kind`, `absolute file`, and `line` columns. Progress goes to stderr.

## Interactive symbol browser

```sh
./build/vibe cast symbol-browser paths=src:include
```

In a terminal, `symbol-browser` opens a full-screen list of every symbol location. Type to filter
by name (space-separated words must all match), choose with the arrow keys, and press Enter to
open the location in `$VISUAL`, `$EDITOR`, or `vi`; Esc leaves without opening anything. Without
a terminal, or with `query=text`, it prints the matching symbols as TSV, like `symbol-jump`. It is
built on the [terminal interface API](lua_api.md#terminal-interfaces).
You can also click a row to select it, click it again to open it, and use the mouse wheel to move.

## Interactive project browser

```sh
./build/vibe cast project-browser paths=src:include root_namespace=::project
```

`project-browser` is a full-screen view of the same model `html-doc` publishes. Its tabs list
namespaces and classes as foldable trees, free functions and concepts as lists, and a search over
every symbol kind. The pane beside the list shows the selection's declaration, location,
documentation, parameters, and, for records, bases, fields, and member functions.

| Key                     | Action                                             |
| ----------------------- | -------------------------------------------------- |
| Tab, Shift-Tab, `1`-`5` | Switch tabs                                        |
| `/`                     | Search; type to filter, Esc clears and then leaves |
| Arrows, PgUp, PgDn      | Move; left and right fold and unfold tree nodes    |
| Ctrl-D, Ctrl-U          | Scroll the details                                 |
| Enter                   | Open the selection in your editor, then return     |
| `q`, Esc                | Leave                                              |

You can click tabs or rows, click a selected row again to open it, and use the mouse wheel to move.

`root_namespace` shortens displayed names as it does for `html-doc`. Without a terminal the spell
prints the namespace outline with what each namespace holds; `snapshot=120x40 [tab=classes]
[query=text]` prints one rendered screen instead, which `ctest` uses as a smoke test.

## Graphviz project map

```sh
./build/vibe cast project-map
```

This spell writes `output/project-map.dot` and invokes Graphviz's `dot` program
to render `output/project-map.svg`. Install Graphviz to get the SVG; the DOT file
is still written when `dot` is unavailable. The map shows namespace nesting and
classes, structs, and unions within those namespaces or enclosing records.
Pass `paths` with colon-separated source directories and `output` with an
output basename for another project. For example:

```sh
./build/vibe cast project-map paths=../my-project/src:../my-project/include output=output/my-project-map
```

The Lua spell writes DOT with `vibe.files.write`, then calls `dot` through
`os.execute`. This is a small example of passing extracted C++ structure to an
external program.

## Sample C++ project

[`samples/testproject/`](../samples/testproject/) covers the declaration and
documentation forms used by the generators, including templates, concepts,
enums, unions, modules, access levels, member groups, authored pages, and
Markdown. Its [README](../samples/testproject/README.md) shows how to build it.
The default HTML spell generates its site. The same project can exercise the LLM generator:

```sh
./build/vibe cast llm-doc paths=samples/testproject root=samples/testproject \
    root_namespace= output=output/llm-testproject
```

For Lua API details, see [docs/lua_api.md](lua_api.md); for templates, see
[docs/template_format.md](template_format.md).

## Flow checkers

These spells ask the experimental [project API](lua_api.md#projects-experimental) what type an
expression has and what can happen on the paths through a function. Each keeps its policy in a Lua
library under `spells/lib/` and leaves types and control flow to Vibe's core.

```sh
./build/vibe cast check-use-after-move paths=src:include
./build/vibe cast check-optional-access paths=src:include
```

`check-use-after-move` reports a use of a local variable or parameter that a `std::move` or
`std::forward` reaches on some path, with no new value given in between. It follows clang-tidy's
`bugprone-use-after-move`:

- Assignment, `clear()`, `assign()`, `reset()`, `emplace()`, passing the variable to a non-const
  lvalue reference parameter (of a project function or a lambda), `stream >> s`, `std::getline`, and
  `std::swap` give the variable a value again. So does its declaration, for a variable declared inside
  a loop or a range-for variable.
- A moved-from `std::unique_ptr`, `std::shared_ptr`, or `std::weak_ptr` is null, which is a valid state,
  so only `*p`, `p->`, and `p[i]` are reported for them.
- Each move is reported at the first uses that follow it, including a use in a later loop iteration and a
  use later in the same statement or unsequenced with the move. A use in the other branch of `?:` is not.
- Names in `sizeof`, `decltype`, `static_assert`, and `requires` are not evaluated, and neither are
  macro arguments that the macro only stringifies or turns into a qualified name, such as `JS(meta)` with
  `#define JS(x) jss::x`. A failing assertion such as `ASSERT(false, "...", name)` ends its path, and the
  names in its message do not count.
- Member variables and globals are not tracked. A move inside a lambda body does not affect the
  enclosing function, but an init-capture such as `[kept = std::move(s)]` moves `s` where the lambda is
  created.

Options: `move_calls`, `reinit_methods`, `smart_pointers`, `exit_calls`, `assert_calls`, and
`out_parameter_calls` take comma-separated names; `out_parameters=false` stops treating non-const
reference arguments as new values; `exception_paths=true` also follows exceptions from a move inside
`try` into its `catch` handlers, which clang-tidy does not; `report=PATH` writes the findings as TSV.

`check-optional-access` reports dereferences of `std::optional` (`*opt`, `opt->x`, `opt.value()`) that no
earlier check covers on every path, following clang-tidy's `bugprone-unchecked-optional-access`. Check
macros such as `CHECK(opt)` count as checks; add project macros with `check_macros` as described in `spells/check-optional-access.lua`
for its options.

`tools/compare-clang-tidy/compare_clang_tidy.py` measures either spell against clang-tidy on a project
with a compilation database. It disables the check's NOLINTs in copies of the files that have them, runs
clang-tidy on each copy with its compile command, and matches the findings by line and column. Use the
clang-tidy that matches the project's compiler:

```sh
tools/compare-clang-tidy/compare_clang_tidy.py --check use-after-move --also-reported \
    ../project ../project/build/compile_commands.json --clang-tidy <path to clang-tidy>
```

`--also-reported` adds the files where a whole-tree spell run reports findings, so clang-tidy also judges
the spell's findings outside the NOLINT sites.

## Codebase analysis

These spells use Vibe's source inventory and parsed symbol context. They are
intended for project-specific checks rather than compiler diagnostics.

```sh
./build/vibe cast architecture paths=src root=. rules=.spells/architecture-rules.lua
./build/vibe cast architecture-explorer paths=src rules=.spells/architecture-rules.lua
./build/vibe cast architecture-explorer paths=src from=app to=render
./build/vibe cast api-changes paths=src public_paths=include snapshot=api-baseline.txt
./build/vibe cast api-changes paths=src public_paths=include baseline=api-baseline.txt
./build/vibe cast change-impact paths=src 'symbols=::project::Widget,::project::run'
```

`architecture` reads each file's `includes` from the scan, follows those that
[resolve](lua_api.md#files-macros-and-modules) to scanned files, groups files by
subdirectory, and reports module cycles. Pass `snapshot=PATH` to write the current
findings as an allowlist, then `allowlist=PATH` to fail only on new findings.
Use `root=PATH` for stable repository-relative keys; resolved findings are counted
but do not fail the check. Vibe uses `.spells/architecture-rules.lua`
without an allowlist. An optional Lua rules file can return a table such as:

```lua
return {
    levels = { base = 1, model = 2, app = 3 },
    forbid = { base = { app = true } },
    private = true,
    -- Optional path prefix overrides, checked in order:
    modules = { { "include/project/base/", "base" } },
}
```

A module may include a module at the same or a lower level. `private = true` also forbids
cross-module includes into `detail`. Unlike a comparison of include
counts, the check reports concrete offending files and detects longer cycles.

`architecture-explorer` has four views: modules, files, types, and calls. Press 1–4 to switch;
select a source and destination with Enter to see the shortest dependency path and the source
locations behind each hop. Module and file views use resolved includes. Type relationships
come from inheritance, fields, and member signatures. The calls view links files through
unambiguous resolved calls and names the called symbol at each site. `/` filters entries,
Escape clears the filter or selection, and Ctrl-D/Ctrl-U scroll the explanation. Click a tab
to switch views; click a row to select it and click it again to choose it as source or target.
The mouse wheel moves through the list. For a
noninteractive report, pass `view=modules|files|types|calls from=NAME to=NAME`;
`snapshot=120x40` renders one screen. These are best-effort source relationships, so an
absent path does not prove that two parts of the program are independent.

`api-changes` stores a sorted declaration inventory from public headers.
Comparison reports additions and fails for removed or changed declarations;
review the proposed baseline before committing it. The inventory is a source
signature comparison, not a C++ ABI compatibility check.

`change-impact` lists possible direct callers and derived records for exact
qualified names supplied in `symbols`. A callable's `identityKey` selects one
overload; a qualified name selects every matching overload. Unqualified call
names may have multiple targets, so inspect the reported sites before changing
an API.
