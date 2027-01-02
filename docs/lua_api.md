# Vibe Lua API

Spells are Lua 5.4 scripts that call the `vibe` table to find and read files, parse C++, extract a
documentation context, render templates, and report results. This document describes that API.
The [spells guide](spells.md) covers running spells, and the [template guide](template_format.md)
covers templates and their callbacks.

## Functions

The functions are grouped in modules, such as `vibe.files` and `vibe.log`.

| Function                                                                                     | Returns                                                                                            |
| -------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------- |
| `vibe.files.find(dirs, patterns)`                                                            | Paths under `dirs` whose path matches one of the regex `patterns`                                  |
| `vibe.files.absolute(path)`                                                                  | The path from the root, without `.`, `..`, and a final `/`; it need not exist (not a Result)       |
| `vibe.files.read(path)`                                                                      | The file's contents                                                                                |
| `vibe.files.write(path, content)`                                                            | Nothing; creates parent directories                                                                |
| `vibe.files.writeAll(files)`                                                                 | Nothing; writes `{ path = ..., content = ... }` entries on worker threads                          |
| `vibe.findings.add(spec)`                                                                    | Registers something found in a file, which is shown when the spell ends; see [Findings](#findings) |
| `vibe.findings.list()`                                                                       | The registered findings                                                                            |
| `vibe.findings.clear()`                                                                      | Forgets the registered findings, so that they are not shown                                        |
| `vibe.fixits.add(spec)`                                                                      | Registers a grouped source fix for end-of-spell preview or application                             |
| `vibe.fixits.list()`                                                                         | Registered fix groups with one-based IDs, titles, and edits                                        |
| `vibe.fixits.apply(ids)`                                                                     | Validates and applies selected fix groups                                                          |
| `vibe.fixits.clear()`                                                                        | Clears registered fixes before another analysis run                                                |
| `vibe.fixits.insert(file, byte, text)`                                                       | Creates an insertion edit at a zero-based byte offset                                              |
| `vibe.fixits.replace(project, node, text)`                                                   | Creates an edit replacing a node from that project                                                 |
| `vibe.fixits.replaceSpan(project, first, last, text)`                                        | Creates an edit spanning two nodes in the same project file                                        |
| `vibe.log.status(section, text)`                                                             | Nothing (not a Result); see [Progress and messages](#progress-and-messages)                        |
| `vibe.log.debug(text)`, `vibe.log.info(text)`, `vibe.log.warn(text)`, `vibe.log.error(text)` | Nothing (not a Result)                                                                             |
| `vibe.log.fatal(text)`                                                                       | Reports an error and stops the spell with a failed outcome                                         |
| `vibe.cpp.parse(source)`                                                                     | A syntax tree; see [Syntax trees](#syntax-trees)                                                   |
| `vibe.cpp.parseType(text)`                                                                   | A structured type parsed from its spelling, or `nil` (not a Result)                                |
| `vibe.context.extract(source)`                                                               | The documentation context of one source string                                                     |
| `vibe.context.process(files[, distributeGroupDocs])`                                         | The merged documentation context of several files                                                  |
| `vibe.context.merge(contexts)`                                                               | One context merged from an array of contexts                                                       |
| `vibe.project(files[, options])`                                                             | A project for type and flow queries; see [Projects](#projects-experimental)                        |
| `vibe.templates.render(text, data)`                                                          | Rendered text; see [Templates](#templates)                                                         |
| `vibe.templates.renderFile(path, data)`                                                      | Rendered text                                                                                      |
| `vibe.templates.renderCached(path, data)`                                                    | Rendered text, reusing the parsed template and frozen data                                         |
| `vibe.templates.renderAll(path, dataList)`                                                   | An array of rendered texts                                                                         |
| `vibe.templates.freeze(table)`                                                               | A frozen copy of `table` for cached rendering (not a Result)                                       |
| `vibe.events(options)`                                                                       | Editor messages and file changes; see [Waiting for events](#waiting-for-events)                    |
| `vibe.tui.isInteractive()`                                                                   | Whether stdin and stdout are a terminal (not a Result)                                             |
| `vibe.tui.run(app)`                                                                          | The value given to `vibe.tui.quit`; see [Terminal interfaces](#terminal-interfaces)                |
| `vibe.decodeJson(text)`                                                                      | Lua tables and values for the JSON text                                                            |
| `vibe.monotonicSeconds()`                                                                    | Seconds on a monotonic clock (not a Result)                                                        |
| `vibe.profile.add(stage, seconds)`                                                           | Nothing (not a Result); adds to a stage of the [profile](spells.md#profiling-a-spell)              |

## Working with the Result Type

Functions that can fail return a `Result` holding either a value or an error message:

```lua
result:has_value()  -- true if the operation succeeded
result:has_error()  -- true if the operation failed
result:value()      -- the value; raises a Lua error if the operation failed
result:error()      -- the error message; raises a Lua error if the operation succeeded
```

Check for an error before reading the value:

```lua
local result = vibe.files.read("src/main.cpp")
if result:has_error() then
    vibe.log.fatal("cannot read main.cpp: " .. result:error())
end

local source = result:value()
```

Calling `value()` directly raises a Lua execution error if the operation failed. Use
`vibe.log.fatal(result:error())` to report an expected input or file error as a failed spell.
Functions that return nothing, such as `vibe.files.write`, still return a Result: check
`has_error()`, because `value()` raises an error on a Result that holds no value.

## Spell environment

`vibe cast <name> key=value` exposes each setting as a string in `vibe.args`.
For example, `vibe cast html-doc paths=src root=.` makes
`vibe.args.paths == "src"` and `vibe.args.root == "."`. An empty value
such as `root_namespace=` is preserved as an empty string.
`vibe.root` is the spell lookup root from `vibe [root] cast`; it defaults to `.`
and is separate from a spell's `root=` argument.

`vibe.spellDir` is the directory of the running spell, such as `spells` for
`vibe cast html-doc`. Load a spell's own templates and libraries through it, as in
`dofile(vibe.spellDir .. "/lib/site_links.lua")`, so the spell also works when
cast from another directory. Paths in `vibe.args` stay relative to the current
directory.

A spell must end with a boolean `return`. `return true` means success; `return false`
means the spell completed but found user-level issues. In the latter case, `vibe cast`
exits with status 1, which lets a spell gate CI or a pre-commit hook. A Lua parse or
runtime error, or returning `nil`, nothing, or another type, is an execution failure
and exits with status 2. Command setup errors also exit with status 2.

## File Operations

```lua
-- Find headers and sources under src and tests; patterns are regular expressions
local files = vibe.files.find({ "src", "tests" }, { ".*\\.cpp$", ".*\\.hpp$" }):value()

local content = vibe.files.read("src/main.cpp"):value()

local written = vibe.files.write("output/report.md", "# Report\n")
if written:has_error() then error(written:error()) end

-- Write many files at once
local batch = vibe.files.writeAll({
    { path = "output/a.html", content = "<p>a</p>" },
    { path = "output/b.html", content = "<p>b</p>" },
})
if batch:has_error() then error(batch:error()) end

local commands = vibe.cpp.compilationDatabase("build/compile_commands.json"):value()
```

`vibe.cpp.compilationDatabase([path]):value()` loads and normalizes `compile_commands.json`.
It looks in the working directory, then `build/`, when no path is given. Each entry has
an absolute `file`, an absolute `directory`, and an `arguments` array. Both database
forms (`arguments` and shell-quoted `command`) work. Include discovery and
`check-examples` use this loader.

`vibe.cpp.branchStates(file, command):value()` returns one `"active"`, `"inactive"`,
or `"unknown"` string per original source line. `command` is an entry from
`vibe.cpp.compilationDatabase()`. Choose the relevant translation unit's entry when
querying a header or when several configurations compile the same file. This is a
separate view: `vibe.context.process` and `project` still see
all branches. The query evaluates `-D`/`-U`, local `#define`/`#undef`, `#if 0/1`,
`defined`, `!`, `&&`, and `||`. It returns `unknown` for conditions it cannot prove,
including macros supplied by included headers and unsupported expressions. It does
not preprocess or expand source text.

`vibe.files.find` fails when `dirs` or `patterns` is empty or a directory does not exist.
`writeFilesParallel` fails with the first error in input order.

### Source fix-its

Spells can call `vibe.fixits.add{ title = "...", edits = { ... } }` while reporting a
finding. Each edit has `file`, `startByte`, `endByte`, and `text`; it replaces the
half-open byte range in the original file. `vibe.fixits.insert(file, byte, text)` and
`vibe.fixits.replace(project, node, text)` and `vibe.fixits.replaceSpan(project, first, last, text)` create common edits. For other text
transformations, a spell can read `project:source(file)`, compute replacement text
with Lua string functions, and register the resulting range. Group all edits that
must happen together in one fix-it.

```lua
local source = project:source(file)
local old = node:text(source)
local updated, count = old:gsub("oldName", "newName")
if count == 1 then
    vibe.fixits.add({ title = "Update call", edits = { vibe.fixits.replace(project, node, updated) } })
end
```

Both replacement helpers record the original text so registration rejects a range
that no longer matches the project snapshot. The replacement text remains the
spell's decision.

`vibe cast lint fix=preview` prints proposed edits without writing. `fix=apply`
validates and applies them after the spell completes, then runs the spell again
against fresh source to report remaining findings. Overlapping edits and files
changed since registration are rejected. `vibe.fixits.list()` returns the grouped
fixes registered in the current cast, with one-based IDs and their edits.
`vibe.fixits.apply({ id, ... })` applies only the selected groups with the same
validation. `vibe.fixits.clear()` clears the groups and source snapshots before
running a fresh analysis. `vibe cast diff-review view=fixits` previews these
groups in the terminal interface: space selects a fix, `a` selects all, and
Enter applies the selection, lints again, and lists the fixes that remain. A
rejected selection, such as two overlapping fixes, writes nothing and is
reported in the view, so the fixes can be applied one at a time.

## Syntax trees

`vibe.cpp.parse(source)` parses C++ with Tree-sitter and returns a tree. `tree:rootNode()`
returns its root node.

```lua
local source = vibe.files.read("src/main.cpp"):value()
local root = vibe.cpp.parse(source):value():rootNode()

for _, child in ipairs(root:namedChildren()) do
    if child:type() == "function_definition" then
        local name = child:childByFieldName("declarator"):childByFieldName("declarator")
        print(name:text(source), child:startPoint().row + 1)
    end
end
```

Node methods:

| Method                                               | Result                                                                        |
| ---------------------------------------------------- | ----------------------------------------------------------------------------- |
| `type()`, `symbol_id()`                              | The grammar node type, such as `function_definition`, and its numeric id      |
| `text(source)`                                       | The node's text; pass the source string the tree was parsed from              |
| `startByte()`, `endByte()`                           | Zero-based byte offsets; the end is exclusive                                 |
| `startPoint()`, `endPoint()`                         | Positions with zero-based `row` and byte `column`                             |
| `childCount()`, `child(i)`                           | All children, including punctuation; `i` is zero-based                        |
| `namedChildCount()`, `namedChild(i)`                 | Named children only                                                           |
| `children()`, `namedChildren()`                      | Arrays of all or named children                                               |
| `childByFieldName(name)`                             | The child under a grammar field such as `declarator`, `body`, or `parameters` |
| `parent()`                                           | The parent node                                                               |
| `nextSibling()`, `prevSibling()`                     | Adjacent siblings                                                             |
| `nextNamedSibling()`, `prevNamedSibling()`           | Adjacent named siblings                                                       |
| `isNamed()`, `isMissing()`, `hasError()`, `isNull()` | Node flags; `hasError()` covers the whole subtree                             |
| `sexp()`                                             | The subtree as an S-expression, useful for writing queries                    |
| `query(pattern)`                                     | A Result with the matches of a Tree-sitter query                              |

Navigation methods return `nil` when there is no such node. Use `sexp()` on a sample to see node
types and field names, or read the
[tree-sitter-cpp grammar](https://github.com/tree-sitter/tree-sitter-cpp/blob/master/src/node-types.json).

`node:query(pattern)` runs a [Tree-sitter query](https://tree-sitter.github.io/tree-sitter/using-parsers/queries/)
against the nodes below `node`. Each match is a table that maps capture names to nodes. When a
quantified capture matches more than once, the table holds the last node.

```lua
local matches = root:query("(call_expression function: (identifier) @callee)"):value()
for _, match in ipairs(matches) do
    if match.callee:text(source) == "abort" then
        vibe.log.warn(("abort() at line %d"):format(match.callee:startPoint().row + 1))
    end
end
```

- Compiled patterns are cached per thread, so calling the same pattern in a loop does not recompile it.
- An invalid pattern returns an error naming the problem and its byte offset in the pattern, for example `Invalid Tree-sitter query: unknown node type at offset 1`.
- Predicates such as `#eq?` and `#match?` are rejected with an error, because Vibe does not evaluate them. Filter the matched nodes in Lua instead.

Every node keeps its tree alive, so a spell can keep nodes after it drops the tree, as in
`local root = vibe.cpp.parse(source):value():rootNode()`. Nodes from the same tree compare equal with `==`
when they are the same node, for example `child:parent() == root`.

A few helpers keep hot loops on the C++ side:

| Method                                             | Result                                                                                                                              |
| -------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------- |
| `unparen()`                                        | The expression inside any parentheses                                                                                               |
| `key(source)`                                      | The expression's text without whitespace, comments, or a leading `this->`                                                           |
| `operator(source)`                                 | The operator of a binary, unary, assignment, or field expression, such as `->`                                                      |
| `conjuncts(source)`                                | The operands of a chain of `&&`, left to right                                                                                      |
| `impliesWhen(value, atom, source)`                 | Ask which atomic predicate must hold when this Boolean expression has `value`; `atom(node, value)` returns a reason string or `nil` |
| `contains(other)`                                  | Whether `other` lies inside this node                                                                                               |
| `eachNamedChild()`, `eachAncestor()`               | Iterators for `for ... in`, without building a table                                                                                |
| `declaredIdentifier()`                             | The identifier named by a declarator, or `nil`                                                                                      |
| `executesUnconditionallyWithin(statement, source)` | Whether the node executes on every evaluation of the statement                                                                      |
| `id()`                                             | A number that identifies the node within its tree                                                                                   |

## Projects (experimental)

`vibe.project(files, options)` scans files like `vibe.context.process`, but keeps the merged model in C++ so a
spell can ask what type an expression has, what an identifier names, and what holds at a point in a
function. Nothing is typed or analysed until a spell asks, and answers are cached for the project's
lifetime. This API is experimental and may change. Flow handles remain valid across type-rule and
flow-policy changes; each query uses the current project settings.
Its answers inherit the [limits of Vibe's source model](limitations.md), including
incomplete build configuration and C++ semantic resolution.

Options: `documentation = false` skips documentation resolution for spells that only need declarations,
`distributeGroupDocs` works as for `vibe.context.process`, and `trees = true` (or a list of files) keeps those
files' syntax trees from the scan instead of parsing them again later.
`markdownRoot = "/path/to/project"` makes Markdown page IDs relative to that
directory, so they stay stable when the spell runs from another working directory.
`root = "/path/to/project"` names the project whose [relics](../README.md#relics) the scan uses. By default, that is the
current directory, not `vibe.root`. A scan that includes files outside the project is not saved.
For a small target set, `vibe.project({ targets = files, discover = "includes" }, options)` scans the
targets and their transitive project includes. It reads include roots from `compile_commands.json` when
available, otherwise from `include/` and `src/`. An unresolved quoted include triggers a full scan of
`src/` and `include/` so missing generated headers do not silently hide declarations.

```lua
local project = vibe.project(files, { documentation = false, trees = targets }):value()
local source = project:source(path)
local root = project:tree(path):rootNode()
for _, match in ipairs(project:query(path, "(pointer_expression argument: (_) @arg) @deref",
    { capture = "arg", types = { "std::optional" } })) do
    print(match.arg:text(source), tostring(match.type))
end
```

| Method                                  | Result                                                                                                                                                                                                                                    |
| --------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `context([options])`                    | The full `vibe.context.process` table, or selected entity arrays with `categories`, optional per-category `fields`, and optional `files`                                                                                                  |
| `files()`, `tree(path)`, `source(path)` | The scanned files, and a file's tree and text; other files are read and parsed on request                                                                                                                                                 |
| `update(files)`                         | A Result with `{ changed, removed, declarationsChanged }`; see [Updating a project](#updating-a-project)                                                                                                                                  |
| `save()`                                | A Result without a value once a relic holds the project as it is now; see [Updating a project](#updating-a-project)                                                                                                                       |
| `parse(files)`                          | Nothing; parses files on worker threads, for a spell that will ask for most of their trees                                                                                                                                                |
| `findUnchecked(checks)`                 | For each `{ check, files, declarations }`, the files that are not known to be clean, or `nil` without relics; see [Remembering clean files](#remembering-clean-files)                                                                     |
| `rememberClean(checks)`                 | A Result without a value once the files of each check are remembered as clean                                                                                                                                                             |
| `typeOf(node[, { byName = true }])`     | The expression's Type, or `nil` when the rules cannot tell                                                                                                                                                                                |
| `declarationOf(identifier)`             | `{ kind, name, node, initializer, type, record, identityKey, specializationOf }`; callable identity fields appear when a direct call resolves to one candidate; kind is `local`, `parameter`, `capture`, `field`, `global`, or `function` |
| `callTargets(call)`                     | `{ candidates, ambiguous, member, constructs }`, the overloads left after filtering by arguments and receiver; each candidate has `qualifiedName`, `identityKey`, optional `specializationOf`, `parameterTypes`, and `locations`          |
| `mutatesThis(statement)`                | Whether the statement calls a non-const member function on `this`                                                                                                                                                                         |
| `record(name)`                          | A record's `bases`, `templateParams`, `fields` (name to type), and `methods` (name to overloads)                                                                                                                                          |
| `resolveType(type[, at])`               | A Type with aliases expanded and project records qualified, as seen at node `at`                                                                                                                                                          |
| `query(path, pattern[, options])`       | Like `node:query`, plus `pattern` (1-based) and `type`; `capture` and `types` filter by captured type, while `limit` caps returned matches                                                                                                |
| `addTypeRule(rule)`                     | Teaches `typeOf` a template: `{ template, deref, arrow, subscript, element, methods, fields, nested }`, with `$1`, `$2` for its arguments; `arrow` is the type `->` reaches, such as `$1`                                                 |
| `setExitCalls(names)`                   | Adds callee names that never return, besides `[[noreturn]]` functions                                                                                                                                                                     |
| `setAssertCalls(names)`                 | Adds assertion names, such as `assert` or `ASSERT`, whose call never returns when its first argument is the literal `false` or `0`                                                                                                        |
| `replaceFlowPolicy(exits, asserts)`     | Replaces both lists instead of adding to them, so checks sharing a project do not inherit each other's rules; existing Flow handles use the new policy on their next query                                                                |
| `flowOf(node)`, `flow(function)`        | The control flow of the function or lambda around `node`, or of `function` itself                                                                                                                                                         |
| `parallel(spec)`                        | Runs a module's worker on each item on worker threads and returns the results in item order; see below                                                                                                                                    |

Types come from local declarations, the project's records, aliases, and functions, and built-in rules
for standard templates such as `std::optional`, `std::expected`, smart pointers, containers, `std::pair`,
and `std::tuple`. `typeOf` returns `nil` for anything outside these rules: argument-dependent lookup,
conversions, SFINAE, and dependent names such as `typename T::value_type`. With `byName = true`, an
expression whose receiver type is unknown gets the type that every same-named field, global, or method
in the project agrees on, and the result has `byName` set.

A Type has `name` (such as `std::optional` or `::ns::Foo`), `shortName`, `args`, `isConst`, `reference`
(`""`, `"&"`, or `"&&"`), `pointers`, `isAuto`, `isValue`, `byName`, `alias` (the type as written before
an alias was expanded), `text`, and `is(name)`; `tostring(type)` gives its spelling.

A Flow is a statement-level control-flow graph. Loops have back edges, and `return`, `throw`, `break`,
`continue`, and calls that never return end their paths. A `catch` handler can start after any statement
of its `try` block. A constructor's member initializers run in order before its body. Each lambda body has
its own flow; the lambda's captures belong to the flow that creates it, so `flowOf` on a node in a capture
list returns the enclosing function's flow.

| Method                                | Result                                                                                                          |
| ------------------------------------- | --------------------------------------------------------------------------------------------------------------- |
| `holds(node, classify)`               | `status, gens`: whether every path to `node` passes a gen after its last kill; see below                        |
| `reaching(node, classify[, options])` | `{ gens, entry, unreachable }`: the gens that some path to `node` passes after its last kill; see below         |
| `order(a, b)`                         | Evaluation order within a statement: `before`, `after`, `exclusive`, `unordered`, or `unknown`                  |
| `latestBefore(node, events)`          | 1-based indices of events that can be the last one before `node` within a statement                             |
| `latest(events)`                      | 1-based indices of events that can be last when their statement completes                                       |
| `conditionsAt(node)`                  | `{ node, value, kind }` for enclosing `if`, `else`, loops, `&&`, `\|\|`, `?:`, and early exits, innermost first |
| `before(node)`                        | Statements and conditions that run before `node` on every path, nearest first                                   |
| `between(a, b)`                       | Statements and conditions that may run on a path from `a` to `b`                                                |
| `exits(statement)`                    | Whether control never leaves the statement normally                                                             |
| `loopsAround(node)`                   | The loops around `node`, innermost first                                                                        |
| `elementOf(node)`                     | The statement or condition that holds `node`                                                                    |
| `functionNode()`                      | The function or lambda the flow belongs to                                                                      |

`classify(node, kind, value)` is called for each statement (`kind` is `statement`), each condition
(`condition`), and each branch leaving a condition (`value` is `true` or `false`). It returns `"gen"` or
`"kill"` with a reason, or nothing. The search walks back from `node` and stops at gens, so the
classifier sees only what can decide the answer. `status` is `guarded`, `unguarded`, `entry` (a path
reaches the function's start with neither), or `unreachable`; `gens` lists `{ node, reason, value }`.

`reaching` asks the "may" question instead: which gens can be in effect at `node`. A kill ends only the
path it lies on, so the search keeps going on the others, and a gen ends its path too, so each path
contributes its nearest gen. `gens` lists `{ node, reason, value }` like `holds`, `entry` is true when a
path reaches the function's start with neither, and `unreachable` when no path reaches `node`. Pass
`{ exceptions = false }` to ignore the edges an exception takes into `catch` handlers. For example, a
spell that tracks whether a variable was moved returns `"gen"` for a statement that moves it and `"kill"`
for one that assigns it, and a non-empty `gens` means some path reaches the use moved-from.

`order(a, b)` compares expression evaluation within a statement. `exclusive` means the expressions lie in
opposite branches of `?:`; `unordered` means either can run first, as with call arguments. `unknown` means
the query cannot establish their relative order. Spells still decide what each expression does.
`latestBefore(node, events)` accepts an array of event expression nodes and returns every event that could
be last before `node`; unordered events can both appear in the answer.
`latest(events)` returns the events that could be last at the end of their statement.

The bundled `check-optional-access` spell is built on `holds`, and `check-use-after-move` on `reaching`.

### Updating a project

`project:update(files)` brings a project up to date after files were edited, added, or removed. It scans only those whose
text differs, and the project then answers as a newly loaded one. Naming an unchanged file costs little.

```lua
local update = project:update({ "src/box.hpp", "src/new.cpp" }):value()
for _, path in ipairs(update.changed) do print("scanned", path) end
if update.declarationsChanged then print("results in other files can differ") end
```

`changed` lists the new files and those with another text, and `removed` the files that no longer exist.
`declarationsChanged` is `false` when only function bodies or plain comments changed, or nothing did. Code that a
`@snippet` or `@include` shows counts as documentation.

The first update scans every file, because a loaded project only has the merged result. Its `changed` lists every named
file that exists, and `declarationsChanged` tells whether anything differs from the loaded project. Call `project:update({})` early to
have this work done before the first change.

Type rules and flow policy stay. Nodes and flows taken before the update keep describing the old text, and `project:context()`
makes a new table. When an update fails, for example because a file cannot be read, the project stays as it was.

New files keep a sorted list of files sorted, and are added at the end otherwise.

`vibe.project` saves a [relic](../README.md#relics) after a scan, but updates only change the project in memory. Call
`project:save()` when the spell has time or ends, so that the next `vibe.project` with the same files, in the same order,
needs no scan. The relic belongs to the text of the last update; files that changed since then are scanned the next time. The
Result tells why nothing was saved: relics are off, the project was never updated, or the relic cannot be written.

### Query lifetime and unknown answers

A Project owns its parsed trees. Nodes from another project are rejected by project queries. A Flow
handle keeps its project and tree alive and remains usable after `addTypeRule`, `setExitCalls`,
`setAssertCalls`, or `replaceFlowPolicy`; its next query uses the current rules and policy. Configure
rules before `parallel`, since changing them while parallel workers query the project is an error.
Changing rules or flow policy from a `holds` or `reaching` classifier is also an error.
Type and declaration queries return `nil` when they cannot resolve an answer, and call target queries
report ambiguity explicitly. Spells must not treat an unknown answer as proof that a property is absent.

| Query                               | Result when evidence is insufficient or absent                                                                                                             |
| ----------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `typeOf`, `declarationOf`, `record` | `nil`; the API does not distinguish unknown from absent for these queries                                                                                  |
| `flowOf`                            | `nil` when the node is not inside a function or lambda                                                                                                     |
| `callTargets`                       | Always a table with `candidates`, `ambiguous`, `member`, and `constructs`; an empty `candidates` list is not proof that no runtime target exists           |
| `query`                             | An empty array when no syntax match passes its filters; `type` is omitted from a match when no type is inferred                                            |
| `mutatesThis`                       | `false` when no matching non-const member call is resolved in the statement; this does not prove the statement has no effects                              |
| `holds`                             | A status of `guarded`, `unguarded`, `entry`, or `unreachable`, plus a `gens` array; `entry` means a path reaches function entry without a classified event |
| `reaching`                          | A table with `gens`, `entry`, and `unreachable`; `entry` and `unreachable` are booleans                                                                    |

Flow methods accept nodes from the Flow's own tree. A node from another tree, including another file
in the same Project, raises an error. `latest` and `latestBefore` check every event node as well.

### Remembering clean files

A spell that checks files can skip those that were clean in an earlier run, as the shared lint runner does:

```lua
local request = { check = "my-check 1 limit=80", files = files, declarations = true }
local unchecked = project:findUnchecked({ request })
local toCheck = unchecked and unchecked[1] or files
-- ... check the files in toCheck, and collect the clean ones together with those that were skipped ...
request.files = clean
project:rememberClean({ request })
```

`check` must identify the check with everything that decides its answer besides the files: its name, its settings, and
its code. A file is not known to be clean after its path or text changed. With `declarations = true`, neither is one
that refers to a declaration that changed, directly or through the types of other declarations. Use this when the check
asks for types, declarations, or flows. Locations, documentation, and function bodies in other files do not count. What is
remembered lies beside the [relics](../README.md#relics) of the project, and `vibe relics purge` removes it too.

### Checking files in parallel

`project:parallel{ module = path, items = files, options = table, status = section }` runs a check on
each item on the application's thread pool. Every worker has its own Lua state with the `vibe` API, `vibe.args`, and
`vibe.spellDir`. It loads `module` with `dofile`, calls its `worker(project, options)` once, and calls the
function that returns once per item. Results come back in item order, so reports stay deterministic.
With `status`, each finished item updates that progress section.

```lua
-- spells/lib/my_check.lua
local M = {}
function M.worker(project, options)
    local checker = M.checker(project, options)
    return function(file) return checker:check(file) end
end
return M

-- the spell
local results = project:parallel({
    module = vibe.spellDir .. "/lib/my_check.lua",
    items = targets,
    options = { strict = true },
    status = "check",
})
```

`options` and results cross between Lua states, so they must be plain data: nil, booleans, numbers,
strings, and tables of these. Nodes, Types, and functions cannot be returned; convert them to lines,
columns, and text first. `worker` also runs once on the calling state before the workers start, so setup
that configures the project, such as `replaceFlowPolicy` or `addTypeRule`, is in place for every worker;
the same calls in workers then change nothing. Changing the policy or type rules while workers run is an
error. A parallel run started inside a worker runs its items on that worker. The first failing item, by
position, fails the whole call with its error.

## Context Management

### Extracting Context from Source

```lua
local context = vibe.context.extract("/** @brief Adds. */ int add(int a, int b);"):value()
print(context.functions[1].name, context.statistics.totalEntities)
```

### Processing Multiple Sources

```lua
local files = vibe.files.find({ "src" }, { ".*\\.hpp$", ".*\\.cpp$" }):value()
local mergedContext = vibe.context.process(files):value()
print("Total entities: " .. mergedContext.statistics.totalEntities)
```

`vibe.context.process` parses the files in parallel, merges declarations with their definitions across
files, and then resolves detached documentation and references. `vibe.context.extract` handles one
source string and has no file paths. `mergeContexts` merges contexts that a spell extracted
itself.

The merged context does not depend on the order in which files are passed or scanned. Files are
merged in path order, so entities appear in the order of the file that first declares them, each
entity's `locations` follow file and source order, and wherever two declarations supply the same
detail the result is the same for any order. Declarations also complete each other: a default
argument written only in the header survives a definition that omits it.

When several declarations of one entity are documented, one comment is kept: a comment in a
header wins over one in an implementation file (`.c`, `.cc`, `.cpp`, `.cxx`), then the earliest
location. The others are listed in `documentation.duplicateLocations`, absent when there are none, and each produces a
`documentationDiagnostics` entry at the unused comment, naming the comment that documents the
entity. Move such text into one comment, or turn a comment that describes its header into `@file`
documentation.

The context's top-level fields are the entity arrays `namespaces`, `classes`, `structs`, `unions`,
`concepts`, `functions`, `memberFunctions`, `enums`, `typeAliases`, `variables`, `macros`,
`files`, `modules`, and `imports`, plus `comments`, `pages`, `markdownPagePaths`,
`typeDeclarations`, `documentationDiagnostics`, `compileTimeConstructs`, and `statistics`.
Each entity has a `hasDocumentation` flag and, when documented, a `documentation` table.

`project:context()` builds the complete, mutable table on first use. To request only
the parts a spell needs, pass entity categories and optionally select fields within
each entity:

```lua
local context = project:context({
    categories = { "functions", "memberFunctions" },
    fields = { functions = { "name", "returnType", "locations" } },
})
```

The selected result contains only the listed categories. Categories without a
`fields` entry contain complete entities. This request uses the project's existing
scan and converts the selected C++ entities directly to Lua tables. `vibe.context.process`
and `vibe.context.extract` also convert directly to Lua; rendering with Inja still
converts the returned Lua data to JSON.
`files = { path, ... }` further selects entities whose declaration or documentation has
at least one location in those files, before conversion. The category
`documentationDiagnostics` lists the problems found in documentation. Merged entities retain all their locations in the result.
Paths may be relative or absolute. An empty `files` list selects no entities.
`project:query(path, pattern, { limit = n })` similarly stops after `n` matches;
`limit = 0` returns an empty list.

### Source Locations

Namespaces, classes, structs, functions, and member functions expose a `locations` array. Each entry
covers one occurrence. When declarations and definitions merge, their locations appear in input order.
An attached `documentation.location` covers the original doc comment. The same range is available
as `location` on the corresponding entry in `context.comments`.

A comment entry also exposes `ownerLocation` when the scanner can identify the declaration it
belongs to. This range can point to a declaration that Vibe does not yet publish as an entity.

Callable entries expose their effective `returnType`, including trailing return types, and
`exceptionSpecification` and `requiresClauses` preserve the source spelling. Member entries also
expose `isVolatile` and `refQualifier`.
Functions and member functions expose `identityKey`, the canonical key used to merge
declarations and definitions. It includes the qualified owner, parameter types, template
shape, cv/ref qualifiers, and constraints. Types in the key are canonical: type aliases
and alias templates are expanded through every layer, scanned records, enumerations, and
concepts are fully qualified (also through namespace aliases, using-declarations, and
inline namespaces), template parameters are numbered by position (`$1`, `$2`, ...), and
top-level `const` on by-value parameters is ignored. A friend declared inside a record looks up
names from that record first, so `friend bool operator==(Iterator const&, Iterator const&)` in two
views compares each view's own `Iterator` and stays two functions. A function template's key, and
that of an explicit specialization or instantiation, includes the return type, so
`template <> std::optional<A> parse(std::string const&)` and the same specialization for `B` are
distinct. So `void read(MaybeList<int> const&)`
and `void read(std::optional<std::vector<int>> const&)` share a key when `MaybeList<T>` is
an alias for `Opt<std::vector<T>>` and `Opt<T>` for `std::optional<T>`. Names that do not
resolve to scanned declarations, such as `std::optional`, keep their spelling, and an alias
whose scanned declarations disagree is left unexpanded. Spells can use the key for stable
overload links. When equivalent declarations spell their types differently, the merged
entry shows the documented declaration's spelling, or else the spelling at the earliest
source location.
Out-of-class members of class templates merge with their in-class declarations:
`template <class U> void Box<U>::put(U)` is the member `put` of `Box`, and
`template <class X> void Box<X*>::put(X*)` belongs to the partial specialization
`Box<T*>`. The class's template parameters are numbered before the member's own, so
parameter names may differ between the class and the definition. Such members expose the
repeated class headers as `ownerTemplateParameters`; `templateParameters` holds only the
member's own header. An in-class declaration provides the displayed spelling unless the
definition alone is documented. Inside a class template, its bare name means the current
specialization, so `void copy(Box const&)` in the class matches
`template <class U> void Box<U>::copy(Box<U> const&)`. Member type aliases that depend on
the class's parameters expand the same way in both places, and `C::value_type` continues
into `C` when `C` is a scanned type. A member type written through a template-id, such as
`Box<int>::value_type`, is expanded only when no specialization of `Box` is scanned, because
a specialization may declare it differently. Static data members of class templates defined out of
class merge the same way. An explicit specialization of a member, such as
`template <> void Box<char>::put(char)`, stays a separate function. Its `specializationOf`
holds the `identityKey` of the template it specializes, here the member `Box::put(T)`, and
the HTML site links to it. Function template specializations are linked the same way, using
explicit arguments such as `f<int>` or arguments deduced from the parameter types, so
`template <> char const* max(char const*, char const*)` specializes
`template <class T> T max(T, T)`. The field is empty when no template matches, or when
several do, because choosing between them needs partial ordering.
`writtenNames` has one full source spelling per `locations` entry. A definition
written through a namespace alias keeps that spelling even when its owner is
resolved to the canonical namespace for merging. An alias declared in the
definition's own file wins; otherwise the definition is merged only when every
scanned declaration of the alias agrees.

Context and template fields are extended additively. Existing field names and
types remain available to bundled spells; a breaking change requires a
documented schema version and migration. `identityKey` is stable across scan
order for the same Vibe version and source spellings, but may change when Vibe's
identity rules change between versions. Locations always refer to original
source bytes and one-based lines, including after cross-file merging; a spell
should use `locations` and `writtenNames` together when it needs each spelling.
Macro-generated declarations are absent without preprocessing,
and explicit template instantiations retain their own source identity. These
cases need build information or semantic analysis before Vibe can merge them safely.

Callables inside a paired, standalone `@{` / `@}` member group expose a
`memberGroupLocation` covering both markers. A documentation block immediately before the
opening marker can document the first declaration. Each other callable keeps its own
documentation, when present. The bundled HTML template shows grouped overloads even when
they have no individual documentation.

Pass `true` as the second argument to `vibe.context.process(files, true)` to share the first documented callable's
documentation with undocumented callables in the same group. The inherited `documentation` has
`inheritedFromMemberGroup = true` and retains the source ranges of the original comment.

Within `documentation`, `briefLocation` and `descriptionLocation` locate the original text.
Leading Javadoc-style blocks use the first sentence, or the opening paragraph if it has
no sentence-ending punctuation, as an implicit brief. Vibe exposes that text
through the same fields as an explicit `@brief` and preserves its written punctuation.
Entries in `parameters` and `templateParameters` carry the range of the corresponding tag in
`location`. `exampleLocations` matches `examples` by array index. All these positions use
the coordinates of the containing C++ source, including the line and byte column within that file.
`documentation.codeBlocks` lists `@code` blocks and C++ Markdown
fences as `{ code, location }` entries in source order. This includes
blocks that are illustrative rather than compilable; spells can select marked
blocks without scanning source comments themselves.

A range has `start` and `end` positions, with an exclusive end. Each position has a zero-based `byte`
offset, a one-based `line`, and a one-based byte `column`. With `vibe.context.process`, each range also includes
the supplied `file` path. Source strings passed to `vibe.context.extract` have no file path, so `file` is `nil`.

```lua
for _, func in ipairs(mergedContext.functions) do
    for _, location in ipairs(func.locations) do
        print(string.format("%s:%d:%d %s", location.file or "<source>",
            location.start.line, location.start.column, func.name))
    end
end

-- For a range in sourceCode, Lua's substring uses one-based inclusive indices.
local function sourceText(sourceCode, location)
    return sourceCode:sub(location.start.byte + 1, location["end"].byte)
end
```

The context also exposes `typeDeclarations`, keyed by fully qualified C++ name. Templates use it
with `linkedType` to link type names to their declarations, and use `sourceLink` and
`sourceLinks` to link entities to source lines; see
[source links](template_format.md#source-links).

### Documentation references

`documentation.briefReferences` and `documentation.descriptionReferences` list inline
`@ref` and `@link` references to C++ symbols. `documentation.seeAlso` lists targets from
`@see` and `@sa`. Both command prefixes, `@` and `\`, are accepted.
`@c` and `@p` render their following word as inline code, and `@b` renders it
in bold, without symbol lookup. `@param` and `@tparam` populate parameter
description entries.
Inline Markdown such as backticks, `_emphasis_`, and `**bold**` is rendered in
documentation prose, including text around resolved references.
Markdown links with URLs render as links. `[label](@ref Symbol)` and
`[label](#Symbol)` resolve through the same symbol and anchor lookup as `@ref`.
Templates render standalone prose with `renderDocText(text)`; the bundled
HTML site uses it for parameter and tag descriptions (including `@return`),
page titles, section headings, and image captions.
`@include{lineno}` and `@snippet{lineno,trimleft}` expose `lineNumbers` and
`trimLeft` on included code entries; the bundled HTML template shows source line
numbers and trims shared snippet indentation.

Symbolic operator names such as `operator>>` and `operator[]` are supported.
When matching a signature, qualified names for scanned types can match their
unqualified spelling in the target's scope. An empty `()` first looks for a
zero-parameter overload, then falls back to lookup by function name. When several
symbols match, the reference is reported as ambiguous. A resolved symbol links
to its first declaration in file name and source order.
A reference to a class name from within the class links to the class itself.
If an unqualified symbol is not found in the current scope, it links to the
single matching symbol elsewhere in the scanned project. Multiple matches
remain ambiguous and produce a diagnostic.

Each entry provides the written `target`, the display `label`, and the reference's host-file
`location`; `hasExplicitLabel` is true when the source wrote the label rather than letting it
come from the target. A resolved entry has a `targetLocation`. Unresolved entries have a `diagnostic`,
which also appears in `context.documentationDiagnostics` with the reference location. Inline
entries have a zero-based byte `offset` and a byte `length` in the corresponding normalized
documentation text.

References to authored pages expose `targetPage` in addition to `targetLocation`.
The page title supplies the default label. The documentation callbacks link these
references to the authored page.
References to a section or anchor expose `targetAnchor`. File references link to
the first line of the scanned file. Quote a file name containing spaces, and
include enough of its path to distinguish it from files with the same basename.
`@anchor` inside an API comment is exposed through `briefAnchors` or
`descriptionAnchors` and can be targeted by `@ref` elsewhere in the project.
With Doxygen's default empty `ENABLED_SECTIONS`, declarations inside `@cond`
blocks are omitted; `@cond YES` remains visible. `@internal` prose is omitted
under the default `INTERNAL_DOCS=NO` behavior. `@callgraph` marks a function for
an inline call graph in the `html-doc` site. The graph includes calls inside
local lambdas and can expand one to three outgoing hops. Unresolved targets are
shown as dashed nodes; a deferred lambda may execute after its enclosing function.

In templates, `renderDocumentation(doc, "brief", sourcePages)` renders the brief and links
resolved labels to their source lines; see [documentation callbacks](template_format.md#documentation).

### Reusing documentation

Standalone `@copydoc`, `@copybrief`, and `@copydetails` directives in API comments
can name a scanned symbol, authored page, or documented source file. Use a
parameter list to select an overload. Both command prefixes, `@` and `\`, are accepted.
An explicitly written brief, parameter description, or return description takes
precedence over the corresponding copied content.

Lua exposes the combined fields on `documentation`. The document's `location`
identifies the recipient comment. Copied fields, tags, examples, and references
retain their original source ranges and symbol bindings. Each
`documentation.copyDirectives` entry includes `kind`, `target`, and the directive's
`location`, with either a `targetLocation` or a `diagnostic`. Copy diagnostics are
also available on `context.documentationDiagnostics`.

### Authored pages

`context.pages` contains detached `@page` and `@mainpage` blocks in scanned C++ files.
Each entry provides `id`, `title`, `isMainPage`, the header's source `location`, and
the body in `documentation.description`. The main page uses the ID `index`.
Rendering preserves paragraphs and line breaks. Duplicate IDs are reported in `documentationDiagnostics`,
and `hasUniqueId` indicates whether a page has a linkable ID.

`page.anchors` contains named headings and inline anchors in text order with their
IDs, titles, levels, host-file locations, and byte spans in the page body. Level
zero marks an invisible anchor. `page.parentPage` identifies the parent established
by `@subpage`. A subpage reference exposes `isSubpage`, and diagnostics report
missing pages, multiple parents, and cycles. `renderAuthoredPage(page, sourcePages)`
renders the body with its headings and links.

Files ending in `.md` or `.markdown` also appear in `context.pages` when included
in the input patterns or passed directly to `vibe.context.process`. These entries have
`isMarkdown = true` and retain the original Markdown in `documentation.description`.
The opening level-one heading supplies the title and its source location when present.
The generated page ID uses the file path relative to the working directory.
`context.markdownPagePaths` maps normalized source paths to their generated page IDs.

`renderMarkdownPage` renders these pages as CommonMark. Relative links between scanned
pages and heading fragments resolve to the rendered pages. A heading can
override its generated fragment with the trailing `{#label}` syntax, and
fragment matching folds ASCII case. Refer to a Markdown file from a C++ comment
with a command such as `@ref docs/guide.md`.

Markdown pages expose `images` entries with the written `url` and the image
reference's source `location`. Vibe does not copy images itself: a spell copies them
and passes the new URLs to the documentation callbacks as an
[image map](template_format.md#source-pages-and-image-maps). `html-doc` copies
relative images into `site-assets/`, shares one copy between repeated references,
warns about missing files at their source lines, and leaves remote URLs as written.

Standalone `@image` commands in API comments and authored pages expose
`documentation.images` with the same source information, plus the output
`format`, `caption`, `width`, and `height`. The documentation callbacks render `html`
images with their captions and supported dimensions. Images in authored pages
appear at the directive, while API images appear with the detailed description.

### Source snippets and includes

Use standalone `@snippet examples/demo.cpp block ID` to include the lines
between two comment markers such as `//! [block ID]`. Use `@include examples/demo.cpp`
to include the entire scanned file, or `this` to use the file containing the directive.
Quote file names containing spaces. Both command prefixes, `@` and `\`, are supported.

`documentation.includedCode` exposes the written file and block, the directive's
`location`, and the extracted `code` with its exact `targetLocation`. Missing,
ambiguous, or malformed includes also produce source-linked diagnostics.
The documentation callbacks render the code at the directive on authored pages and with
the detailed description on API entries.

### Concepts

`context.concepts` lists concept definitions by qualified name. Each entry includes
`templateParameters`, `constraint`, `constraintLocation`, `locations`, and `documentation`
when available. The declaration range starts at the template header. The constraint range
covers just the expression after `=`. Statistics include `conceptCount` and
`documentedConceptCount`.

A leading doc comment can document a concept directly. A comment containing a standalone
`@concept` or `\concept` command can name a concept in another scanned file. Its documentation
keeps the comment's source coordinates, and the comment's `ownerLocation` points to the concept
declaration. Concept names are included in `typeDeclarations` for source linking.

### Enumerations, Aliases, and Variables

- `context.enums` includes scoped and unscoped enums, their `underlyingType` when written, and
  their `enumerators`. An anonymous enum has an empty `name`. Each enumerator includes its
  initializer spelling when specified, documentation, and source ranges. Nested enums expose
  `access`; namespace-level enums use an empty value.
- `context.typeAliases` includes `using` aliases, alias templates, and `typedef` names. Entries
  include `targetType`, `templateParameters`, `isTypedef`, and member `access` when applicable.
  Named enums and aliases are
  available in `typeDeclarations` for source links.
- `context.variables` includes file and namespace variables and class or struct fields.
  Entries include `type`, `initializer`, `bitWidth`, `access`, `className`, and the
  `isStatic` and `isConstexpr` flags. Local variables inside a function are excluded.

### Records and Callable Signatures

`context.unions` lists named and anonymous unions. An anonymous union has `isAnonymous = true`
and an empty name. Its injected fields retain their enclosing C++ names and carry an
`anonymousUnion` range pointing back to the union. Classes, structs, and unions expose
`enclosingRecord`, `access`, `bases`, `derivedRecords`, `friends`, and `isAbstract`.
Bases preserve their source spelling, access, and virtual flag. A resolved base also carries
`qualifiedName`, including when the written type resolves through scanned aliases or typedefs. Abstract status is inferred from the scanned inheritance graph and
source-based callable signatures.

Each friend entry exposes a display `signature`, the original `declaration` text,
and its source `location`. Inline friend function signatures end before the body.

Callable entries include `attributes`, `explicitSpecifier`, `isConversion`, `isDefaulted`,
`isDeleted`, `isConstexpr`, `isConsteval`, `isVariadic`, and `isCoroutine`.
Entries in `functions` also expose `qualifiedOwner`, the owner of an out-of-class member
definition such as `::A` for `A::f`, and `isConst` for such a definition's `const` qualifier;
`declaringRecord` names the record a friend function is declared in.
Template parameters carry defaults, an `isPack` flag, and nested `templateParameters` for
template-template parameters. Records and callables expose `templateKind` where applicable:
`primary`, `partial-specialization` (records), `explicit-specialization`,
`explicit-instantiation`, or `explicit-instantiation-declaration` for `extern template`.
When an `extern template` declaration and the explicit instantiation it refers to are both
scanned, they merge into one entry whose kind is `explicit-instantiation`. Explicit
instantiations link to their template through `specializationOf`, like explicit
specializations.
Deduction guides appear in `functions` with `isDeductionGuide` and the deduced type in
`returnType`.

### Files, Macros, and Modules

- `context.files` lists scanned nonempty files. Each range covers the entire file. An
  explicit `@file` block can document its own file or name another scanned file.
  A bare `/** @file */` identifies the file without adding descriptive text.
- Each file's `includes` lists its `#include` directives in source order with `path` as written
  (without quotes or angle brackets), `isSystem` for the angle-bracket form, and `location`.
  Directives in every preprocessor branch are listed, because the scan does not evaluate
  conditions; computed includes such as `#include CONFIG_H` are not. `resolved` names the
  scanned file the path refers to: a quoted path is tried next to the including file first,
  then any scanned file whose path ends with the written path. When several match, the one
  sharing the most leading directories with the including file wins, and a tie leaves
  `resolved` unset. Includes of files outside the scan, such as standard headers, stay
  unresolved. Text extracted without a path has no file entry and so no includes.
- `context.macros` lists object-like and function-like definitions. Entries preserve
  `parameters`, `replacement`, `isFunctionLike`, documentation, and source ranges.
- `context.modules` includes module-unit names, `partition`, `isInterface`,
  `globalFragment`, `privateFragment`, `imports`, and `exports`. Imports expose the
  module or header spelling and an `isExported` flag for re-exports. Exports preserve
  the declaration text and range. Imports outside module units appear in `context.imports`.

### Comment Forms and Documentation Tags

Leading and trailing `/**`, `/*!`, `///`, and `//!` documentation is available to Lua.
Consecutive documentation lines form one comment that retains the original spelling and
coordinates, including CRLF and indentation.

Entries in `documentation.parameters` expose `direction` when specified, such as `in,out`.
`documentation.tags` contains return descriptions, named return values, exceptions, contracts,
notes, warnings, `@todo` items, deprecation, and version information in source order. Each entry has
`kind`, `name` when the tag takes a subject, `description`, and `location`. Return and
exception aliases share canonical kinds such as `return` and `throws`.
`documentation.isInternal` is true when the comment has an `@internal` section; as in Doxygen, the
text after `@internal` stays out of `brief` and `description`.

### Detached Documentation

Use `@class`, `@struct`, `@union`, `@enum`, or `@def` followed by the target name.
`@var` accepts a name or a single variable declaration. `@fn` accepts a unique name or
a declaration-shaped selector such as `@fn int api::Reader::value() const &`.
Function overload matching compares canonical parameter types, so a selector may spell
a type through an alias or by what the alias stands for. A selector may name a member through
a class template specialization, as in `Box<T>::put(T)`; identifiers in the template
arguments that name no scanned type act as template parameters, so `Box<U*>::put` finds a
partial specialization `Box<T*>` and `Box<long>::put` the primary template. It also uses cv/ref qualifiers
and the variadic marker. A signature with an explicit template header or constraint can also
use those to select an overload. Either command prefix, `@` or `\`, works.
References can follow ordinary using-declarations and namespace aliases, including across
scanned files. Inline namespaces are searched through their enclosing namespace. Multiple
matching imports produce an ambiguity diagnostic. Within a source file, a binding
only applies to references after its declaration. Bindings from the referencing file
take precedence over bindings from other files, which may belong to unrelated
translation units. Bindings declared inside function bodies are ignored, and
`using Base::Base;` inherits constructors without hiding the base class name.
`using namespace` directives are searched only when ordinary lookup finds nothing, so a
name declared directly hides names a directive makes visible. Directives apply
transitively and to qualified names, as in `a::read` through
`namespace a { using namespace b; }`. When directives find different symbols, the
reference is ambiguous. Type identity follows directives the same way.

When processing several files, Vibe resolves detached comments after merging the
declarations. An attached comment retains its own source range, and its `ownerLocation`
points to the target. Missing, ambiguous, and unsupported selectors remain unassigned.
Their messages are available in `context.documentationDiagnostics` and on the associated
comment as `attachmentDiagnostic`.

### Modifying Context

The context is an ordinary Lua table. Spells add fields before rendering, as `html-doc` does
with its page URLs:

```lua
mergedContext.project = { name = "demo", generated = os.date("%Y-%m-%d") }
```

## Templates

Render a template string or file with any table as its data:

```lua
local text = vibe.templates.render("{{ length(functions) }} functions", mergedContext):value()
local page = vibe.templates.renderFile(vibe.spellDir .. "/templates/report.md", mergedContext):value()
```

For many pages, use `vibe.templates.freeze` with `vibe.templates.renderCached`, or
`vibe.templates.renderAll`. The [template guide](template_format.md) describes the
template syntax, the data templates see, the Vibe callbacks, and these rendering functions.

## Progress and messages

Use `vibe.log.status(section, text)` for progress that the next status replaces. Use
`vibe.log.info(text)`, `vibe.log.warn(text)`, or `vibe.log.error(text)` for a permanent line, and
`vibe.log.debug(text)` for details that are shown only with `--verbose`. All write to stderr, or to the file given with
`--log-file`, and choose an animated or plain format for the terminal, so spells should not use
`print` for progress or diagnostics. Report what a spell finds in source code with
[`vibe.findings.add`](#findings) instead.

Use `vibe.log.fatal(text)` when the spell cannot continue. It displays an `error` message and
immediately ends the spell with a failed outcome, without a Lua execution error. Unlike
`vibe.log.error(text)`, it does not return to the caller.

Use `vibe.monotonicSeconds()` to measure elapsed time between stages; its absolute value has
no calendar meaning.

```lua
local started = vibe.monotonicSeconds()
vibe.log.status("scan", #files .. " files")
local context = vibe.context.process(files):value()
vibe.log.info(("scanned in %.2fs"):format(vibe.monotonicSeconds() - started))
```

To show such times only when asked for, give them to `vibe.profile.add(stage, seconds)`. They appear in the
[profile](spells.md#profiling-a-spell), where times of the same stage add up. Without `VIBE_PROFILE` the call does nothing.

## Findings

`vibe.findings.add(spec)` registers something the spell found in a source file. Vibe shows all findings on stdout when the spell ends, ordered
by file, position, and rule, also when it ends with an error. The spell's result still decides whether it passed.

```lua
vibe.findings.add({
    file = "src/a.cpp",
    line = 12,
    column = 5,
    rule = "no-raw-new",
    message = "use std::make_unique",
})
```

| Field                  | Meaning                                                                                        |
| ---------------------- | ---------------------------------------------------------------------------------------------- |
| `file`, `line`         | Where it starts; lines count from one                                                          |
| `column`               | Optional: the byte in the line, counted from one                                               |
| `endLine`, `endColumn` | Optional: the position after its last byte; `endColumn` needs `endLine`                        |
| `rule`                 | The name of the rule that the source breaks                                                    |
| `message`              | What is wrong, without the location and the rule                                               |
| `check`                | Optional: the check that the rule belongs to; `lint` fills it in, and `NOLINT` takes this name |
| `severity`             | Optional: `"error"`, `"warning"` (the default), or `"note"`                                    |
| `fix`                  | Optional: a fix as for `vibe.fixits.add`, which is registered together with the finding        |

`vibe.findings.list()` returns the findings in the order in which they were registered, with the same fields. A finding with a fix
has the ID of that fix in `vibe.fixits.list()` as `fixit` instead of `fix`. A spell that runs another one and shows its findings
itself calls `vibe.findings.clear()` afterwards.

### Findings as text

Each finding is one line that editors, terminals, and CI can link to its location, with files in the current directory named
relative to it:

```text
src/a.cpp:12:5: warning: use std::make_unique [no-raw-new]
src/b.cpp:3:12: warning: replace "text" with a named kConstant [magic-literals/magic-string]
```

The brackets hold the rule, after the name of its check if that is different. On a terminal, the lines are colored unless
`NO_COLOR` is set, and the source line follows with a marker below the code:

```text
src/a.cpp:12:5: warning: use std::make_unique [no-raw-new]
   12 |     new Widget();
      |     ^~~~~~~~~~~~
```

The number of findings follows on stderr.

### Findings as JSON

`vibe cast --format json <spell>` writes one JSON object in one line to stdout instead of showing the findings. Messages and
status stay on stderr, and the exit status is the same. It works for every spell; one that prints results of its own
does so before the report.

```json
{
  "format": 1,
  "vibe": "0.2.0",
  "passed": false,
  "findings": [
    {
      "file": "src/a.hpp",
      "line": 1,
      "rule": "pragma-once",
      "check": "pragma-once",
      "severity": "warning",
      "message": "put #pragma once on the first line of every header"
    }
  ],
  "fixits": [
    {
      "id": 1,
      "title": "...",
      "edits": [
        { "file": "src/a.hpp", "startByte": 0, "endByte": 0, "text": "..." }
      ]
    }
  ]
}
```

`format` changes only when a field is removed or gets another meaning. `vibe` is the version of Vibe. Findings have the fields
above, ordered by file, position, and rule; unknown ones are left out. `fixit` is the `id` of the fixit that resolves the
finding. `fixits` lists all fixits, also those that belong to no single finding. Files in the current directory are named
relative to it. With `fix=apply`, the report shows what remains after the fixes. A spell that ends with an error has not
passed, and its report holds what it found until then.

## Waiting for events

`vibe.events(options)` lets a spell keep running and react to its standard input or to changed files. It returns a Result:

```lua
local events = vibe.events({ input = true, paths = { "src" }, patterns = { ".*\\.(hpp|cpp)$" } }):value()
while true do
    local event = events:next()
    if event.kind == "changed" then
        project:update(event.files):value()
    elseif event.kind == "input" then
        io.write("Read ", #event.text, " bytes\n")
    elseif event.kind == "closed" then
        return true
    end
end
```

| Option              | Meaning                                                                             |
| ------------------- | ----------------------------------------------------------------------------------- |
| `input`             | Read standard input; do not use `io.read` too                                       |
| `paths`, `patterns` | The directories to watch, and what their files are called, as for `vibe.files.find` |

`events:next([seconds])` waits for the next event, at most for the given time, and returns `nil` when that is over.
`events:next(0)` only returns what is already there, so a spell can check for newer work between two steps.

| Event                               | Meaning                                                         |
| ----------------------------------- | --------------------------------------------------------------- |
| `{ kind = "input", text = ... }`    | Input that arrived                                              |
| `{ kind = "changed", files = ... }` | The absolute paths of files that were edited, added, or removed |
| `{ kind = "closed" }`               | Standard input ended; every later call returns this event again |

Input arrives in pieces that can start and end anywhere, even inside a character. A spell that expects lines or messages has to
collect the text until one is complete.

Files are compared every second, or up to every five seconds in huge projects, by size and time, and only during `next`. Changes
made in the meantime are found by the next call.

## Terminal interfaces

`vibe.tui` builds full-screen terminal interfaces with [FTXUI](https://github.com/ArthurSonzogni/FTXUI).
A view is a tree of elements, which are plain Lua tables made by these functions:

| Element                                | Shows                                                                  |
| -------------------------------------- | ---------------------------------------------------------------------- |
| `tui.text(text[, style])`              | One line of text; a plain string works too                             |
| `tui.paragraph(text[, style])`         | Text wrapped to the available width                                    |
| `tui.vbox(children[, style])`          | Children stacked top to bottom                                         |
| `tui.hbox(children[, style])`          | Children side by side                                                  |
| `tui.window(title, child[, style])`    | A rounded border with a title                                          |
| `tui.list{ items, selected[, style] }` | A scrolling list; the `selected` row (from 1) is highlighted and shown |
| `tui.input{ value, placeholder }`      | A text field with a cursor; the placeholder shows while it is empty    |
| `tui.separator()`, `tui.filler()`      | A line between siblings, and space that pushes siblings apart          |

A style is a table of `bold`, `dim`, `italic`, `underlined`, `inverted`, `border`, and `flex`
flags, an exact `width` or `height` in cells, with `color` and `background` set to `black`, `red`, `green`, `yellow`, `blue`,
`magenta`, `cyan`, `white`, `gray`, `darkgray`, or `#rrggbb`.

`vibe.tui.run{ model, view, update }` runs the interface. It draws `view(model)`, then calls
`update(model, event)` for each key: `event.key` is a character, a name such as `"up"`,
`"enter"`, `"escape"`, `"backspace"`, `"pageup"`, or `"tab"`, or `"ctrl+x"` for control keys;
`event.character` is set for typed characters. `update` returns the next model, or nothing to
keep a model it changed in place. Returning `vibe.tui.quit(value)` ends the interface, and
`run` returns `value`; Ctrl-C ends it with `nil`. An error in `view` or `update` ends it and is
raised from `run` once the terminal is restored.

Mouse input arrives as `event.key == "mouse"`, with zero-based `x` and `y`, `button` (`left`,
`right`, `wheel_up`, `wheel_down`, or `other`), and `motion` (`pressed`, `released`, or `moved`).
`vibe.tui.size()` returns the terminal's `width` and `height` in cells for layouts that need
to map clicks to rows.

While the interface runs, status lines and messages are held and shown after it ends.
`run` raises an error without a terminal, so check `vibe.tui.isInteractive()` first and fall back to
plain output in pipes and CI. `vibe.tui.render(view, width, height)` draws a view as plain text
without a terminal, which is useful for tests.

```lua
local tui = vibe.tui
local picked = tui.run({
    model = { selected = 1 },
    view = function(model)
        return tui.window("Pick one", tui.list({ items = { "red", "green", "blue" }, selected = model.selected }))
    end,
    update = function(model, event)
        if event.key == "up" then model.selected = math.max(1, model.selected - 1) end
        if event.key == "down" then model.selected = math.min(3, model.selected + 1) end
        if event.key == "enter" then return tui.quit(model.selected) end
    end,
})
```

The `symbol-browser` spell is a complete example.

## Spell examples

Bundled spells and Vibe's own project spells show the API in real use:

- [`lint-code-layout.lua`](../.spells/lint-code-layout.lua) walks syntax trees and reports layout findings.
- [`check-doc.lua`](../spells/check-doc.lua) inspects the merged context and reports missing public API documentation.
- [`architecture.lua`](../spells/architecture.lua) builds an include graph and checks module boundaries.
- [`html-doc.lua`](../spells/html-doc.lua) uses cached and parallel template rendering and parallel file writes to build the HTML reference.
- [`llm-doc.lua`](../spells/llm-doc.lua) prepares compact symbol records and renders Markdown and TSV templates.

See [the spells guide](spells.md) for commands and output formats.
