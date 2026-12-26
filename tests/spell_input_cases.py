"""User input errors should be spell failures with diagnostics, not Lua errors."""

import pathlib
import subprocess
import sys


root = pathlib.Path(__file__).resolve().parent.parent
vibe = sys.argv[1]
cases = [
    (["lint", "checks=bogus", "paths=samples/testproject"], "Unknown check: bogus"),
    (["lint", "paths="], "paths must contain a source directory"),
    (["symbol-jump", "paths="], "paths must contain a source directory"),
    (["project-browser", "paths=samples/testproject", "snapshot=bad"], "snapshot must look like 120x40"),
    (["api-changes"], "pass snapshot=PATH or baseline=PATH"),
    (["api-changes", "paths=samples/testproject", "baseline=/tmp/vibe-missing-baseline-918273"],
     "Failed to open file: /tmp/vibe-missing-baseline-918273"),
    (["architecture", "paths=samples/testproject", "allowlist=/tmp/vibe-missing-allowlist-918273"],
     "Failed to open file: /tmp/vibe-missing-allowlist-918273"),
    (["architecture", "paths=samples/testproject", "rules=/tmp/vibe-missing-rules-918273"],
     "cannot open /tmp/vibe-missing-rules-918273"),
    (["change-impact", "symbols="], "pass symbols=NAME[,NAME...]"),
    (["diff-review", "view=bad"], "view must be diff, lens, or fixits"),
    (["html-doc", "paths="], "paths must contain a source directory"),
    (["llm-doc", "paths="], "paths has no directories"),
    (["xml-doc", "paths="], "No XML input paths"),
    (["check-examples", "paths=", "compile_commands=build/compile_commands.json"],
     "paths must name a source directory or file"),
]

for args, message in cases:
    result = subprocess.run([vibe, "cast", *args], cwd=root, text=True, capture_output=True, check=False)
    output = result.stdout + result.stderr
    if result.returncode != 1 or f"error: {message}" not in output or "lua: error:" in output or "VIBE_FATAL" in output:
        raise AssertionError(f"{args}: unexpected result {result.returncode}\n{output}")
