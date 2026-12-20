#!/usr/bin/env python3
"""Compare a Vibe checker spell with the clang-tidy check it replaces.

`--check optional` compares check-optional-access with bugprone-unchecked-optional-access (the default);
`--check use-after-move` compares check-use-after-move with bugprone-use-after-move.

Picks the target project's files that silence the check with NOLINT, copies each with those NOLINTs
disabled (line numbers unchanged), runs clang-tidy on the copy with the file's compile command, and
records every finding with its caret extent. It then runs the spell on the same files and reports how many
clang-tidy findings the spell sees and the findings only the spell reports. With --also-reported it first
runs the spell over the whole tree and adds every source file it reports, so clang-tidy confirms or refutes
the spell's findings outside the NOLINT sites too.

clang-tidy results are cached by file content, compile command and clang-tidy version, so repeat runs only
re-run the spell. With --timing it also times a whole-tree run and prints Vibe's stage profile.

Example:
    tools/compare-clang-tidy/compare_clang_tidy.py ../example-project ../example-project/build/compile_commands.json
    tools/compare-clang-tidy/compare_clang_tidy.py --check use-after-move --also-reported \
        ../example-project ../example-project/build/compile_commands.json
"""

import argparse
import collections
import concurrent.futures
import csv
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path


@dataclass(frozen=True)
class Profile:
    """A clang-tidy check, the spell that replaces it, and how to read the spell's report."""

    check: str
    nolint: re.Pattern
    spell: str
    # Spell runs to compare, as (label, extra key=value arguments); the first is the reported one.
    variants: tuple = (("default", ()),)
    # Whether a report row is a finding; spells that also list accesses they judged fine mark those.
    is_finding: object = field(default=lambda row: True)


PROFILES = {
    "optional": Profile(
        check="bugprone-unchecked-optional-access",
        nolint=re.compile(r"NOLINT(NEXTLINE|BEGIN|END)?\(([^)]*unchecked-optional[^)]*)\)"),
        spell="check-optional-access.lua",
        variants=(("default", ()), ("explicit", ("prior_deref=false",))),
        is_finding=lambda row: row["status"] == "unchecked",
    ),
    "use-after-move": Profile(
        check="bugprone-use-after-move",
        nolint=re.compile(r"NOLINT(NEXTLINE|BEGIN|END)?\(([^)]*use-after-move[^)]*)\)"),
        spell="check-use-after-move.lua",
    ),
}
SOURCE_SUFFIXES = {".cpp", ".cc", ".cxx", ".ipp"}
SPELL_SUFFIXES = {".h", ".hh", ".hpp", ".hxx", ".ipp", ".cpp", ".cc", ".cxx"}


def compile_commands(path):
    with open(path) as handle:
        entries = json.load(handle)
    result = {}
    for entry in entries:
        file = Path(entry["file"])
        if not file.is_absolute():
            file = Path(entry["directory"]) / file
        result[str(file.resolve())] = entry
    return result


def nolint_files(project, paths, commands, nolint):
    """Project-relative source files with a compile command that silence the check."""
    files = []
    for top in paths:
        for root, _, names in os.walk(project / top):
            for name in names:
                path = Path(root) / name
                if path.suffix not in SOURCE_SUFFIXES or str(path.resolve()) not in commands:
                    continue
                if nolint.search(path.read_text(errors="replace")):
                    files.append(str(path.relative_to(project)))
    return sorted(files)


def tidy_version(clang_tidy):
    return subprocess.run([clang_tidy, "--version"], capture_output=True, text=True).stdout


def parse_findings(output, path, check):
    """(line, column, end column) of each finding, the end taken from the caret line under the snippet."""
    hits = set()
    lines = output.split("\n")
    prefix = re.compile(re.escape(str(path)) + r":(\d+):(\d+): warning: .*" + re.escape(check))
    for index, text in enumerate(lines):
        match = prefix.match(text)
        if not match:
            continue
        line, column = int(match[1]), int(match[2])
        end = column
        for follow in lines[index + 1 : index + 4]:
            caret = re.match(r"^\s*\d*\s*\|(.*)$", follow)
            if caret and "^" in caret[1]:
                body = caret[1]
                start = body.index("^")
                end = column + len(re.match(r"\^~*", body[start:]).group(0)) - 1
                break
        hits.add((line, column, end))
    return sorted(hits)


