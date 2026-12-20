#!/usr/bin/env python3
"""Check generated LLM context catalogs and shard references."""

import csv
import re
import sys
from pathlib import Path


def rows(path: Path, fields: list[str]) -> list[dict[str, str]]:
    with path.open(newline="", encoding="utf-8") as stream:
        reader = csv.DictReader(stream, delimiter="\t")
        if reader.fieldnames != fields:
            raise ValueError(f"{path}: expected columns {fields}, got {reader.fieldnames}")
        result = list(reader)
    for number, row in enumerate(result, 2):
        if None in row or any(value is None for value in row.values()):
            raise ValueError(f"{path}:{number}: malformed TSV row")
    return result


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_llm_context.py OUTPUT_DIR", file=sys.stderr)
        return 2
    output = Path(sys.argv[1])
    for name in ("index.md", "map.md"):
        if not (output / name).is_file():
            raise ValueError(f"missing {name}")
    for shard in re.findall(r"\]\((files/[^)]+)\)", (output / "map.md").read_text()):
        if not (output / shard).is_file():
            raise ValueError(f"map points to missing shard: {shard}")
    files = rows(output / "files.tsv", ["source", "shard", "entities"])
    catalog = rows(
        output / "catalog.tsv",
        ["kind", "name", "signature", "source", "shard", "brief"],
    )
    sources = {entry["source"]: entry for entry in files}
    if len(sources) != len(files):
        raise ValueError("files.tsv contains duplicate source paths")
    counts = {path: 0 for path in sources}
    for entry in files:
        for shard in entry["shard"].split(","):
            if shard != "-" and not (output / shard).is_file():
                raise ValueError(f"missing file shard: {shard}")
    for entry in catalog:
        source, separator, line = entry["source"].rpartition(":")
        if not separator or not line.isdigit() or int(line) < 1:
            raise ValueError(f"invalid source location: {entry['source']}")
        if source not in sources or entry["shard"] not in sources[source]["shard"].split(","):
            raise ValueError(f"catalog points to wrong shard: {entry['source']}")
        if not (output / entry["shard"]).is_file():
            raise ValueError(f"missing catalog shard: {entry['shard']}")
        counts[source] += 1
    for source, entry in sources.items():
        if counts[source] != int(entry["entities"]):
            raise ValueError(f"incorrect entity count for {source}")
        if counts[source] == 0 and entry["shard"] != "-":
            raise ValueError(f"empty file has a shard: {source}")
    for page in (output / "pages").glob("*.md"):
        if not page.is_file():
            raise ValueError(f"invalid page shard: {page}")
    print(f"Checked {len(catalog)} symbols, {len(files)} source files, and "
          f"{len(list((output / 'pages').glob('*.md')))} page shards")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
