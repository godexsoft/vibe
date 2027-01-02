"""Check `vibe relics`, `vibe relics purge`, and what a cast saves, through the real executable."""

import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

VIBE = pathlib.Path(sys.argv[1]).resolve()
SPELLS = pathlib.Path(__file__).resolve().parent.parent / "spells"
SCAN = """
local files = vibe.files.find({ vibe.args.paths }, { ".*%.[ch]pp$" }):value()
table.sort(files)
local project = vibe.project(files)
assert(not project:has_error())
for _, item in ipairs(project:value():context().functions) do print(item.name) end
return true
""".replace("%.", "\\\\.")

# Reports each file it is asked to check, and a finding in those with the word "bad".
CHECK = """
return {
    name = "%(scope)s-check",
    scope = "%(scope)s",
    run = function(env)
        local findings = {}
        for _, file in ipairs(env.targets) do
            vibe.log.info("%(scope)s checks " .. file:match("[^/]*$"))
            if env.project:source(file):find("bad") then
                findings[#findings + 1] = { file = file, line = 1, rule = "%(scope)s-check", message = "bad" }
            end
        end
        return findings
    end,
}
"""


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


def check_clean_files(root):
    """Lint checks only files that can have findings since the last run."""
    project, relics = root / "linted", root / "lint-relics"
    checks = project / ".spells" / "lib" / "lint_checks"
    checks.mkdir(parents=True)
    (project / "src").mkdir()
    for scope in ("file", "declarations"):
        (checks / f"{scope}.lua").write_text(CHECK % {"scope": scope})
    box, user, other = (project / "src" / name for name in ("box.hpp", "user.cpp", "other.cpp"))
    box.write_text("struct Box { int size(); };\n")
    user.write_text("int count(Box box) { return box.size(); }\n")
    other.write_text("int one() { return 1; }\n")

    def lint(*arguments, expected=0, **environment):
        output = run(
            project,
            "cast",
            "lint",
            "checks=file-check:declarations-check",
            *arguments,
            relics=relics,
            expected=expected,
            VIBE_BUNDLED_SPELLS=str(SPELLS),
            **environment,
        )
        return {
            scope: {name for name in ("box.hpp", "user.cpp", "other.cpp") if f"{scope} checks {name}" in output}
            for scope in ("file", "declarations")
        }, output

    everything = {"box.hpp", "user.cpp", "other.cpp"}
    both = {"file": everything, "declarations": everything}
    check(lint()[0] == both, "the first run skipped files")
    checked, output = lint()
    check(checked == {"file": set(), "declarations": set()}, output)
    check("on 3 files; 3 were clean before" in output, output)
    check(lint("clean=check")[0] == both, "clean=check skipped files")
    output = lint(VIBE_PROFILE="1")[1]
    check("find unchecked files" in output, "the profile ends before the spell")
    check("check: " not in output, "the profile shows checks that had nothing to do")
    output = lint("clean=check", VIBE_PROFILE="1")[1]
    check("check: file-check" in output and "check: declarations-check" in output, output)
    check("Profile" not in lint("clean=check")[1], "a profile is printed without VIBE_PROFILE")

    box.write_text("struct Box { long size(); };\n")
    checked, output = lint()
    check(checked == {"file": {"box.hpp"}, "declarations": {"box.hpp", "user.cpp"}}, output)

    # A file with a finding is checked until the finding is gone.
    other.write_text("int one() { return 1; } // bad\n")
    for _ in range(2):
        checked, output = lint(expected=1)
        check(checked == {"file": {"other.cpp"}, "declarations": {"other.cpp"}}, output)
        check(output.count("bad [") == 2, output)
    other.write_text("int one() { return 1; } // NOLINT bad\n")
    lint()
    check(lint()[0] == {"file": set(), "declarations": set()}, "a suppressed finding keeps a file from being clean")

    with (checks / "file.lua").open("a") as file:
        file.write("-- Changed.\n")
    check(lint()[0] == both, "changed spells trust what older ones found clean")


def main():
    """Walk one project through its first scan, reuse, edits, and a purge."""
    with tempfile.TemporaryDirectory() as temporary:
        root = pathlib.Path(temporary).resolve()
        check_clean_files(root)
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
