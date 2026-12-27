"""files.py <server binary>: file responses and streamed bodies under load.

The server (tests/net/files) has two worker threads. Downloads must not hold
them, and a client that goes away must free the one that streams to it.
"""
import os
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

BIG = 20 * 1024 * 1024
HUGE = 5 * 1024 * 1024 * 1024
log = []
port = 0


def fail(message):
    print("failed:", message)
    print("".join(log[-30:]))
    sys.exit(1)


def connect(receive_buffer=None):
    s = socket.socket()
    if receive_buffer:  # before connecting, to keep the window small
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, receive_buffer)
    s.settimeout(30)
    s.connect(("127.0.0.1", port))
    return s


def request(path, *headers, method="GET"):
    lines = [f"{method} {path} HTTP/1.1", "Host: localhost", *headers, "", ""]
    return "\r\n".join(lines).encode()


class Reader:
    """Responses with a Content-Length, one after another."""

    def __init__(self, s):
        self.s, self.data = s, b""

    def head(self):
        while b"\r\n\r\n" not in self.data:
            got = self.s.recv(65536)
            if not got:
                fail("connection closed before the headers ended")
            self.data += got
        head, self.data = self.data.split(b"\r\n\r\n", 1)
        lines = head.decode().split("\r\n")
        return lines[0], dict(line.split(": ", 1) for line in lines[1:])

    def body(self, length):
        parts, have = [self.data], len(self.data)
        while have < length:
            got = self.s.recv(262144)
            if not got:
                break
            parts.append(got)
            have += len(got)
        all_of_it = b"".join(parts)
        self.data = all_of_it[length:]
        return all_of_it[:length]

    def response(self):
        status, headers = self.head()
        return status, headers, self.body(int(headers.get("Content-Length", 0)))


def get(path, *headers, timeout=10):
    s = connect()
    s.settimeout(timeout)
    s.sendall(request(path, "Connection: close", *headers))
    out = Reader(s).response()
    s.close()
    return out


def ping():
    started = time.time()
    status, _, body = get("/ping", timeout=5)
    if body != b"pong":
        fail(f"ping: {status} {body!r}")
    return time.time() - started


def slow_downloads(content):
    """20 clients that hardly read, and two threads: others are still answered."""
    clients = []
    for _ in range(20):
        s = connect(receive_buffer=4096)
        s.sendall(request("/big", "Connection: close"))
        clients.append(Reader(s))
    for reader in clients:
        status, headers = reader.head()
        if status != "HTTP/1.1 200 OK" or headers["Content-Length"] != str(BIG):
            fail(f"download: {status} {headers}")
    for _ in range(20):  # a trickle
        for reader in clients[:3]:
            reader.data += reader.s.recv(100)
        time.sleep(0.05)
    for _ in range(5):
        ping()
    wrong = []

    def finish(reader):
        if reader.body(BIG) != content or reader.s.recv(1):
            wrong.append(reader)

    threads = [threading.Thread(target=finish, args=(r,)) for r in clients]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    if wrong:
        fail(f"{len(wrong)} of 20 downloads differ from the file")


def pipelined(content):
    """Answers stay in order, and the connection stays after a file."""
    s = connect()
    s.sendall(request("/big") + request("/ping") + request("/big", "Range: bytes=1000-1999999") + request("/ping"))
    reader = Reader(s)
    expected = [("200", content), ("200", b"pong"), ("206", content[1000:2000000]), ("200", b"pong")]
    for i, (code, body) in enumerate(expected):
        status, _, got = reader.response()
        if status.split()[1] != code or got != body:
            fail(f"pipelined response {i}: {status}, {len(got)} bytes")
    s.sendall(request("/ping", "Connection: close"))
    if reader.response()[2] != b"pong":
        fail("no answer on the connection after pipelined files")
    s.close()


def beyond_4gb():
    status, headers, body = get("/huge", f"Range: bytes={HUGE - 3}-")
    if headers.get("Content-Range") != f"bytes {HUGE - 3}-{HUGE - 1}/{HUGE}" or body != b"end":
        fail(f"range at 5 GB: {status} {headers} {body!r}")
    s = connect()
    s.sendall(request("/huge", method="HEAD"))
    _, headers = Reader(s).head()
    s.close()
    if headers["Content-Length"] != str(HUGE):
        fail(f"length of a 5 GB file: {headers}")


def shrinking(path):
    """A file that loses its end closes the connection, short of its length."""
    with open(path, "wb") as f:
        f.truncate(64 * 1024 * 1024)
    s = connect(receive_buffer=4096)
    s.sendall(request("/shrink"))
    reader = Reader(s)
    reader.head()
    os.truncate(path, 1024)
    got = len(reader.body(64 * 1024 * 1024))
    if got >= 64 * 1024 * 1024:
        fail("a shrunk file was sent in full")
    s.close()
    ping()


def disconnects():
    """Endless bodies: writes fail when the client goes, which frees the thread."""
    for _ in range(3):
        streams = [connect(), connect()]  # both threads
        for s in streams:
            s.sendall(request("/endless"))
            if not s.recv(20000):
                fail("an endless stream sent nothing")
        for s in streams:
            s.close()
        ping()
    deadline = time.time() + 5
    while sum("stream ended: Broken pipe" in line for line in log) < 6:
        if time.time() > deadline:
            fail("a stream's write did not throw")
        time.sleep(0.05)
    if any(" ERROR " in line for line in log):
        fail("a client going away was logged as an error")


def shutdown(server, content):
    """A graceful stop waits for the transfers."""
    s = connect(receive_buffer=4096)
    s.sendall(request("/big"))
    reader = Reader(s)
    reader.head()
    server.send_signal(signal.SIGTERM)
    time.sleep(0.5)
    if reader.body(BIG) != content:
        fail("the stop cut a download short")
    s.close()
    server.wait(timeout=20)
    time.sleep(0.2)
    if not any("Graceful shutdown complete" in line for line in log):
        fail("no graceful shutdown")


def main():
    global port
    binary = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory() as directory:
        content = os.urandom(1 << 20) * 19 + os.urandom(1 << 20)
        with open(os.path.join(directory, "big.bin"), "wb") as f:
            f.write(content)
        with open(os.path.join(directory, "huge.bin"), "wb") as f:  # sparse, where that works
            if os.name != "nt":
                f.seek(HUGE - 3)
                f.write(b"end")
        server = subprocess.Popen([binary], cwd=directory, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  env=dict(os.environ, SERVER_ADDRESS="127.0.0.1"))
        started = threading.Event()

        def follow():
            global port
            for raw in server.stdout:
                line = raw.decode(errors="replace")
                log.append(line)
                if "started on port " in line:
                    port = int(line.split("started on port ")[1].split()[0])
                    started.set()

        threading.Thread(target=follow, daemon=True).start()
        try:
            if not started.wait(30):
                fail("the server did not start")
            slow_downloads(content)
            pipelined(content)
            disconnects()
            if os.name != "nt":  # Windows: no sparse files, no truncating an open file, no SIGTERM
                beyond_4gb()
                shrinking(os.path.join(directory, "shrink.bin"))
                shutdown(server, content)
        finally:
            server.kill()
            server.wait()
    print("ok")


main()
