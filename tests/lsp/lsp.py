"""lsp.py <coil binary>: `coil lsp`, driven over pipes.

Lifecycle, framing, malformed input, positions, incremental edits against a
model of the document, URIs, projects and their diagnostics, debouncing and
memory use. Positions are checked with syntax diagnostics: the lexer reports
every '#' and every non-ASCII character outside strings and comments.
"""
import json
import os
import pathlib
import queue
import random
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import traceback

WINDOWS = sys.platform in ("win32", "cygwin", "msys")
LINUX = sys.platform.startswith("linux")
TIMEOUT = 20
COIL = os.path.abspath(sys.argv[1])
FAILURES = []
SERVERS = []


def check(condition, message):
    if not condition:
        FAILURES.append(message)
        where = traceback.extract_stack()[-2]
        print("failed (line %d): %s" % (where.lineno, message[:600]))
    return condition


def frame(message):
    body = message if isinstance(message, bytes) else json.dumps(message, ensure_ascii=False).encode()
    return b"Content-Length: %d\r\n\r\n" % len(body) + body


class Server:
    def __init__(self, *args):
        self.process = subprocess.Popen([COIL, "lsp", "--stdio", *args], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                        env=dict(os.environ, ASAN_OPTIONS="quarantine_size_mb=4"))
        SERVERS.append(self)
        self.messages = queue.Queue()
        self.stderr = []
        self.published = []  # every publishDiagnostics, in order
        self.shown = {}  # uri -> diagnostics, as a client would hold them
        self.next_id = 0
        self.threads = [threading.Thread(target=self.read, daemon=True),
                        threading.Thread(target=self.drain, daemon=True)]
        for t in self.threads:
            t.start()

    def drain(self):
        for line in self.process.stderr:
            self.stderr.append(line.decode(errors="replace"))
            del self.stderr[:-200]

    def read(self):
        out = self.process.stdout
        while True:
            header = out.readline()
            if not header:
                break
            found = re.fullmatch(rb"Content-Length: (\d+)\r\n", header)
            if not found or out.readline() != b"\r\n":
                self.messages.put({"garbage": header})
                break
            body = out.read(int(found[1]))
            try:
                self.messages.put(json.loads(body.decode("utf-8")))
            except ValueError:
                self.messages.put({"garbage": body})
        self.messages.put(None)

    def write(self, data):
        self.process.stdin.write(data)
        self.process.stdin.flush()

    def receive(self, timeout=TIMEOUT):
        """The next message from the server; raises if there is none."""
        try:
            message = self.messages.get(timeout=timeout)
        except queue.Empty:
            raise AssertionError("no message in %d s; stderr: %s" % (timeout, "".join(self.stderr[-30:])))
        if message is None:
            self.messages.put(None)
            raise AssertionError("the server stopped (%s); stderr: %s" %
                                 (self.process.poll(), "".join(self.stderr[-60:])))
        if "garbage" in message:
            raise AssertionError("not a message on stdout: %r" % message["garbage"][:200])
        assert message.get("jsonrpc") == "2.0", message
        if message.get("method") == "textDocument/publishDiagnostics":
            self.published.append(message["params"])
            self.shown[message["params"]["uri"]] = message["params"]["diagnostics"]
        return message

    def notify(self, method, params=None):
        self.write(frame({"jsonrpc": "2.0", "method": method, "params": params or {}}))

    def send_request(self, method, params=None):
        self.next_id += 1
        self.write(frame({"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params or {}}))
        return self.next_id

    def response(self, request_id):
        while True:
            message = self.receive()
            if "method" not in message and message.get("id") == request_id:
                return message

    def request(self, method, params=None):
        return self.response(self.send_request(method, params))

    def result(self, method, params=None):
        answer = self.request(method, params)
        assert "result" in answer, "%s: %s" % (method, answer)
        return answer["result"]

    def diagnostics(self, uri, version=None):
        """Waits for a publishDiagnostics for uri (and that version)."""
        while True:
            message = self.receive()
            if message.get("method") == "textDocument/publishDiagnostics":
                params = message["params"]
                if params["uri"] == uri and (version is None or params.get("version") == version):
                    return params["diagnostics"]

    def settle(self):
        """Waits until what was sent has been handled and published: the
        analysis after a request precedes the next request's answer."""
        self.result("textDocument/hover", {})
        self.result("textDocument/hover", {})

    def initialize(self, encodings=None, snippets=True, details=True):
        caps = {"textDocument": {
            "completion": {"completionItem": {"snippetSupport": snippets, "labelDetailsSupport": details}},
            "signatureHelp": {"signatureInformation": {"parameterInformation": {"labelOffsetSupport": True}}}}}
        if encodings:
            caps["general"] = {"positionEncodings": encodings}
        result = self.result("initialize", {"processId": None, "rootUri": None, "capabilities": caps})
        self.notify("initialized")
        return result

    def open(self, uri, text, version=1, language="coil"):
        self.notify("textDocument/didOpen",
                    {"textDocument": {"uri": uri, "languageId": language, "version": version, "text": text}})

    def change(self, uri, version, *changes):
        changes = [c if isinstance(c, dict) else {"text": c} for c in changes]
        self.notify("textDocument/didChange",
                    {"textDocument": {"uri": uri, "version": version}, "contentChanges": changes})

    def close(self, uri):
        self.notify("textDocument/didClose", {"textDocument": {"uri": uri}})

    def watched(self):
        self.notify("workspace/didChangeWatchedFiles", {"changes": []})

    def wait_exit(self):
        try:
            code = self.process.wait(TIMEOUT)
        except subprocess.TimeoutExpired:
            self.process.kill()
            raise AssertionError("the server did not exit")
        for t in self.threads:
            t.join(TIMEOUT)
        return code

    def stop(self):
        """shutdown and exit; checks the exit code (a sanitizer's differs)."""
        self.result("shutdown")
        self.notify("exit")
        code = self.wait_exit()
        check(code == 0, "exit code %d after shutdown; stderr: %s" % (code, "".join(self.stderr[-60:])))
        while True:
            message = self.messages.get(timeout=TIMEOUT)
            if message is None:
                break
            check("garbage" not in message, "not a message on stdout: %r" % message)


def uri_of(path):
    return pathlib.Path(path).as_uri()


def units(char, encoding):
    return len(char.encode("utf-8")) if encoding == "utf-8" else 2 if ord(char) > 0xFFFF else 1


def position(text, index, encoding="utf-16"):
    line = text.count("\n", 0, index)
    start = text.rfind("\n", 0, index) + 1
    return {"line": line, "character": sum(units(c, encoding) for c in text[start:index])}


def index_of(text, pos, encoding):
    """What the server makes of a position: the model to compare with."""
    start = 0
    for _ in range(pos["line"]):
        found = text.find("\n", start)
        if found < 0:
            return len(text)
        start = found + 1
    end = text.find("\n", start)
    if end < 0:
        end = len(text)
    elif end > start and text[end - 1] == "\r":
        end -= 1
    done, at = 0, start
    while at < end and done + units(text[at], encoding) <= pos["character"]:
        done += units(text[at], encoding)
        at += 1
    return at


def marks(text, encoding):
    """The lexer's diagnostics for a text of '#', non-ASCII, 'a' and spaces."""
    out = []
    for i, c in enumerate(text):
        if c == "#" or ord(c) > 127:
            start = position(text, i, encoding)
            end = {"line": start["line"], "character": start["character"] + units(c, encoding)}
            out.append((start["line"], start["character"], end["line"], end["character"]))
    return out


def lexical(diagnostics):
    out = []
    for d in diagnostics:
        if d["message"].startswith(("unexpected character", "unexpected non-ASCII")):
            r = d["range"]
            out.append((r["start"]["line"], r["start"]["character"], r["end"]["line"], r["end"]["character"]))
    return out


def ranged(a, b, text):
    return {"range": {"start": a, "end": b}, "text": text}


# ---- Lifecycle and framing --------------------------------------------------

def test_lifecycle():
    s = Server()
    answer = s.request("textDocument/hover", {})
    check(answer.get("error", {}).get("code") == -32002, "before initialize: %s" % answer)
    s.open("file:///tmp/early.cl", "#")  # ignored
    result = s.initialize()
    caps = result["capabilities"]
    check(caps["positionEncoding"] == "utf-16", str(caps))
    check(caps["textDocumentSync"] == {"openClose": True, "change": 2, "save": True}, str(caps))
    check(caps["hoverProvider"] and caps["definitionProvider"], str(caps))
    check(caps["completionProvider"]["triggerCharacters"] == [".", "@"], str(caps))
    check(caps["signatureHelpProvider"]["triggerCharacters"] == ["(", ","], str(caps))
    check(caps["signatureHelpProvider"]["retriggerCharacters"] == [","], str(caps))
    check(s.request("initialize", {}).get("error", {}).get("code") == -32600, "second initialize")
    s.notify("$/cancelRequest", {"id": 1})
    s.notify("$/setTrace", {"value": "off"})
    s.notify("made/up")
    for method in ("made/up", "$/made/up", "textDocument/rename"):
        answer = s.request(method)
        check(answer.get("error", {}).get("code") == -32601, "%s: %s" % (method, answer))
    s.write(frame({"jsonrpc": "2.0", "id": "a\"b \u00e9", "method": "made/up"}))
    check(s.receive()["id"] == "a\"b \u00e9", "a string id is echoed")
    s.write(frame({"jsonrpc": "2.0", "id": 99, "result": None}))  # a response: ignored
    check(s.result("shutdown") is None, "shutdown")
    check(s.request("textDocument/hover", {}).get("error", {}).get("code") == -32600, "after shutdown")
    s.notify("exit")
    check(s.wait_exit() == 0, "exit after shutdown")
    check(not s.published, "nothing was published")

    s = Server()
    s.initialize()
    s.notify("exit")
    check(s.wait_exit() == 1, "exit without shutdown")
    for shut in (False, True):
        s = Server()
        s.initialize()
        if shut:
            s.result("shutdown")
        s.process.stdin.close()
        check(s.wait_exit() == (0 if shut else 1), "end of input, shutdown: %s" % shut)
    s = Server()
    s.process.stdin.close()
    check(s.wait_exit() == 1, "no input at all")
    s = Server("--clientProcessId=1")
    s.initialize()
    s.stop()

    done = subprocess.run([COIL, "lsp", "--bogus"], capture_output=True, stdin=subprocess.DEVNULL, timeout=TIMEOUT)
    check(done.returncode == 2 and done.stdout == b"", "a wrong argument: %s" % done)

    s = Server()
    check(s.initialize(["utf-32", "utf-8", "utf-16"])["capabilities"]["positionEncoding"] == "utf-8", "utf-8")
    s.stop()


def test_framing():
    s = Server()
    s.initialize()
    # A message in pieces of a few bytes.
    data = frame({"jsonrpc": "2.0", "id": 1000, "method": "made/up", "params": {"x": "\u00e9\U0001F600" * 20}})
    for i in range(0, len(data), 7):
        s.write(data[i:i + 7])
        if i % 70 == 0:
            time.sleep(0.002)
    check(s.response(1000)["error"]["code"] == -32601, "split message")
    # Several in one write, one with more headers and another case.
    body = b'{"jsonrpc":"2.0","id":1002,"method":"made/up"}'
    other = (b"content-length:   %d\r\nContent-Type: application/vscode-jsonrpc; charset=utf-8\r\n\r\n" % len(body)
             + body)
    s.write(frame({"jsonrpc": "2.0", "id": 1001, "method": "made/up"}) + other
            + frame({"jsonrpc": "2.0", "id": 1003, "method": "made/up"}))
    ids = [s.receive()["id"] for _ in range(3)]
    check(ids == [1001, 1002, 1003], str(ids))
    s.stop()


def test_malformed():
    s = Server()
    s.initialize()

    def alive(what):
        answer = s.request("made/up")
        check(answer["error"]["code"] == -32601, "after %s: %s" % (what, answer))

    def error(body, code, what):
        s.write(frame(body))
        answer = s.receive()
        check(answer.get("error", {}).get("code") == code and answer.get("id") is None, "%s: %s" % (what, answer))
        alive(what)

    for body in (b"{", b"", b"{]", b'{"a" 1}', b'"\x01"', b"nul", b"{} {}", b'{"a":"\\x"}', b'{"a":"\\u12"}',
                 b"[1,]", b"01x", b"[" * 100000 + b"]" * 100000, b'{"a":' * 5000 + b"1" + b"}" * 5000,
                 b"[" + b"1," * 2000000 + b"1]"):
        error(body, -32700, repr(body[:30]))
    for body in (b"[]", b"1", b'"x"', b"null", b"true"):
        error(body, -32600, repr(body))
    # Too large a message is skipped.
    size = (64 << 20) + 1
    s.write(b"Content-Length: %d\r\n\r\n" % size)
    s.write(b" " * size)
    check(s.receive()["error"]["code"] == -32600, "too large")
    alive("a large message")
    # Noise between messages is dropped.
    s.write(b"garbage\r\nContent-Length: nonsense\r\n\r\n" + b"x" * 20000 + b"\r\n")
    alive("noise")

    # Fields missing and of the wrong types.
    uri = "file:///tmp/coil-lsp-none/x.cl"
    s.open(uri, "class A {}")
    values = [None, 1, -1, 1e300, True, "", "x", "file://", "file:///%00", "file:///%zz", [], {}, [1], {"uri": 1},
              {"uri": uri}, {"line": -5, "character": 1e99}]
    keys = ["textDocument", "position", "contentChanges", "text", "uri", "range", "start", "end", "version",
            "languageId", "line", "character"]
    methods = ["textDocument/" + m for m in ("hover", "definition", "completion", "signatureHelp")]
    notes = ["textDocument/" + m for m in ("didOpen", "didChange", "didSave", "didClose")]
    random.seed(1)

    def anything(depth):
        if depth < 3 and random.random() < 0.6:
            return {random.choice(keys): anything(depth + 1) for _ in range(random.randrange(4))}
        if depth < 3 and random.random() < 0.3:
            return [anything(depth + 1) for _ in range(random.randrange(3))]
        return random.choice(values)

    batch, ids = bytearray(), []
    for i in range(1500):
        params = anything(0)
        if i % 3 == 0:
            params = {"textDocument": {"uri": uri, "text": anything(2), "languageId": anything(2)},
                      "position": anything(1), "contentChanges": anything(1)}
        if i % 2:
            batch += frame({"jsonrpc": "2.0", "id": 5000 + i, "method": random.choice(methods), "params": params})
            ids.append(5000 + i)
        else:
            batch += frame({"jsonrpc": "2.0", "method": random.choice(notes), "params": params})
    # Bodies with bytes changed: mostly not JSON, or not UTF-8.
    good = json.dumps({"jsonrpc": "2.0", "method": "textDocument/didChange", "params": {
        "textDocument": {"uri": uri, "version": 2},
        "contentChanges": [ranged({"line": 0, "character": 1}, {"line": 0, "character": 3}, "\u00e9#")]}}).encode()
    for i in range(1500):
        body = bytearray(good)
        for _ in range(random.randrange(1, 4)):
            body[random.randrange(len(body))] = random.randrange(256)
        if b'"exit"' not in body:
            batch += frame(bytes(body))
    s.write(bytes(batch))
    s.write(frame({"jsonrpc": "2.0", "id": "end", "method": "made/up"}))
    answered = set()
    while True:
        message = s.receive()
        if message.get("id") == "end":
            break
        if "method" not in message and message.get("id") in ids:
            answered.add(message["id"])
    check(len(answered) == len(ids), "%d of %d requests answered" % (len(answered), len(ids)))
    # Unknown documents.
    for method in methods:
        params = {"textDocument": {"uri": "file:///nowhere/at/all.cl"}, "position": {"line": 0, "character": 0}}
        check(s.result(method, params) is None, method)
    s.stop()


# ---- Positions and edits ----------------------------------------------------

def test_positions(tmp, encoding):
    s = Server()
    s.initialize([encoding])
    uri = uri_of(os.path.join(tmp, "positions.cl"))
    text = "\ufeffaa \u00e9 #\r\n\u4e2d\U0001F600 #\n\n  #\u00e9#"
    s.open(uri, text)
    found = lexical(s.diagnostics(uri, 1))
    check(found == marks(text[1:], encoding), "%s: %s" % (encoding, found))
    check(all(d["severity"] == 1 and d["source"] == "coil" for d in s.shown[uri]), str(s.shown[uri]))
    # A syntax error that is not the lexer's, and then none.
    s.change(uri, 2, "class \u0041 {")
    check(len(s.diagnostics(uri, 2)) >= 1, "parse error")
    s.change(uri, 3, "class A {}")
    check(s.diagnostics(uri, 3) == [], "fixed")
    s.change(uri, 4, "#")
    check(len(s.diagnostics(uri, 4)) == 1, "broken again")
    s.close(uri)
    check(s.diagnostics(uri) == [], "closing clears a loose file")
    # Documents that are not files.
    s.open("untitled:Untitled-1", "#")
    check(len(s.diagnostics("untitled:Untitled-1")) == 1, "untitled")
    s.stop()


def test_edits(tmp, encoding, seed):
    s = Server()
    s.initialize([encoding])
    uri = uri_of(os.path.join(tmp, "edits.cl"))
    random.seed(seed)
    alphabet = ["#", "a", " ", "\u00e9", "\u4e2d", "\U0001F600", "\n", "\r\n"]

    def some(most):
        return "".join(random.choice(alphabet) for _ in range(random.randrange(most)))

    def somewhere(text):
        lines = text.count("\n") + 1
        line = random.randrange(lines + 2)
        return {"line": line, "character": random.choice([0, random.randrange(20), random.randrange(8), 10 ** 6])}

    text = "a \u00e9\r\n#\U0001F600\n" * 3
    s.open(uri, text)
    version, bad = 1, 0
    s.diagnostics(uri, version)
    for step in range(300):
        changes = []
        for _ in range(random.choice([1, 1, 1, 2, 4])):
            if random.random() < 0.02 or len(text) > 600:
                text = some(60)
                changes.append({"text": "\ufeff" + text})
                continue
            a, b = somewhere(text), somewhere(text)
            if random.random() < 0.8:  # mostly small ones
                b = {"line": a["line"], "character": a["character"] + random.randrange(4)}
            i, j = index_of(text, a, encoding), index_of(text, b, encoding)
            i, j = min(i, j), max(i, j)
            new = some(6)
            text = text[:i] + new + text[j:]
            changes.append(ranged(a, b, new))
        version += 1
        s.change(uri, version, *changes)
        found = lexical(s.diagnostics(uri, version))
        if found != marks(text, encoding):
            bad = step + 1
            check(False, "%s, seed %d, step %d: %r: %s but %s" % (encoding, seed, step, text, found,
                                                                 marks(text, encoding)))
            break
    if not bad:
        # A '#' at the end of every line shows where each one ends.
        for line in range(text.count("\n") + 1):
            end = {"line": line, "character": 10 ** 6}
            i = index_of(text, end, encoding)
            text = text[:i] + "#" + text[i:]
            version += 1
            s.change(uri, version, ranged(end, end, "#"))
        found = lexical(s.diagnostics(uri, version))
        check(found == marks(text, encoding), "%s: line ends of %r: %s" % (encoding, text, found))
    s.stop()


def test_debounce(tmp):
    s = Server()
    s.initialize()
    uri = uri_of(os.path.join(tmp, "quick.cl"))
    s.open(uri, "")
    s.diagnostics(uri, 1)
    zero = {"line": 0, "character": 0}
    batch = b"".join(frame({"jsonrpc": "2.0", "method": "textDocument/didChange", "params": {
        "textDocument": {"uri": uri, "version": v}, "contentChanges": [ranged(zero, zero, "#")]}})
        for v in range(2, 42))
    before = len(s.published)
    s.write(batch)
    check(len(s.diagnostics(uri, 41)) == 40, "all changes applied")
    check(len(s.published) - before <= 3, "%d analyses for one write of 40 changes" % (len(s.published) - before))
    s.stop()


# ---- URIs and projects ------------------------------------------------------

def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(text)


def test_uris(tmp):
    s = Server()
    s.initialize()
    base = uri_of(tmp)
    opened = base + "/a%20dir/100%25%23.cl"
    s.open(opened, "a")
    check(s.diagnostics(opened, 1) is not None, "published with the client's URI")
    # The same file, written differently.
    other = base + "/a dir/./b/../%31%300%25%23.cl"
    s.change(other, 2, "#")
    check(len(s.diagnostics(opened, 2)) == 1, "another spelling")
    if WINDOWS:
        drive, rest = re.fullmatch(r"file:///([A-Za-z]):(.*)", opened).groups()
        for version, uri in ((3, "file:///%s%%3A%s" % (drive.lower(), rest)),
                             (4, "file:///%s:%s" % (drive.upper(), rest.upper().replace("%20", "%20")))):
            s.change(uri, version, "#" * version)
            check(len(s.diagnostics(opened, version)) == version, "drive letter and case: " + uri)
        # And the other way round: opened as VS Code writes it.
        theirs = "file:///%s%%3A%s/c%%20c.cl" % (drive.lower(), base.split(":", 2)[2])
        s.open(theirs, "#")
        check(len(s.diagnostics(theirs, 1)) == 1, "VS Code's URI")
        s.change(base + "/c%20c.cl", 2, "##")
        check(len(s.diagnostics(theirs, 2)) == 2, "answered with VS Code's URI")
    s.stop()


def test_config(tmp):
    """application.toml's diagnostics, which need no analysis."""
    root = os.path.join(tmp, "my shop")
    toml = os.path.join(root, "application.toml")
    write(toml, 'name = "shop"\nversion = 1\n')
    write(os.path.join(root, "src", "shop", "App.cl"), "module shop;\n")
    s = Server()
    s.initialize()
    app = uri_of(os.path.join(root, "src", "shop", "App.cl"))
    closed = uri_of(toml)  # as the server writes it: the same, percent-encoded
    s.open(app, "module shop;\n")
    found = s.diagnostics(closed)
    check(any(d["range"]["start"]["line"] == 1 and d["severity"] == 1 and "string" in d["message"] for d in found),
          "toml error on disk: %s" % found)

    mine = closed.replace("shop", "%73hop", 1)
    s.open(mine, 'name = "shop"\nwhat = "\U0001F600"\n', language="toml")
    found = s.diagnostics(mine, 1)
    check(s.shown[closed] == [], "the other spelling is cleared")
    check(any(d["range"]["start"] == {"line": 1, "character": 0} and d["severity"] == 2 for d in found),
          "warning in the open toml: %s" % found)
    s.change(mine, 2, 'name = "shop"\n')
    found = s.diagnostics(mine, 2)
    check(not [d for d in found if "what" in d["message"]], "cleared: %s" % found)
    s.change(mine, 3, 'name = "shop"\n[compiler]\nstd = "\U0001F600"\n')
    found = s.diagnostics(mine, 3)
    check(any(d["range"]["start"] == {"line": 2, "character": 6} and d["range"]["end"] == {"line": 2, "character": 10}
              for d in found), "UTF-16 range: %s" % found)
    s.close(mine)
    s.settle()
    found = s.shown.get(mine, []) + s.shown.get(closed, [])
    check(any("string" in d["message"] for d in found), "the disk's text again: %s" % s.shown)

    write(toml, 'name = "shop"\n')
    s.watched()
    s.settle()
    left = [d for uri in (mine, closed) for d in s.shown.get(uri, []) if "string" in d["message"]]
    check(not left, "watched files: %s" % s.shown)

    # A profile's file: on disk, open, and not saved yet.
    dev = os.path.join(root, "application-dev.toml")
    write(dev, 'port = "\n')
    s.watched()
    check([d["range"]["start"]["line"] for d in s.diagnostics(uri_of(dev))] == [0], "a profile's file: %s" % s.shown)
    s.open(uri_of(dev), "[server]\nport = 1\n", language="toml")
    s.settle()
    check(s.shown[uri_of(dev)] == [], "the open profile's file: %s" % s.shown)
    new = uri_of(os.path.join(root, "application-new.toml"))
    s.open(new, "[server]\nport = \n", language="toml")
    check([d["range"]["start"]["line"] for d in s.diagnostics(new, 1)] == [1], "a new profile's file: %s" % s.shown)

    # Tests are part of the project, and may use coil.test.
    test = uri_of(os.path.join(root, "test", "shop", "AppTest.cl"))
    s.open(test, "module shop;\n\nimport coil.test.Test;\n\nclass AppTest {\n    @Test\n    void a() { x(); }\n}\n")
    found = s.diagnostics(test, 1)
    check([d["range"]["start"]["line"] for d in found] == [6], "a test: %s" % found)
    s.close(app)
    s.settle()
    s.stop()


def test_membership(tmp):
    """A file gains and loses its project; only loose files get syntax errors
    of their own."""
    root = os.path.join(tmp, "later")
    path = os.path.join(root, "src", "a", "B.cl")
    write(path, "module a;\n")
    s = Server()
    s.initialize()
    uri = uri_of(path)
    s.open(uri, "#")
    check(len(s.diagnostics(uri, 1)) == 1, "loose")
    toml = os.path.join(root, "application.toml")
    write(toml, "version = 1\n")
    s.watched()
    check(s.diagnostics(uri_of(toml)), "the new project is noticed")
    os.remove(toml)
    s.watched()
    s.settle()
    check(s.shown[uri_of(toml)] == [], "its diagnostics are cleared: %s" % s.shown)
    check(len(s.shown[uri]) == 1, "loose again: %s" % s.shown)
    # A new file that is not on disk, in a new directory.
    write(toml, "version = 1\n")
    new = uri_of(os.path.join(root, "src", "new", "C.cl"))
    s.open(new, "module new;\n")
    s.settle()
    check(s.shown[uri_of(toml)], "a new file finds its project: %s" % s.shown)
    s.stop()


def test_requests_answer(tmp):
    """Requests are answered, whatever the analysis finds."""
    root = os.path.join(tmp, "answers")
    write(os.path.join(root, "application.toml"), "")
    path = os.path.join(root, "src", "a", "App.cl")
    text = "module a;\n\nclass App {\n}\n"
    write(path, text)
    s = Server()
    s.initialize()
    loose = uri_of(os.path.join(tmp, "loose.cl"))
    s.open(uri_of(path), text)
    s.open(loose, text)
    for uri in (uri_of(path), loose):
        at = {"textDocument": {"uri": uri}, "position": {"line": 9, "character": 9}}
        check(s.result("textDocument/hover", at) is None, "hover past the end")
        check(s.result("textDocument/definition", at) is None, "definition past the end")
        check(s.result("textDocument/signatureHelp", at) is None, "no signature")
        found = s.result("textDocument/completion", at)
        check(found is None if uri == loose else found["isIncomplete"] is False, str(found)[:200])
    s.stop()


# ---- Memory -----------------------------------------------------------------

def rss(process):
    with open("/proc/%d/status" % process.pid) as f:
        return int(re.search(r"VmRSS:\s+(\d+)", f.read())[1])


def test_memory(tmp):
    root = os.path.join(tmp, "memory")
    write(os.path.join(root, "application.toml"), 'what = "x"\n')
    members = "".join("    String field%d;\n" % i for i in range(100))
    text = "module a;\n\nclass App {\n%s}\n" % members
    for i in range(20):
        write(os.path.join(root, "src", "a", "C%d.cl" % i), text.replace("App", "C%d" % i))
    s = Server()
    s.initialize()
    uri = uri_of(os.path.join(root, "src", "a", "App.cl"))
    loose = uri_of(os.path.join(tmp, "big.cl"))
    s.open(uri, text)
    s.open(loose, text)
    with open("/proc/%d/maps" % s.process.pid) as f:
        sanitized = "libasan" in f.read()
    at = {"line": 3, "character": 4}
    end = {"line": 3, "character": 5}
    version = 1

    def edits(count):
        nonlocal version
        for i in range(count):
            version += 1
            where = uri if i % 2 else loose
            s.change(where, version, ranged(at, at, "#") if i % 4 < 2 else ranged(at, end, ""))
            if i % 2:
                for method in ("hover", "completion")[:1 + (i % 10 == 1)]:
                    s.result("textDocument/" + method, {"textDocument": {"uri": uri}, "position": at})
            else:
                s.diagnostics(where, version)

    edits(400)
    before = rss(s.process)
    edits(1000 if sanitized else 2000)
    after = rss(s.process)
    # The sanitizer's own memory settles slowly; its leak check does the work.
    check(after - before < (60000 if sanitized else 4000), "memory grew from %d to %d kB" % (before, after))
    s.stop()


# ---- With the analysis ------------------------------------------------------

APP = """entry shop.App;

import coil.Logger;

@Logger
public class App {

    void main() {
        User user = new User();
        user.setName("Ada");
        log.info(user.getName());
    }
}
"""

USER = """module shop;

public class User {

    private String name;

    /* \U0001F600 */ public String getName() {
        return this.name;
    }

    public void setName(String name) {
        this.name = name;
    }
}
"""


def at(uri, text, needle, after=0, skip=0):
    """The position `after` characters into the skip-th `needle`."""
    index = -1
    for _ in range(skip + 1):
        index = text.index(needle, index + 1)
    return {"textDocument": {"uri": uri}, "position": position(text, index + after)}


def test_full(tmp):
    root = os.path.join(tmp, "full")
    write(os.path.join(root, "application.toml"), 'name = "shop"\n')
    app_path = os.path.join(root, "src", "shop", "App.cl")
    user_path = os.path.join(root, "src", "shop", "User.cl")
    write(app_path, APP)
    write(user_path, USER.replace("return this.name;", "return 1;"))
    app, user = uri_of(app_path), uri_of(user_path)
    s = Server()
    s.initialize()
    s.open(app, APP)
    found = s.diagnostics(user)
    check(found and found[0]["range"]["start"]["line"] == 7, "type error in a file not open: %s" % found)
    s.open(user, USER)
    s.settle()
    check(s.shown[user] == [] and not s.shown.get(app), "fixed by the open text: %s" % s.shown)

    broken = APP.replace('user.setName("Ada");', "user.setName(1);")
    s.change(app, 2, broken)
    found = s.diagnostics(app, 2)
    check(found and found[0]["range"]["start"]["line"] == 9, "type error: %s" % found)
    s.change(app, 3, APP + "class {")
    check(s.diagnostics(app, 3), "syntax error")
    s.change(app, 4, APP)
    check(s.diagnostics(app, 4) == [], "all fixed")

    hover = s.result("textDocument/hover", at(app, APP, "getName", 2))
    check(hover and "```coil\n" in hover["contents"]["value"] and "getName()" in hover["contents"]["value"],
          "hover: %s" % hover)
    if hover:
        start = position(APP, APP.index("getName"))
        check(hover["range"] == {"start": start, "end": {"line": start["line"], "character": start["character"] + 7}},
              "hover range: %s" % hover)

    declared = position(USER, USER.index("getName"))
    wanted = {"uri": user, "range": {"start": declared, "end": {"line": declared["line"],
                                                               "character": declared["character"] + 7}}}
    found = s.result("textDocument/definition", at(app, APP, "getName", 2))
    check(found == wanted, "definition in an open file: %s" % found)
    s.close(user)
    write(user_path, USER)
    found = s.result("textDocument/definition", at(app, APP, "getName", 2))
    check(found == wanted, "definition in a closed file: %s" % found)

    dotted = APP.replace('log.info(user.getName());', "user.get")
    s.change(app, 5, dotted)
    where = at(app, dotted, "user.get", 8)
    found = s.result("textDocument/completion", where)
    items = {i["label"]: i for i in found["items"]}
    check("getName" in items and "setName" in items, "members: %s" % list(items))
    if "getName" in items:
        item = items["getName"]
        start = position(dotted, dotted.index("user.get") + 5)
        check(item["kind"] == 2 and item["filterText"] == "getName" and item["insertTextFormat"] == 2, str(item))
        check(item["textEdit"]["range"] == {"start": start, "end": where["position"]}, str(item))
        check(item["labelDetails"].get("description") == "String", str(item))
        check(re.fullmatch(r"\d{10}getName", item["sortText"]), str(item))

    half = APP.replace('user.setName("Ada");', "user.setName(")
    s.change(app, 6, half)
    found = s.result("textDocument/signatureHelp", at(app, half, "setName(", 8))
    check(found and "setName" in found["signatures"][0]["label"], "signature: %s" % found)
    if found:
        label = found["signatures"][0]["label"]
        start, end = found["signatures"][0]["parameters"][0]["label"]
        check(label[start:end] == "String name" and found["activeParameter"] == 0, "parameter: %s" % found)

    # A new file, not saved, is part of the project; its class is imported.
    other = uri_of(os.path.join(root, "src", "shop", "util", "Money.cl"))
    s.open(other, "module shop.util;\n\npublic class Money {\n}\n")
    typed = APP.replace('log.info(user.getName());', "Mon")
    s.change(app, 7, typed)
    found = s.result("textDocument/completion", at(app, typed, "Mon\n", 3))
    money = [i for i in found["items"] if i["label"] == "Money"]
    check(money and "import shop.util.Money;" in money[0]["additionalTextEdits"][0]["newText"],
          "import: %s" % money)
    s.stop()

    s = Server()
    s.initialize(snippets=False, details=False)
    s.open(app, dotted)
    found = s.result("textDocument/completion", at(app, dotted, "user.get", 8))
    plain = [i for i in found["items"] if i["label"] == "setName"]
    check(plain and plain[0]["insertTextFormat"] == 1 and "$" not in plain[0]["textEdit"]["newText"]
          and "labelDetails" not in plain[0] and "String" in plain[0]["detail"], "plain text: %s" % plain)
    s.stop()


def main():
    tmp = os.path.realpath(tempfile.mkdtemp(prefix="coil-lsp-"))
    tests = [(test_lifecycle,), (test_framing,), (test_malformed,),
             (test_positions, tmp, "utf-16"), (test_positions, tmp, "utf-8"),
             (test_edits, tmp, "utf-16", 1), (test_edits, tmp, "utf-16", 2), (test_edits, tmp, "utf-8", 3),
             (test_debounce, tmp), (test_uris, tmp), (test_config, tmp), (test_membership, tmp),
             (test_requests_answer, tmp), (test_full, tmp)]
    if LINUX:
        tests.append((test_memory, tmp))
    watchdog = threading.Timer(240, lambda: (print("failed: out of time"), sys.stdout.flush(), os._exit(1)))
    watchdog.daemon = True
    watchdog.start()
    for test, *args in tests:
        started = time.monotonic()
        try:
            test(*args)
        except Exception:
            FAILURES.append(test.__name__)
            print("failed: %s: %s" % (test.__name__, traceback.format_exc()[-3000:]))
        finally:
            for s in SERVERS:
                if s.process.poll() is None:
                    s.process.kill()
                    s.process.wait()
            SERVERS.clear()
        if os.environ.get("LSP_TIMES"):
            print("%s: %.1f s" % (test.__name__, time.monotonic() - started))
        sys.stdout.flush()
    shutil.rmtree(tmp, ignore_errors=True)
    print("%d failures" % len(FAILURES))
    sys.exit(1 if FAILURES else 0)


main()
