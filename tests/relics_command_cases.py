"""Check `vibe relics`, `vibe relics purge`, and what a cast saves, through the real executable."""

import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

VIBE = pathlib.Path(sys.argv[1]).resolve()
SCAN = """
local files = vibe.files.find({ vibe.args.paths }, { ".*%.[ch]pp$" }):value()
table.sort(files)
local project = vibe.project(files)
assert(not project:has_error())
for _, item in ipairs(project:value():context().functions) do print(item.name) end
return true
""".replace("%.", "\\\\.")


def run(directory, *arguments, relics, expected=0, executable=VIBE, **environment):
    """Run Vibe in a directory and return its output."""
    result = subprocess.run(
        [executable, *arguments],
        cwd=directory,
        env={**os.environ, "VIBE_RELIC_DIR": str(relics), **environment},
        capture_output=True,
        text=True,
        check=False,
    )
    output = result.stdout + result.stderr
    assert result.returncode == expected, (arguments, result.returncode, output)
    return output


def check(condition, output):
    """Fail with the output that broke the expectation."""
    if not condition:
        raise AssertionError(output)


def main():
    """Walk one project through its first scan, reuse, edits, and a purge."""
    with tempfile.TemporaryDirectory() as temporary:
        root = pathlib.Path(temporary).resolve()
        project, relics, spell = root / "project", root / "relics", root / "scan.lua"
        (project / "src" / "deep").mkdir(parents=True)
        (project / "src" / "a.cpp").write_text("int first();\n")
        (project / "src" / "deep" / "b.cpp").write_text("/** */ int second();\n")
        spell.write_text(SCAN)

        def cast(**environment):
            return run(project, "cast", "--spell", str(spell), "paths=src", relics=relics, **environment)

        output = run(project, "relics", relics=relics)
        check("No relics for this project." in output and str(project) in output, output)
        output = run(project, "relics", "purge", relics=relics)
        check("No relics for this project." in output, output)
        check(not relics.exists(), "listing or purging created the cache")

        first = cast()
        check("::first" in first and "::second" in first, first)
        output = run(project, "relics", relics=relics)
        check("2 files in src, " in output and output.rstrip().endswith("MB: current"), output)
        check("b.cpp:1:1" in first, "the fixture gives no warning")
        check("load relic" in cast(VIBE_PROFILE="1"), "the profile does not show the relic")
        check("files (wall)" not in cast(VIBE_PROFILE="1"), "an unchanged project was scanned")
        check(cast() == first, "a relic changes the output")

        # The spell root before the command does not choose the project.
        output = run(project, str(root), "relics", relics=relics)
        check("current" in output, output)
        output = run(root, "relics", relics=relics)
        check("No relics for this project." in output, output)

        (project / "src" / "a.cpp").write_text("int third();\n")
        output = run(project, "relics", relics=relics)
        check("1 file changed" in output, output)
        changed = cast()
        check("::third" in changed and "::first" not in changed, changed)
        check(run(project, "relics", relics=relics).count(" files in ") == 1, "the old relic was not replaced")

        next(relics.rglob("*.relic")).write_bytes(b"damaged")
        output = run(project, "relics", relics=relics)
        check("damaged" in output, output)
        check(cast() == changed, "a damaged relic changes the output")

        output = run(project, "relics", "purge", relics=relics)
        check("Purged 1 relic, " in output, output)
        check(not list(relics.rglob("*.relic")), "the purge left relics")

        # A copy of Vibe uses the same relics, but another development build scans again.
        build = root / "vibe"
        shutil.copy2(VIBE, build)

        def scanned():
            output = run(
                project,
                "cast",
                "--spell",
                str(spell),
                "paths=src",
                relics=relics,
                executable=build,
                VIBE_PROFILE="1",
            )
            return "files (wall)" in output

        cast()
        check(not scanned(), "a copy of the executable does not use the relic")
        # macOS checks the signature of an executable, so it is only changed elsewhere.
        if sys.platform != "darwin" and run(project, "--version", relics=relics).startswith("dev-"):
            with build.open("ab") as file:
                file.write(b"another build")
            check(scanned(), "a relic of another build was used")
            check(not scanned(), "the other build does not use its own relic")
            output = run(project, "relics", relics=relics)
            check("saved by another build of Vibe" in output, output)

        # An empty VIBE_RELIC_DIR turns relics off.
        check(cast(VIBE_RELIC_DIR="") == changed, "scans differ without relics")
        output = run(project, "relics", relics="", expected=2)
        check("turned off" in output, output)
        output = run(project, "relics", "purge", relics="", expected=2)
        check("turned off" in output, output)
        run(project, "relics", "unknown", relics=relics, expected=2)

        # Without any place for a cache, scans work and stay quiet.
        if os.geteuid() != 0:
            relics.chmod(0o500)
            check(cast() == changed, "an unwritable cache changes the output")
            relics.chmod(0o700)


if __name__ == "__main__":
    main()
