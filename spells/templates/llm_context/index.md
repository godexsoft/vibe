# Codebase context

Source root: `{{ root }}`.{% if namespace != "" %} Display names in file shards omit `{{ namespace }}` when it is the root namespace; `catalog.tsv` retains full C++ names.{% endif %}

This bundle has {{ entities }} symbols from {{ files }} source files, in {{ shards }} nonempty file shards, plus {{ pages }} authored pages. Each symbol appears once, at a header declaration when available. Other source locations appear alongside it. Line numbers refer to original source files. The source remains authoritative for implementation details.

Use the bundle in this order:

1. Read `map.md` for major directories and namespaces, or search `catalog.tsv` for an exact symbol, type, or keyword (for example, `rg 'LedgerMaster' catalog.tsv`). The catalog lists kind, full name, signature, source location, shard, and brief.
2. Open the listed `files/NNNN-PP.md` shard for documentation and nearby declarations.
3. Open the original source path at the listed line for implementation details. `files.tsv` maps source paths to one or more comma-separated shards (`-` means no published declarations). `pages/` contains project guides.

The catalog is tab-separated. Empty documentation fields are omitted from shards. Declarations and definitions are merged, so the bundle avoids repeating the same symbol across files.
