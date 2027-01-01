"""`--format json` writes one object to stdout, however a spell ends."""

import json
import pathlib
import subprocess
import sys
import tempfile

VIBE = pathlib.Path(sys.argv[1]).resolve()
ROOT = pathlib.Path(__file__).resolve().parent.parent  # Holds the bundled spells.
FOUND = """
vibe.findings.add({ file = "a.hpp", line = 1, rule = "first", message = "found", fix = {
    title = "fix", edits = { { file = "a.hpp", startByte = 0, endByte = 3, text = "long" } },
} })
"""


def cast(directory, *arguments):
    """The exit status and the report of a cast."""
    done = subprocess.run(
        [VIBE, "cast", "--format", "json", "--spell", *arguments], cwd=directory, capture_output=True, text=True
    )
    assert done.stdout.count("\n") == 1 and done.stdout.endswith("\n"), (done.stdout, done.stderr)
    report = json.loads(done.stdout)
    assert report["format"] == 1 and report["vibe"], report
    assert "first" not in done.stderr, "findings belong to the report only"
    return done.returncode, report, done.stderr


def main():
    """Cast spells that pass, fail, stop, and fix, and the lint spell."""
    with tempfile.TemporaryDirectory() as temporary:
        directory = pathlib.Path(temporary).resolve()
        spell = directory / "spell.lua"
        header = directory / "a.hpp"

        def ends(code, status, problem=""):
            header.write_text("int a;\n")
            spell.write_text(FOUND + code)
            returned, report, log = cast(directory, spell)
            assert returned == status and report["passed"] == (status == 0), (code, report, log)
            assert [finding["rule"] for finding in report["findings"]] == ["first"], report
            assert report["findings"][0]["fixit"] == report["fixits"][0]["id"] == 1, report
            assert problem in log, (code, log)

        ends("return true", 0)
        ends("return false", 1)
        ends("error('broken')", 2, "broken")
        ends("vibe.log.fatal('hopeless')", 1, "hopeless")
        ends("return 1", 2)

        # Edits are in the report, not printed beside it.
        spell.write_text(FOUND + "return false")
        status, report, _ = cast(directory, spell, "fix=preview")
        assert status == 1 and report["fixits"][0]["edits"][0]["text"] == "long", report
        assert header.read_text() == "int a;\n"
        status, report, log = cast(directory, spell, "fix=wrong")
        assert status == 2 and not report["passed"] and len(report["findings"]) == 1, (report, log)

        # After the fixes, the report shows what remains.
        spell.write_text("if vibe.files.read('a.hpp'):value():find('int') then\n" + FOUND + "return false end return true")
        status, report, _ = cast(directory, spell, "fix=apply")
        assert status == 0 and report["passed"] and report["findings"] == report["fixits"] == [], report
        assert header.read_text() == "long a;\n"

        status, report, _ = cast(directory, ROOT / "spells" / "lint.lua", "paths=.", "checks=pragma-once")
        (finding,) = report["findings"]
        assert status == 1 and finding["file"] == "a.hpp" and finding["check"] == finding["rule"] == "pragma-once", report
    print("json report cases pass")


main()
