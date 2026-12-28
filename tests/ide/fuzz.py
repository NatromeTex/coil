#!/usr/bin/env python3
"""Throws broken code at the editor's queries (coil ide batch).

    python3 tests/ide/fuzz.py [--coil bin/coil] [--seconds 30] [--seed 1]

Takes the projects of examples/, tests/run/, tests/sema/ and tests/test/, breaks one file at a random
place (cut off, tokens deleted, characters inserted) and runs every query
there. A crash, a hang, or a sanitizer report (build with `make DEBUG=1`,
leaks count) fails; the input that did it is left in a file.
"""
import argparse
import os
import pathlib
import queue
import random
import re
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
OPS = ["check", "complete", "hover", "definition", "signature"]
TOKEN = re.compile(rb'"(?:\\.|[^"\\\n])*"?|\w+|->|::|[^\w\s]')
BITS = [b".", b"(", b")", b"{", b"}", b"[", b"]", b"<", b">", b";", b",", b'"', b"'", b"@", b"=", b" new ",
        b" class ", b" case ", b" -> ", b"::", b"/*", b"//", b" extends ", b"this.", b"super", b"import ",
        b" switch (", b" var ", b"List<", b"?", b":", b"...", b"\n", b"\r\n", b"x", b"1", b"\x00", b"\xc3", b"@Column(",
        b"@Table(indexes = @Index(", b"new ", b".super.", b" void ", b"module ", b"entry ", b"record R(", b".class",
        b" @Test ", b" @MockBean ", b"@CoilBootTest(", b"@Profile(", b"Mockito.mock("]


def projects():
    found = []
    for base in ("examples", "tests/run", "tests/sema/errors", "tests/test"):
        for d in sorted((ROOT / base).iterdir()):
            src = d / "src"
            if not src.is_dir():
                continue
            files = [(p.relative_to(src).as_posix(), p.read_bytes()) for p in sorted(src.rglob("*.cl"))]
            files += [("test:" + p.relative_to(d / "test").as_posix(), p.read_bytes()) for p in sorted((d / "test").rglob("*.cl"))]
            if files and sum(len(t) for _, t in files) < 60000:
                found.append(files)
    return found


def mutate(rng, text):
    """The broken text and the offset to ask at."""
    tokens = [m.span() for m in TOKEN.finditer(text)]
    at = rng.randrange(len(text) + 1)
    if tokens and rng.random() < 0.8:
        span = rng.choice(tokens)
        at = span[rng.random() < 0.7]
    kind = rng.randrange(6)
    if kind == 0:  # cut off
        return text[:at], at
    if kind == 1:  # delete a few tokens
        later = [s for s in tokens if s[0] >= at][: rng.randint(1, 4)]
        end = later[-1][1] if later else at
        return text[:at] + text[end:], at
    if kind == 2:  # insert characters
        add = b"".join(rng.choice(BITS) for _ in range(rng.randint(1, 4)))
        return text[:at] + add + text[at:], at + rng.randint(0, len(add))
    if kind == 3:  # a dot being typed
        return text[:at] + b"." + text[at:], at + 1
    if kind == 4:  # the rest of the line is not written yet
        end = text.find(b"\n", at)
        return text[:at] + (text[end:] if end >= 0 else b""), at
    return text, at  # as it is


def encode(op, files, target, offset):
    out = [b"case %s %d %d %d\n" % (op.encode(), len(files), target, offset)]
    for name, text in files:
        out.append(b"file %s %d\n" % (name.encode(), len(text)))
        out.append(text)
    return b"".join(out)


class Server:
    def __init__(self, coil):
        self.errors = tempfile.TemporaryFile()
        env = dict(os.environ)
        env.setdefault("ASAN_OPTIONS", "detect_leaks=1")
        env.setdefault("UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1")
        self.proc = subprocess.Popen([coil, "ide", "batch"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=self.errors, env=env)
        self.done = queue.Queue()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.proc.stdout:
            if line.startswith(b"== done "):
                self.done.put(True)
        self.done.put(False)

    def ask(self, data, timeout):
        """None, or what went wrong."""
        try:
            self.proc.stdin.write(data)
            self.proc.stdin.flush()
            if self.done.get(timeout=timeout):
                return None
        except queue.Empty:
            self.proc.kill()
            return "hang"
        except OSError:
            pass
        self.proc.wait()
        return "exit %s" % self.proc.returncode

    def close(self):
        """None, or what was reported at the end."""
        try:
            self.proc.stdin.close()
        except OSError:
            pass
        code = self.proc.wait(timeout=120)
        return None if code == 0 else "exit %s at the end (leaks?)" % code

    def report(self):
        self.errors.seek(0)
        return self.errors.read().decode("utf-8", "replace")[:6000]


def main():
    args = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    args.add_argument("--coil", default=str(ROOT / "bin" / "coil"))
    args.add_argument("--seconds", type=float, default=30)
    args.add_argument("--seed", type=int, default=1)
    opt = args.parse_args()
    rng = random.Random(opt.seed)
    inputs = projects()
    start = time.time()
    cases = 0
    slowest = 0.0
    server = Server(opt.coil)
    since_restart = 0

    def failed(why, data):
        path = pathlib.Path(tempfile.gettempdir()) / "coil-ide-fuzz-case"
        path.write_bytes(data)
        print("FAIL after %d cases (seed %d): %s" % (cases, opt.seed, why))
        print(server.report())
        print("input: %s (coil ide batch < it)" % path)
        return 1

    batch = []
    while time.time() - start < opt.seconds:
        files = list(rng.choice(inputs))
        target = rng.randrange(len(files))
        text, offset = mutate(rng, files[target][1])
        files[target] = (files[target][0], text)
        if rng.random() < 0.02:
            files = [files[target]]
            target = 0
        for op in OPS:
            data = encode(op, files, target, offset)
            batch.append(data)
            before = time.time()
            why = server.ask(data, 60)
            slowest = max(slowest, time.time() - before)
            if why:
                return failed("%s during %s" % (why, op), data)
            cases += 1
            since_restart += 1
        if since_restart >= 500:  # so that a leak is found near its cause
            why = server.close()
            if why:
                return failed(why, b"".join(batch))
            server = Server(opt.coil)
            since_restart = 0
            batch = []
    why = server.close()
    if why:
        return failed(why, b"".join(batch))
    print("ok: %d queries, slowest %.2f s" % (cases, slowest))
    return 0


if __name__ == "__main__":
    sys.exit(main())
