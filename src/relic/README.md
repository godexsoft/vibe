# Saved scans

This directory saves the merged `Context` of a scan, so an unchanged project loads without reading its files. A saved scan is called a relic. [The relic Doxygen topic](../core/topics.hpp) is `vibe_relic`.

`store.*` is the entry point: a `Store` holds the relics of one project, and loads, saves, lists, and purges them. `scan_key.*` defines what identifies a scan: the request (files, options, working directory) and the state it was answered in (the build of Vibe and the state of each file). `detail/` chooses the cache directory and holds the file format.

This component knows the model, but not how files are scanned. `parse/detail/scan_relic.*` connects both: it makes the key, loads the relic with exactly this key, and saves a new one. Relics are never changed in place: each is written to a temporary file and renamed, so several processes can share a directory, and the last one to save the same request wins. The order of the files is part of the request; sort them, or the same files get several relics. These rules keep a relic from giving a wrong answer:

- A new scan option that changes the merged context must be added to `ScanRequest`.
- A scan is saved only when all files still have the state in the key afterwards, and none changed so recently that the file system clock could hide another edit.
- Checksums cover every byte. Any damage or mismatch means the files are scanned, never an error.
- Code that scans files gives warnings through `core::warn`, so that a relic repeats them.

The reader and the writer visit all fields of a struct. `core/detail/fields.hpp` lists those of the model, and `detail/fields.hpp` those of the header. A new field does not compile until it is added there.
