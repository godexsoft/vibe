"""Check the `lsp` spell the way an editor uses it, over pipes."""

import concurrent.futures
import json
import os
import pathlib
import queue
import subprocess
import sys
import tempfile
import threading
import time

VIBE = pathlib.Path(sys.argv[1]).resolve()
ROOT = pathlib.Path(__file__).resolve().parent.parent  # Holds the bundled spells.
PATIENCE = 15
QUIET = 2.5
SAFE = "#pragma once\n#include <optional>\nint* find();\n"
OPTIONAL = SAFE.replace("int*", "std::optional<int>")
USER = '#include "find.hpp"\n\nint use()\n{\n    auto const found = find();\n    return *found;\n}\n'
OTHER = "int other();\n"
DOCUMENTED = "#pragma once\n/** @brief Adds.\n * @param wrong Not there. */\nint add(int a);\n\nint bare();\n"
GAP_CHECK = """
local M = { name = "gap" }
function M.run(env)
    local file = env.targets[1]
    vibe.fixits.add({ title = "Add a line", edits = { vibe.fixits.insert(file, 14, "\\n") } })
    return { { file = file, line = 2, rule = "gap", message = "add a line below" } }
end
return M
"""
UNCHECKED = "unchecked access to optional"


class Server:
    """One running language server and the messages it sent."""

    def __init__(self, project, relics, *arguments):
        self.project = project
        self.ids = 0
        self.received = queue.Queue()
        self.process = subprocess.Popen(
            [VIBE, "cast", "--spell", ROOT / "spells" / "lsp.lua", *arguments],
            cwd=project,
            env={**os.environ, "PWD": str(project), "VIBE_RELIC_DIR": str(relics)},
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self.errors = []
        threading.Thread(target=self.read_messages, daemon=True).start()
        threading.Thread(target=self.read_errors, daemon=True).start()

    def read_messages(self):
        """Collect messages until the server closes its output."""
        while header := self.process.stdout.readline():
            assert header.startswith(b"Content-Length: "), header
            assert self.process.stdout.readline() == b"\r\n"
            self.received.put(json.loads(self.process.stdout.read(int(header.split()[1]))))
        self.received.put(None)

    def read_errors(self):
        """Keep the log for failure reports."""
        self.errors.extend(line.decode() for line in self.process.stderr)

    def send_together(self, *messages):
        """Send several messages in one piece."""
        data = b""
        for method, params in messages:
            body = json.dumps({"jsonrpc": "2.0", "method": method, "params": params}).encode()
            data += b"Content-Length: %d\r\n\r\n%s" % (len(body), body)
        self.process.stdin.write(data)
        self.process.stdin.flush()

    def uri(self, name):
        """The URI of a file in the project."""
        return (self.project / name).as_uri()

    def notify(self, kind, name):
        """Tell the server that a document was opened, saved, or closed."""
        self.send_together((f"textDocument/{kind}", {"textDocument": {"uri": self.uri(name)}}))

    def request(self, method, params):
        """Send a request and return its result; diagnostics that arrive first are put back."""
        self.ids += 1
        body = json.dumps({"jsonrpc": "2.0", "id": self.ids, "method": method, "params": params}).encode()
        self.process.stdin.write(b"Content-Length: %d\r\n\r\n%s" % (len(body), body))
        self.process.stdin.flush()
        others = []
        while (message := self.next()).get("id") != self.ids:
            others.append(message)
        for other in others:
            self.received.put(other)
        return message["result"]

    def next(self, timeout=PATIENCE):
        """The next message of the server."""
        try:
            message = self.received.get(timeout=timeout)
        except queue.Empty:
            raise AssertionError("no message from the server:\n" + "".join(self.errors)) from None
        assert message is not None, "the server ended:\n" + "".join(self.errors)
        return message

    def diagnostics(self, name):
        """The messages in the next diagnostics, which must be about this file."""
        message = self.next()
        assert message["method"] == "textDocument/publishDiagnostics", message
        assert message["params"]["uri"] == self.uri(name), (name, message)
        return [item["message"] for item in message["params"]["diagnostics"]]

    def expect_quiet(self):
        """Check that nothing else arrives."""
        try:
            message = self.received.get(timeout=QUIET)
        except queue.Empty:
            return
        raise AssertionError((message, "".join(self.errors)))


def mentions(messages, text):
    """Whether any message contains the text."""
    return any(text in message for message in messages)


def edit(path, text):
    """Replace a file; editors and git do it like this."""
    temporary = path.with_name("." + path.name + ".new")
    temporary.write_text(text)
    temporary.replace(path)


def walk(server, source):
    """Open, save, and change files, and watch what the server says."""
    capabilities = server.request("initialize", {"rootUri": server.project.as_uri()})["capabilities"]
    assert capabilities["codeActionProvider"] is True
    server.send_together(("initialized", {}))
    assert server.request("unknown/request", {}) is None

    server.notify("didOpen", "src/user.cpp")
    assert not mentions(server.diagnostics("src/user.cpp"), UNCHECKED)
    server.notify("didOpen", "src/other.cpp")
    assert not mentions(server.diagnostics("src/other.cpp"), UNCHECKED)

    # A saved declaration affects the other open files, which are checked after the saved one.
    server.notify("didOpen", "src/find.hpp")
    server.diagnostics("src/find.hpp")
    (source / "find.hpp").write_text(OPTIONAL)
    server.notify("didSave", "src/find.hpp")
    server.diagnostics("src/find.hpp")
    others = {}
    for _ in range(2):
        params = server.next()["params"]
        others[params["uri"]] = [item["message"] for item in params["diagnostics"]]
    assert mentions(others[server.uri("src/user.cpp")], UNCHECKED), others
    assert not mentions(others[server.uri("src/other.cpp")], UNCHECKED), others
    server.expect_quiet()

    # An edit inside a function body affects only its file. Several saves at once need one run.
    (source / "user.cpp").write_text(USER.replace("return *found", "return found ? *found : 0"))
    save = ("textDocument/didSave", {"textDocument": {"uri": server.uri("src/user.cpp")}})
    server.send_together(save, save, save)
    assert not mentions(server.diagnostics("src/user.cpp"), UNCHECKED)
    server.expect_quiet()

    # Another program edits an open file, then a header that is not open.
    edit(source / "user.cpp", USER)
    assert mentions(server.diagnostics("src/user.cpp"), UNCHECKED)
    server.notify("didClose", "src/find.hpp")
    assert server.diagnostics("src/find.hpp") == []
    server.notify("didClose", "src/other.cpp")
    assert server.diagnostics("src/other.cpp") == []
    edit(source / "find.hpp", SAFE)
    assert not mentions(server.diagnostics("src/user.cpp"), UNCHECKED)

    # A new file, one outside of the watched directories, and one that is gone.
    (source / "new.cpp").write_text(USER)
    (server.project / "tool.cpp").write_text(USER.replace("find.hpp", "src/find.hpp"))
    server.notify("didOpen", "src/new.cpp")
    assert not mentions(server.diagnostics("src/new.cpp"), UNCHECKED)
    server.diagnostics("src/user.cpp")
    server.notify("didOpen", "tool.cpp")
    assert not mentions(server.diagnostics("tool.cpp"), UNCHECKED)
    for _ in range(2):
        server.next()
    server.expect_quiet()
    (source / "new.cpp").unlink()
    assert server.diagnostics("src/new.cpp") == []


def check_fixes(server, source):
    """Fixes belong to the saved text, even when they are requested right after the save."""
    text = "#ifndef GUARD_HPP\n#define GUARD_HPP\nint guarded();\n#endif\n"
    everything = {"start": {"line": 0, "character": 0}, "end": {"line": 100, "character": 0}}
    where = {"textDocument": {"uri": server.uri("src/guard.hpp")}, "range": everything}

    def fixed_lines():
        actions = server.request("textDocument/codeAction", where)
        edits = [edit for action in actions for edit in action["edit"]["changes"][server.uri("src/guard.hpp")]]
        return sorted(edit["range"]["start"]["line"] for edit in edits)

    (source / "guard.hpp").write_text(text)
    server.notify("didOpen", "src/guard.hpp")
    before = fixed_lines()
    assert before == [0, 3], before
    (source / "guard.hpp").write_text(text.replace("int guarded", "// One.\n// Two.\nint guarded"))
    server.notify("didSave", "src/guard.hpp")
    after = fixed_lines()
    assert after == [0, 5], after


def check_paths(root):
    """The files outside of `src` get the same documentation findings as from `lint`."""
    project = root / "paths"
    for directory in ("include", "src"):
        (project / directory).mkdir(parents=True)
    (project / "include" / "add.hpp").write_text(DOCUMENTED)
    (project / "src" / "add.cpp").write_text('#include "add.hpp"\n')
    server = Server(project, root / "path-relics", "paths=include:src")
    server.request("initialize", {"rootUri": project.as_uri()})
    server.notify("didOpen", "include/add.hpp")
    messages = server.diagnostics("include/add.hpp")
    assert mentions(messages, "unknown @param wrong"), messages
    assert mentions(messages, "::bare [functions] missing documentation"), messages
    server.process.stdin.close()
    assert server.process.wait(PATIENCE) == 0, server.errors


def check_ranges(root):
    """A diagnostic names its rule and marks exactly the code it is about, in UTF-16 units, or else its line."""
    project = root / "ranges"
    (project / "src").mkdir(parents=True)
    (project / "src" / "find.hpp").write_text(OPTIONAL)
    (project / "src" / "user.cpp").write_text(
        USER.replace("return *found", "/* \u00e4\U0001d11e */ return *found"), encoding="utf-8"
    )
    (project / "src" / "guard.hpp").write_text("int guarded();\n")
    server = Server(project, root / "range-relics", "checks=optional-access:pragma-once")
    server.request("initialize", {"rootUri": project.as_uri()})
    expected = {
        "src/user.cpp": ("optional-access", UNCHECKED + " 'found'", (5, 22), (5, 27)),
        "src/guard.hpp": ("pragma-once", "put #pragma once on the first line of every header", (0, 0), (0, 14)),
    }
    for name, (code, message, start, end) in expected.items():
        server.notify("didOpen", name)
        assert server.next()["params"]["diagnostics"] == [
            {
                "source": "vibe",
                "code": code,
                "severity": 2,
                "message": message,
                "range": {
                    "start": {"line": start[0], "character": start[1]},
                    "end": {"line": end[0], "character": end[1]},
                },
            }
        ], name
    server.process.stdin.close()
    assert server.process.wait(PATIENCE) == 0, server.errors


def check_inserted_lines(root):
    """The fix that inserts a line is offered on both lines around it, and on no other."""
    project = root / "insert"
    checks = project / ".spells" / "lib" / "lint_checks"
    checks.mkdir(parents=True)
    (checks / "gap.lua").write_text(GAP_CHECK)
    (project / "src").mkdir()
    (project / "src" / "gap.cpp").write_text("int a;\nint b;\nint c;\nint d;\n")
    server = Server(project, root / "insert-relics", "checks=gap")
    server.request("initialize", {"rootUri": project.as_uri()})
    server.notify("didOpen", "src/gap.cpp")
    server.diagnostics("src/gap.cpp")
    offered = []
    for line in range(4):
        cursor = {"line": line, "character": 2}
        where = {"textDocument": {"uri": server.uri("src/gap.cpp")}, "range": {"start": cursor, "end": cursor}}
        if server.request("textDocument/codeAction", where):
            offered.append(line)
    assert offered == [1, 2], offered

    def fixes_in(text):
        """Tell the server about unsaved text, and apply each fix it offers to that text."""
        document = {"uri": server.uri("src/gap.cpp"), "version": 2}
        change = {"textDocument": document, "contentChanges": [{"text": text}]}
        server.send_together(("textDocument/didChange", change))
        everything = {"start": {"line": 0, "character": 0}, "end": {"line": 100, "character": 0}}
        results = []
        for action in server.request("textDocument/codeAction", {"textDocument": document, "range": everything}):
            (edit,) = action["edit"]["changes"][document["uri"]]
            lines = text.splitlines(keepends=True)
            assert edit["range"]["start"] == edit["range"]["end"] and edit["range"]["start"]["character"] == 0, edit
            lines.insert(edit["range"]["start"]["line"], edit["newText"])
            results.append("".join(lines))
        return results

    saved = "int a;\nint b;\nint c;\nint d;\n"
    assert fixes_in(saved) == ["int a;\nint b;\n\nint c;\nint d;\n"]
    assert fixes_in("// \u00e4\n\n" + saved) == ["// \u00e4\n\nint a;\nint b;\n\nint c;\nint d;\n"], "it moves along"
    assert fixes_in(saved + "int e;\n") == ["int a;\nint b;\n\nint c;\nint d;\nint e;\n"]
    assert fixes_in("int a;\nint b;\n\nint c;\nint d;\n") == [], "it was applied already"
    assert fixes_in(saved) == ["int a;\nint b;\n\nint c;\nint d;\n"], "an undo brings it back"
    server.process.stdin.close()
    assert server.process.wait(PATIENCE) == 0, server.errors


def check_pieces(root):
    """Messages arrive in pieces of any size, with other headers and spellings; a length counts bytes."""
    server = Server(root / "project", root / "piece-relics")

    def framed(number, header):
        body = json.dumps({"id": number, "method": "unknown/\u00e4" + "x" * 300}, ensure_ascii=False).encode()
        return header % len(body) + body

    data = framed(1, b"Content-Length: %d\r\n\r\n")
    data += framed(2, b"content-type: x\r\nCONTENT-LENGTH:%d\r\n\r\n")
    data += framed(3, b"Content-Length: %d\r\nContent-Type: x\r\n\r\n")
    for size in (1, 7, 100, len(data)):
        for start in range(0, len(data), size):
            server.process.stdin.write(data[start : start + size])
            server.process.stdin.flush()
        assert [server.next()["id"] for _ in range(3)] == [1, 2, 3], size
    server.process.stdin.close()
    assert server.process.wait(PATIENCE) == 0, server.errors


def check_broken_input(root):
    """Input that is not a message ends the server with an error."""

    def fails(data):
        server = Server(root / "project", root / "broken-relics")
        server.process.stdin.write(data)
        server.process.stdin.flush()
        assert server.process.wait(PATIENCE) != 0, (data[:60], server.errors)

    with concurrent.futures.ThreadPoolExecutor() as pool:
        list(
            pool.map(
                fails,
                (
                    b"hello\r\n\r\n",
                    b"Content-Type: x\r\n\r\n",
                    b"Content-Length: many\r\n\r\n",
                    b"Content-Length:\r\n\r\n",
                    b"Content-Length: -4\r\n\r\n",
                    b"x" * 5000,
                ),
            )
        )


def relics_in(directory):
    """The relics and what identifies their content on disk."""
    return {path.name: path.stat().st_ino for path in directory.rglob("*.relic")}


def check_relics(project, relics):
    """Every start uses the same relic, and a session leaves one for the text it ended with."""
    source = project / "src"

    def session(first, change=None, *arguments):
        server = Server(project, relics, *arguments)
        server.request("initialize", {"rootUri": project.as_uri()})
        server.notify("didOpen", first)
        server.diagnostics(first)
        if change:
            (source / "user.cpp").write_text(change)
            server.notify("didOpen", "src/user.cpp")
            # The first scan can notice the edit before the server reads this message, and checks the first file again.
            while server.next()["params"]["uri"] != server.uri("src/user.cpp"):
                pass
        return server

    def end(server):
        server.process.stdin.close()
        assert server.process.wait(PATIENCE) == 0, server.errors

    end(session("src/user.cpp"))
    first = relics_in(relics)
    assert len(first) == 1, first
    end(session("src/other.cpp"))
    end(session("src/find.hpp"))
    assert relics_in(relics) == first, "a start that changes nothing makes no relic"

    # The end of a session saves its edits, and the next start only reads them.
    end(session("src/other.cpp", USER + "\nint added();\n"))
    second = relics_in(relics)
    assert second.keys() == first.keys() and second != first, (first, second)
    end(session("src/other.cpp"))
    assert relics_in(relics) == second

    # So does a pause.
    server = session("src/other.cpp", USER + "\nint more();\n", "save_after=0.5")
    deadline = time.monotonic() + PATIENCE
    while relics_in(relics) == second:
        assert time.monotonic() < deadline, "a pause saves nothing"
        time.sleep(0.05)
    end(server)
    assert relics_in(relics).keys() == first.keys()


def main():
    """Run one session that ends with `exit`, one whose input ends, and several that share relics."""
    with tempfile.TemporaryDirectory() as temporary:
        root = pathlib.Path(temporary).resolve()
        source = root / "project" / "src"
        source.mkdir(parents=True)
        (source / "find.hpp").write_text(SAFE)
        (source / "user.cpp").write_text(USER)
        (source / "other.cpp").write_text(OTHER)

        check_paths(root)
        check_ranges(root)
        check_inserted_lines(root)
        check_pieces(root)
        check_broken_input(root)
        check_relics(root / "project", root / "session-relics")
        (source / "user.cpp").write_text(USER)
        server = Server(root / "project", root / "relics")
        walk(server, source)
        server.send_together(("exit", None))
        assert server.process.wait(PATIENCE) == 0, server.errors

        server = Server(root / "project", root / "relics")
        server.request("initialize", {"rootUri": None})
        check_fixes(server, source)
        server.process.stdin.close()
        assert server.process.wait(PATIENCE) == 0, server.errors
        assert not any("error" in line for line in server.errors), server.errors
    print("lsp cases pass")


main()
