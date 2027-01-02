# Saved scans

This directory saves the merged `Context` of a scan, so an unchanged project loads without scanning its files. A saved scan is called a relic. [The relic Doxygen topic](../core/topics.hpp) is `vibe_relic`.

`store.*` is the entry point: a `Store` holds the relics of one project, and loads, saves, lists, and purges them. `scan_key.*` defines what identifies a scan: the request (files, options, working directory) and the state it was answered in (the build of Vibe and a checksum of the text of each file). `detail/` chooses the cache directory and holds the file format.

This component knows the model, but not how files are scanned. `parse/detail/scan_relic.*` connects both: it makes the key, compares the files with the relic of the same request, loads it when all are the same, and saves a new one otherwise. Relics are never changed in place: each is written to a temporary file and renamed, so several processes can share a directory, and the last one to save the same request wins. The order of the files is part of the request; sort them, or the same files get several relics. These rules keep a relic from giving a wrong answer:

- A new scan option that changes the merged context must be added to `ScanRequest`.
- The key holds the checksums of the text that was scanned, never of what a file contains before or afterwards. Times do not count, so relics work across checkouts and branch switches.
- Development builds of Vibe are told apart by their executable, because their code can change without a new version. All builds of a release count as the same.
- Checksums cover every byte. Any damage or mismatch means the files are scanned, never an error.
- Code that scans files gives warnings through `core::warn`, so that a relic repeats them.

A `Store` also keeps marks: hashes of facts that stay true, such as "this check finds nothing in this text". `analysis/clean_files.*` makes them. A mark never becomes wrong, it is just not asked for again after something changed, so marks need no key and no cleanup beyond a limit on their number.

The reader and the writer visit all fields of a struct. `core/detail/fields.hpp` lists those of the model, and `detail/fields.hpp` those of the header. A new field does not compile until it is added there.