def clang_tidy_truth(project, rel, entry, work, clang_tidy, version, profile):
    """clang-tidy findings for one file with the check's NOLINTs disabled, cached on disk."""
    source = project / rel
    text = source.read_text(errors="replace")
    args = entry.get("arguments") or shlex.split(entry["command"])
    key = hashlib.sha256("\0".join([text, json.dumps(args), version, profile.check]).encode()).hexdigest()
    flat = f"{profile.check}__" + rel.replace("/", "__")
    cache = work / "truth" / f"{flat}.txt"
    if cache.exists():
        cached = cache.read_text().split("\n")
        if cached and cached[0] == key:
            return [tuple(map(int, row.split(":"))) for row in cached[1:] if row]

    scratch = work / "scratch" / flat
    scratch.mkdir(parents=True, exist_ok=True)
    copy = scratch / source.name
    copy.write_text(profile.nolint.sub(r"NOLNT\1(\2)", text))
    absolute = str(source.resolve())
    rewritten, skip = [], False
    for arg in args:
        if skip:
            skip = False
            continue
        if arg == "-o":
            skip = True
            continue
        rewritten.append(str(copy) if arg in (absolute, rel, entry["file"]) else arg)
    database = [{"directory": entry["directory"], "file": str(copy), "arguments": rewritten}]
    (scratch / "compile_commands.json").write_text(json.dumps(database))
    run = subprocess.run(
        [clang_tidy, "-p", str(scratch), f"--checks=-*,{profile.check}", "--config={}", "--quiet", str(copy)],
        capture_output=True,
        text=True,
    )
    if run.returncode != 0:
        raise RuntimeError(
            f"clang-tidy failed for {rel} (exit {run.returncode}):\n"
            f"{run.stderr[-2000:]}\n{run.stdout[-2000:]}"
        )
    hits = parse_findings(run.stdout, copy, profile.check)
    cache.parent.mkdir(parents=True, exist_ok=True)
    cache.write_text("\n".join([key] + [f"{l}:{c}:{e}" for l, c, e in hits]) + "\n")
    return hits


def run_spell(vibe, spell, project, files_list, symbols, report, extra):
    command = [str(vibe), "cast", "--spell", str(spell), f"files={files_list}", f"symbols={symbols}"]
    command += [f"report={report}"] + extra
    start = time.monotonic()
    run = subprocess.run(command, cwd=project, capture_output=True, text=True)
    elapsed = time.monotonic() - start
    if run.returncode not in (0, 1) and not Path(report).exists():
        sys.exit(f"spell failed:\n{run.stdout}\n{run.stderr}")
    return elapsed


def read_report(path, project):
    rows = collections.defaultdict(dict)
    with open(path) as handle:
        for row in csv.DictReader(handle, delimiter="\t"):
            key = (int(row["line"]), int(row["column"]), int(row["end_line"]), int(row["end_column"]))
            file = Path(row["file"])
            rel = str(file.relative_to(project)) if file.is_absolute() else row["file"]
            rows[rel][key] = row
    return rows


def reported_files(vibe, spell, project, paths, commands, work, extra):
    """Source files with a compile command where a whole-tree spell run reports a finding."""
    report = work / "vibe-whole-tree.tsv"
    command = [str(vibe), "cast", "--spell", str(spell), f"paths={':'.join(paths)}", f"report={report}"] + extra
    subprocess.run(command, cwd=project, capture_output=True, text=True)
    files = set()
    for rel in read_report(report, project):
        if Path(rel).suffix in SOURCE_SUFFIXES and str((project / rel).resolve()) in commands:
            files.add(rel)
    return files


def compare(files, truth, report, profile):
    """Match each clang-tidy finding to the spell access with the same start and caret extent."""
    result = {
        "tidy": 0,
        "matched": 0,
        "checked": 0,
        "missed": [],
        "checked_rows": [],
        "unchecked_rows": [],
        "extra_unchecked": [],
        "extra_checked": 0,
    }
    for file in files:
        spell = report.get(file, {})
        used = set()
        for line, column, end in truth[file]:
            result["tidy"] += 1
            candidates = [(k, r) for k, r in spell.items() if k[0] == line and k[1] == column and k not in used]
            pick = None
            if candidates and end > column:
                exact = [c for c in candidates if c[0][2] == line and c[0][3] == end]
                pick = exact[0] if exact else None
            elif candidates:
                pick = min(candidates, key=lambda c: (c[0][2], c[0][3]))
            if pick is None:
                result["missed"].append((file, line, column))
                continue
            used.add(pick[0])
            result["matched"] += 1
            row = pick[1]
            if not profile.is_finding(row):
                result["checked"] += 1
                result["checked_rows"].append((file, line, row.get("expr"), row.get("reason"), row.get("guard_line")))
            else:
                result["unchecked_rows"].append((file, line, row.get("expr") or row.get("name"), row.get("kind")))
        for key, row in spell.items():
            if key in used:
                continue
            if profile.is_finding(row):
                result["extra_unchecked"].append((file, key[0], row.get("expr") or row.get("name"), row.get("kind")))
            else:
                result["extra_checked"] += 1
    return result


def dump(path, rows):
    with open(path, "w") as handle:
        for row in rows:
            handle.write("\t".join(map(str, row)) + "\n")


