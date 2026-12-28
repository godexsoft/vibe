# Templates

Spells turn data into files with [Inja](https://pantor.github.io/inja/) templates. Inja uses
Jinja-style syntax: `{{ expression }}`, `{% for %}`/`{% if %}` statements, `{# comments #}`, and
built-in functions such as `exists`, `default`, `length`, `at`, and `existsIn`. Vibe registers the
callbacks described below in addition to the Inja built-ins.

The template engine serves HTML, Markdown, and TSV output, so:

- HTML autoescaping is off. Pass text values through `escapeHtml(...)` in HTML templates. Callbacks
  that return HTML, such as `renderDocumentation`, return markup that is already escaped.
- Inja line statements are off, so a line starting with `##` is ordinary Markdown.

## Rendering from Lua

| Function                                       | Use                                                                      |
| ---------------------------------------------- | ------------------------------------------------------------------------ |
| `vibe.renderTemplate(text, data)`              | Render template source held in a string.                                 |
| `vibe.renderTemplateFile(path, data)`          | Parse and render a template file.                                        |
| `vibe.renderCachedTemplateFile(path, data)`    | Render a file parsed once per path, reusing frozen data between calls.   |
| `vibe.renderTemplatesParallel(path, dataList)` | Render one file template for each table in `dataList` on worker threads. |

Each function returns a [Result](lua_api.md#working-with-the-result-type): the rendered text, or
an error from reading, parsing, or rendering. `renderTemplatesParallel` returns an array of
rendered strings in the order of `dataList` and fails if any entry fails.

`{% include "path" %}` in a file template resolves relative to the including file. Templates
rendered from a string resolve includes relative to the current directory. Load a spell's own
templates through `vibe.spellDir`, as in `vibe.spellDir .. "/templates/html_site/index.html"`,
so the spell works from any directory.

### Rendering many pages

Converting a large Lua table to template data on every call dominates the cost of rendering
thousands of pages. `vibe.freezeTable(table)` converts a table once and returns a frozen
value. Pass frozen values as top-level fields of the data given to
`renderCachedTemplateFile`; a field whose frozen value has not changed since the previous
call for the same template is not converted again.

```lua
local shared = { sourcePages = vibe.freezeTable(source_pages), typeDeclarations = vibe.freezeTable(context.typeDeclarations) }
for _, item in ipairs(items) do
    shared.item = item -- ordinary fields are converted on each call
    local html = vibe.renderCachedTemplateFile(template_dir .. "symbol.html", shared):value()
    vibe.writeFile(output .. "/" .. item.url, html)
end
```

Every `{% include %}` copies the loop variables and `{% set %}` variables of the including
template, but not the data passed to the render call. Pass large values as data instead of
naming them with `{% set %}`, especially when a loop includes other templates.

`renderTemplatesParallel` suits independent pages that share no frozen data. `html-doc`
uses it for source pages and `vibe.writeFilesParallel` to write the results.

## Template data

A template sees the table it is given, converted to JSON. Lua arrays become arrays and other
tables become objects, so `functions.0.name` addresses the first function. Most spells pass the
context returned by `vibe.processSources` or `vibe.extractContext`, often with extra fields of
their own. Its top-level fields are:

- `namespaces`, `classes`, `structs`, `unions`, `concepts`, `functions`, `memberFunctions`,
  `enums`, `typeAliases`, `variables`, `macros`, `files`, `modules`, and `imports`: the
  extracted entities.
- `comments`: every documentation comment with its location and owner.
- `pages`: authored `@page` and Markdown pages. `markdownPagePaths` maps Markdown source paths
  to page IDs.
- `typeDeclarations`: declarations keyed by fully qualified name, for `linkedType`.
- `documentationDiagnostics`: unresolved references, bad copy directives, and similar problems
  with their source locations.
- `compileTimeConstructs`: reflection and expansion statements found in function bodies.
- `statistics`: counts such as `totalEntities`, `documentedEntities`, `classCount`, and
  `documentedClassCount` for each entity kind.

The [Lua API reference](lua_api.md#context-management) describes each entity's fields.

### Source pages and image maps

Several callbacks take maps that the spell builds for its own output layout:

- `sourcePages` maps a source file path, as it appears in `location.file`, to the URL of a
  page that shows that file. Links append `#L<line>`, so the page needs an `id="L<line>"` anchor
  for each line. Files missing from the map render as plain text.
- `imageUrls` (named `documentationImageUrls` by `html-doc`) maps a source file path to a table
  from each image URL as written in that file to the URL to use in the output. The spell copies
  the images; images missing from the map keep their written URL.

## Callbacks

### Text

| Callback                             | Result                                                                         |
| ------------------------------------ | ------------------------------------------------------------------------------ |
| `escapeHtml(text)`                   | `text` with `&`, `<`, `>`, and quotes replaced by entities; empty for `null`.  |
| `replace(text, search, replacement)` | `text` with every occurrence of `search` replaced. `search` is a plain string. |
| `split(text, delimiter)`             | An array of the parts of `text` between occurrences of `delimiter`.            |
| `matches(text, regex)`               | Whether the ECMAScript regular expression `regex` matches anywhere in `text`.  |
| `contains(text, substring)`          | Whether `text` contains `substring`.                                           |
| `startsWith(text, prefix)`           | Whether `text` starts with `prefix`.                                           |
| `displayName(name, rootNamespace)`   | `name` without the `rootNamespace::` prefix, also inside template arguments.   |
| `renderDocText(text)`                | Documentation prose with inline Markdown and Doxygen markup rendered as HTML.  |

### Collections

`groupIndices(items, field)` returns an object that maps each string value of `field` to the
zero-based indices of the `items` entries holding it, in input order. Use `existsIn` to check for
a group and `at` to read it, for example to list member functions by `className`.

### Source links

| Callback                                                                     | Result                                                                                  |
| ---------------------------------------------------------------------------- | --------------------------------------------------------------------------------------- |
| `sourceLink(ranges, sourcePages, label)`                                     | `label` linked to the first range with a source page; plain `label` when there is none. |
| `sourceLinks(rangeOrRanges, sourcePages, label)`                             | A link for the range, or one link per range, each showing `label` and the line number.  |
| `sourceIcon(range, sourcePages)`                                             | A source-link icon for the range, or nothing.                                           |
| `linkedType(type, scope, typeDeclarations, sourcePages, templateParameters)` | The type spelling with each resolvable name linked to its declaration.                  |

`linkedType` looks names up from `scope` outward through enclosing namespaces, so pass a member
function's `className` or a function's qualified name. Names matching `templateParameters` are
not looked up. An optional sixth argument is the root namespace to strip from displayed names.
The eight- and eleven-argument forms used by `html_site` also link template parameter names to
anchors on the page: arguments seven and eight give the anchor kind and owner for the entity's
own parameters, and arguments nine to eleven give the parameters, kind, and owner of the enclosing
record.

### Documentation

| Callback                                                                | Result                                                                             |
| ----------------------------------------------------------------------- | ---------------------------------------------------------------------------------- |
| `renderDocumentation(documentation, field, sourcePages[, imageUrls])`   | The `"brief"` or `"description"` of a documentation object as HTML.                |
| `renderDocumentationFragment(entry, sourcePages)`                       | An entry with `description` and `references`, such as a tag or parameter, as HTML. |
| `renderAuthoredPage(page, sourcePages[, imageUrls])`                    | The body of a `@page` or `@mainpage`, with its headings and anchors, as HTML.      |
| `renderMarkdownPage(page, sourcePages, markdownPagePaths[, imageUrls])` | A Markdown page rendered as CommonMark, with links between scanned pages.          |

These callbacks resolve `@ref`, `@link`, and Markdown links to symbols, pages, and anchors;
link resolved symbols to their source lines; and render images, `@include` and `@snippet` code,
and see-also lists. Unresolved references render as text. Report their diagnostics from
`documentationDiagnostics`.

Links to pages and anchors use `#page-<id>` and `#anchor-<id>`, and Markdown headings use
`#page-<id>-heading-<slug>`. Each rendered heading or anchor carries the matching `id`, so a
single-page document links within itself. `html-doc` rewrites these fragments for its
multipage layout.

### Constraints

`requirementExpression(clause)` strips the `requires` keyword and enclosing parentheses from a
written requires-clause. `formatRequirementExpression(expression)` normalizes its spacing for
display, for example before passing it to `linkedType`.

## HTML fragments

Callbacks that return HTML build it from small templates in
[`spells/templates/fragments`](../spells/templates/fragments): `anchor.html`, `code.html`,
`image.html`, `inline_tag.html`, `link.html`, `see_also.html`, and `source_link.html`. Vibe
loads them from `$VIBE_BUNDLED_SPELLS/templates/fragments` when that variable is set, or
from the installed spell directory. A source build uses the repository's `spells/` directory.
Edit them to change the markup of every generated link, code block, or image.

## Bundled templates

- [`spells/templates/html_site`](../spells/templates/html_site) renders the `html-doc` site. Its
  `blocks/` directory holds one template per entity kind; read these to see the documentation
  callbacks in use.
- [`spells/templates/llm_context`](../spells/templates/llm_context) renders the Markdown and TSV
  files of `llm-doc`.

## Example

A spell that writes a Markdown summary of documented functions:

```lua
local files = vibe.findFiles({ "src" }, { ".*\\.hpp$" }):value()
local context = vibe.processSources(files):value()
local markdown = vibe.renderTemplate([[
# Functions

{% for function in functions %}{% if function.hasDocumentation %}
- `{{ function.name }}`: {{ default(function.documentation.brief, "") }}
{% endif %}{% endfor %}

{{ statistics.documentedFunctionCount }} of {{ statistics.functionCount }} functions are documented.
]], context):value()
vibe.writeFile("output/functions.md", markdown)
return true
```
