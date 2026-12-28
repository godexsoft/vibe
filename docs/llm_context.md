# LLM context generator

`spells/llm-doc.lua` produces a compact, searchable text bundle from a C++ project. It uses Lua to select one home for each merged symbol and the templates in `spells/templates/llm_context/` to write the output. By default it scans `src`, plus project Markdown outside generated output and build directories. Vibe's `.spells/doc-settings.lua` excludes samples, plans, fuzz corpora, and spell templates for both `llm-doc` and `html-doc`. Other projects can set `exclude_markdown = { "samples" }` in their own settings file, or pass a colon-separated `exclude_markdown=` argument to override it. Pass `paths=src:tests` to include tests.

Run from the Vibe repository root:

```sh
./build/vibe cast llm-doc
python3 tools/check_llm_context.py output/llm
```

The output is under `output/llm`. To scan another project, pass:

```sh
./build/vibe cast llm-doc paths=../my-project/include:../my-project/src \
    root=../my-project root_namespace= output=output/my-project-llm
```

`paths` accepts colon-separated source directories. `root` defaults to the current directory and determines relative paths and where Markdown guides are found. `root_namespace` defaults to an empty prefix and only shortens displayed names in file shards; the catalog keeps full C++ names.

## Output and retrieval

- `index.md` explains how to use the bundle.
- `map.md` summarizes major source directories and shallow namespaces.
- `catalog.tsv` contains one row per symbol or documented file: kind, full name, signature, source path and line, shard, and brief. Search it with `rg` instead of loading the whole catalog into a prompt.
- `files.tsv` maps scanned source files to comma-separated shards. A `-` shard means the file has no published declaration after declaration and definition merging.
- `files/NNNN-PP.md` holds a bounded chunk of declarations in source order, with signatures, documentation, parameter and return descriptions, and implementation locations when a callable is defined elsewhere. Large files split at declaration boundaries.
- `pages/NNNN.md` holds authored Markdown and `@page` pages.

The file shards omit empty documentation fields, generated HTML, CSS, navigation, and source bodies. Large variable initializers, macro replacements, and unusually long signatures are abbreviated with a pointer back to the source. This keeps retrieval focused; open the original source when implementation details matter. Output files are regenerated in place, and stale numbered shards from a previous run are removed after a successful write.

## Using the bundle with an LLM

Give a coding agent access to both the source tree and the generated bundle. Point it to the bundle once at the start of the session, then ask your codebase question normally. The agent can use the map for orientation, search catalog rows for relevant symbols, and open only the matching shards. The catalog is an index, not material to paste into the prompt in full.

Copy this starter prompt, replacing the two paths:

```text
You have access to the C++ source tree at <absolute source root> and its Vibe
LLM context bundle at <absolute bundle path>.

For codebase questions, use the bundle as a retrieval guide:
1. At the start of the session, read index.md and map.md once to orient yourself.
2. Search catalog.tsv or files.tsv for relevant symbols, paths, and keywords.
   Keep searches scoped and open only the matching rows and referenced shards.
3. Read the selected files/NNNN-PP.md shards and relevant pages/ guides.
4. Follow source path:line references into the source tree when the answer
   depends on implementation details or when the generated documentation is unclear.
5. Answer with source path and line citations. Distinguish documented behavior
   from conclusions inferred from names, signatures, or implementation code.

Expand the search if the first results do not explain the question.
```

This workflow reduces prompt use because the agent reads a small map, search matches, and a few focused shards rather than the entire bundle or repository. An LLM without filesystem tools needs the map, search results, and selected shards supplied in its conversation.