def timing(vibe, spell, project, paths, extra):
    env = dict(os.environ, VIBE_PROFILE="1")
    command = [str(vibe), "cast", "--spell", str(spell), f"paths={':'.join(paths)}"] + extra
    start = time.monotonic()
    run = subprocess.run(command, cwd=project, capture_output=True, text=True, env=env)
    elapsed = time.monotonic() - start
    profile = [line for line in run.stderr.split("\n") if line.startswith("Profile:")]
    summary = [line for line in (run.stdout + run.stderr).split("\n") if "Checked " in line]
    return elapsed, profile, summary


def main():
    here = Path(__file__).resolve().parent
    repo = here.parent.parent
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("project", type=Path, help="root of the project to check")
    parser.add_argument("compile_commands", type=Path, help="the project's compile_commands.json")
    parser.add_argument("--paths", default="src:include", help="colon-separated source directories")
    parser.add_argument("--vibe", type=Path, default=repo / "build" / "vibe")
    parser.add_argument("--check", choices=sorted(PROFILES), default="optional", help="which check to compare")
    parser.add_argument("--spell", type=Path, help="the spell to run; defaults to the check's spell")
    parser.add_argument(
        "--also-reported", action="store_true", help="also run clang-tidy on files where the spell reports findings"
    )
    parser.add_argument("--clang-tidy", default="clang-tidy")
    parser.add_argument("--work", type=Path, default=repo / "build" / "compare-clang-tidy")
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    parser.add_argument("--timing", action="store_true", help="also time a whole-tree run with a stage profile")
    parser.add_argument("spell_args", nargs="*", help="extra key=value arguments for the spell")
    options = parser.parse_args()

    profile = PROFILES[options.check]
    spell = options.spell or repo / "spells" / profile.spell
    project = options.project.resolve()
    work = (options.work / options.check).resolve()
    work.mkdir(parents=True, exist_ok=True)
    paths = options.paths.split(":")
    commands = compile_commands(options.compile_commands)
    files = nolint_files(project, paths, commands, profile.nolint)
    if not files:
        sys.exit("no files silence the check with NOLINT")
    if options.also_reported:
        files = sorted(set(files) | reported_files(options.vibe, spell, project, paths, commands, work, options.spell_args))
    files_list = work / "files.txt"
    files_list.write_text("\n".join(files) + "\n")

    version = tidy_version(options.clang_tidy)
    start = time.monotonic()
    truth = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=options.jobs) as pool:
        futures = {
            pool.submit(
                clang_tidy_truth, project, rel, commands[str((project / rel).resolve())], work, options.clang_tidy,
                version, profile,
            ): rel
            for rel in files
        }
        for future in concurrent.futures.as_completed(futures):
            truth[futures[future]] = future.result()
    print(f"clang-tidy ground truth: {len(files)} files in {time.monotonic() - start:.1f}s", file=sys.stderr)

    results = {}
    for label, extra in profile.variants:
        report = work / f"vibe-{label}.tsv"
        run_spell(options.vibe, spell, project, files_list, options.paths, report, options.spell_args + list(extra))
        results[label] = compare(files, truth, read_report(report, project), profile)

    default = results["default"]
    explicit = results.get("explicit")
    tidy = default["tidy"]
    if tidy == 0:
        sys.exit("clang-tidy produced no reference findings; check the selected toolchain and compile commands")
    out = work / "details"
    out.mkdir(exist_ok=True)
    dump(out / "missed.txt", default["missed"])
    dump(out / "checked.txt", default["checked_rows"])
    dump(out / "unchecked.txt", default["unchecked_rows"])
    dump(out / "extra_unchecked.txt", default["extra_unchecked"])

    rows = []
    if options.timing:
        elapsed, stages, summary = timing(options.vibe, spell, project, paths, options.spell_args)
        rows.append(("Whole-tree spell run", f"{elapsed:.1f} s"))
    scope = "files with NOLINTs" + (" or spell findings" if options.also_reported else "")
    rows.append(
        (
            "clang-tidy findings detected",
            f"{default['matched']} / {tidy} ({100 * default['matched'] / tidy:.0f}%), on {len(files)} {scope}",
        )
    )
    if explicit is not None:
        rows.append(
            (
                "Detected findings vibe judges checked",
                f"{default['checked']} ({explicit['checked']} counting only explicit checks, i.e. with "
                "`prior_deref=false`)",
            )
        )
    rows.append(("vibe-only findings in those files", str(len(default["extra_unchecked"]))))
    print("| Measure | Value |")
    print("|---|---|")
    for name, value in rows:
        print(f"| {name} | {value} |")
    if explicit is not None:
        reasons = collections.Counter(row[3] for row in default["checked_rows"])
        print(f"\nChecked reasons on clang-tidy sites: {reasons.most_common()}")
    print(f"Details: {out}")
    if options.timing:
        print("\n" + "\n".join(summary))
        print("\n".join(stages))


if __name__ == "__main__":
    main()
