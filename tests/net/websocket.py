"""websocket.py <server binary>: coil.web.socket (tests/net/websocket).

A small RFC 6455 client of its own: framing, fragments and pings, every
protocol violation with its close code, close handshakes, order, concurrent
and slow sends, lost connections, shutdown, and (on Linux) 5,000 idle
connections. Nothing depends on timing: what happens on the server is read from
a session on /monitor, which hears how each other session ends.
"""
import base64
import hashlib
import os
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

LINUX = sys.platform.startswith("linux")
WINDOWS = sys.platform in ("win32", "cygwin", "msys")
TEXT, BINARY, CLOSE, PING, PONG = 1, 2, 8, 9, 10
SANITIZED = bool(os.environ.get("WEBSOCKET_SANITIZED"))


def fail(message, server=None):
    import traceback
    traceback.print_stack()
    print("failed:", message)
    if server:
        print("".join(server.log[-40:]))
    sys.stdout.flush()
    os._exit(1)


def check(condition, message):
    if not condition:
        fail(message, SERVER)


class Server:
    def __init__(self, binary, **env):
        self.log, self.port = [], 0
        self.process = subprocess.Popen([binary], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        env=dict(os.environ, SERVER_ADDRESS="127.0.0.1", **env))
        started = threading.Event()

        def follow():
            for raw in self.process.stdout:
                line = raw.decode(errors="replace")
                self.log.append(line)
                if "started on port " in line:
                    self.port = int(line.split("started on port ")[1].split()[0])
                    started.set()

        self.follower = threading.Thread(target=follow, daemon=True)
        self.follower.start()
        if not started.wait(60):
            fail("the server did not start", self)

    def stop(self):
        self.process.kill()
        self.process.wait()


def frame(opcode, payload=b"", fin=True, masked=True, rsv=0, form=None):
    """A frame; form: 7, 16 or 64 to choose how the length is written."""
    n = len(payload)
    out = bytearray([(0x80 if fin else 0) | rsv << 4 | opcode])
    form = form or (7 if n < 126 else 16 if n < 65536 else 64)
    bit = 0x80 if masked else 0
    if form == 7:
        out.append(bit | n)
    elif form == 16:
        out.append(bit | 126)
        out += struct.pack(">H", n)
    else:
        out.append(bit | 127)
        out += struct.pack(">Q", n)
    if masked:
        mask = os.urandom(4)
        out += mask
        if n:
            key = int.from_bytes((mask * (n // 4 + 1))[:n], "big")
            out += (int.from_bytes(payload, "big") ^ key).to_bytes(n, "big")
    else:
        out += payload
    return bytes(out)


def text(s):
    return frame(TEXT, s.encode())


def close_frame(code=None, reason=b""):
    return frame(CLOSE, b"" if code is None else struct.pack(">H", code) + reason)


class Client:
    def __init__(self, path, server=None, headers=(), receive_buffer=None, key=None, version="13",
                 method="GET", http="HTTP/1.1", upgrade="websocket", connection="Upgrade", glued=b"",
                 body=b""):
        server = server or SERVER
        self.s = socket.socket()
        if receive_buffer:  # before connecting, to keep the window small
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, receive_buffer)
        self.s.settimeout(60)
        self.s.connect(("127.0.0.1", server.port))
        self.key = key if key is not None else base64.b64encode(os.urandom(16)).decode()
        lines = [f"{method} {path} {http}", f"Host: localhost:{server.port}"]
        for name, value in (("Upgrade", upgrade), ("Connection", connection), ("Sec-WebSocket-Key", self.key),
                            ("Sec-WebSocket-Version", version)):
            if value:
                lines.append(f"{name}: {value}")
        lines += list(headers)
        if body:
            lines.append(f"Content-Length: {len(body)}")
        self.s.sendall("\r\n".join(lines + ["", ""]).encode() + body + glued)
        self.data = bytearray()
        while b"\r\n\r\n" not in self.data:
            self.more()
        head, _, rest = bytes(self.data).partition(b"\r\n\r\n")
        self.data = bytearray(rest)
        lines = head.decode().split("\r\n")
        self.status = int(lines[0].split()[1])
        self.headers = dict(line.split(": ", 1) for line in lines[1:])

    def more(self):
        got = self.s.recv(262144)
        if not got:
            raise EOFError
        self.data += got

    def send(self, data):
        self.s.sendall(data)

    def take(self, n):
        while len(self.data) < n:
            self.more()
        out = bytes(self.data[:n])
        del self.data[:n]
        return out

    def read(self):
        b0, b1 = self.take(2)
        check(not b1 & 0x80, "the server masked a frame")
        check(not b0 & 0x70, "the server set reserved bits")
        n = b1 & 0x7F
        if n == 126:
            n = struct.unpack(">H", self.take(2))[0]
        elif n == 127:
            n = struct.unpack(">Q", self.take(8))[0]
        return bool(b0 & 0x80), b0 & 0x0F, self.take(n)

    def read_text(self):
        fin, opcode, payload = self.read()
        check(fin and opcode == TEXT, f"expected text, got {opcode} {payload[:80]!r}")
        return payload.decode()

    def ask(self, message):
        self.send(text(message))
        return self.read_text()

    def read_close(self):
        """The server's close frame: (code, reason)."""
        fin, opcode, payload = self.read()
        check(fin and opcode == CLOSE, f"expected a close frame, got {opcode} {payload[:80]!r}")
        if not payload:
            return None, ""
        return struct.unpack(">H", payload[:2])[0], payload[2:].decode()

    def ended(self):
        """The server closes the connection; nothing comes before."""
        try:
            self.more()
        except (EOFError, ConnectionResetError):
            return True
        return False

    def drop(self, reset=False):
        if reset:
            self.s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("hh" if WINDOWS else "ii", 1, 0))
        self.s.close()


class Monitor:
    def __init__(self, server=None):
        self.c = Client("/monitor", server)
        check(self.c.status == 101, "no monitor")
        check(self.c.read_text() == "ready", "monitor not ready")
        self.seen = []

    def expect(self, prefix):
        """The first line not yet taken that starts so."""
        for i, line in enumerate(self.seen):
            if line.startswith(prefix):
                return self.seen.pop(i)
        while True:
            try:
                line = self.c.read_text()
            except (socket.timeout, EOFError):
                fail(f"the monitor never heard '{prefix}'; it has {self.seen[-10:]}", SERVER)
            if line.startswith(prefix):
                return line
            self.seen.append(line)

    def closes(self, tag):
        self.c.send(text(tag))
        while True:
            line = self.c.read_text()
            if line.startswith("count "):
                return int(line[6:])
            self.seen.append(line)


def handshakes():
    c = Client("/echo?tag=h1", key="dGhlIHNhbXBsZSBub25jZQ==")
    check(c.status == 101 and c.headers["Sec-WebSocket-Accept"] == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=",
          f"the handshake of RFC 6455: {c.status} {c.headers}")
    check(c.headers["Upgrade"].lower() == "websocket" and c.headers["Connection"].lower() == "upgrade",
          f"upgrade headers: {c.headers}")
    check(c.ask("hi") == "hi", "echo")
    c.drop()
    port = SERVER.port
    for what, status, kwargs in (
            ("an old version", 426, dict(version="8")),
            ("no version", 426, dict(version="")),
            ("no key", 400, dict(key="")),
            ("a short key", 400, dict(key="dGhlIHNhbXBsZQ==")),
            ("a key that is no base64", 400, dict(key="!" * 22 + "==")),
            ("no Upgrade", 400, dict(upgrade="")),
            ("another Upgrade", 400, dict(upgrade="h2c")),
            ("no Connection: upgrade", 400, dict(connection="keep-alive")),
            ("HTTP/1.0", 400, dict(http="HTTP/1.0")),
            ("HEAD", 405, dict(method="HEAD")),
            ("a body", 400, dict(body=b"xyz")),
            ("another origin", 403, dict(headers=["Origin: http://evil.example"])),
            ("an https origin", 403, dict(headers=[f"Origin: https://localhost:{port}"])),
            ("a null origin", 403, dict(headers=["Origin: null"])),
            ("a refusing interceptor", 401, dict(path="/echo?user=nobody"))):
        path = kwargs.pop("path", "/echo")
        c = Client(path, **kwargs)
        check(c.status == status, f"{what}: {c.status}, not {status}")
        if status == 426:
            check(c.headers.get("Sec-WebSocket-Version") == "13", f"{what}: {c.headers}")
        c.drop()
    for headers in ([f"Origin: http://localhost:{port}"], ["Connection: keep-alive, Upgrade"]):
        c = Client("/room/7?tag=h2", headers=headers, connection=None if "Conn" in headers[0] else "Upgrade",
                   upgrade="WebSocket")
        check(c.status == 101 and c.ask("in") == "in", f"{headers}: {c.status}")
        c.drop()
    check(Client("/room/7/8").status == 404, "a pattern of one segment")
    check(Client("/secure/echo").status == 401, "security: no user")
    auth = "Authorization: Basic " + base64.b64encode(b"ann:secret").decode()
    c = Client("/secure/echo?user=a%20b", headers=[auth, "X-Test: yes"])
    check(c.status == 101, f"security: {c.status}")
    info = c.ask("info")
    check(info == "/secure/echo?user=a%20b a b ann 127.0.0.1 yes null true", f"session: {info}")
    c.drop()


def messages():
    c = Client("/echo?tag=m")
    for message in ("", "a", "x" * 125, "y" * 126, "z" * 8192, "κόσμε €𐍈"):
        check(c.ask(message) == message, f"echo of {len(message)}")
    check(c.ask("length:κ") == str(len("length:κ".encode())), "getPayloadLength")
    check(c.ask("limit:200000") == "limit 200000", "limit")
    for n in (65535, 65536, 150000):
        check(c.ask("b" * n) == "b" * n, f"echo of {n}")

    # Fragments, with control frames between them.
    c.send(frame(TEXT, b"one ", fin=False) + frame(PING, b"p1") + frame(0, b"two ", fin=False))
    check(c.read() == (True, PONG, b"p1"), "a ping between fragments")
    c.send(frame(PONG, b"unasked"))
    check(c.read_text() == "pong unasked", "a pong")
    c.send(frame(0, b"", fin=False) + frame(PING) + frame(0, b"three"))
    check(c.read() == (True, PONG, b""), "an empty ping")
    check(c.read_text() == "one two three", "fragments")

    # UTF-8 cut at every byte, and one byte at a time.
    data = "aκ€𐍈z".encode()
    for i in range(len(data) + 1):
        c.send(frame(TEXT, data[:i], fin=False) + frame(0, data[i:]))
        check(c.read_text() == data.decode(), f"UTF-8 cut at {i}")
    c.send(frame(TEXT, data[:1], fin=False) + b"".join(frame(0, data[i:i + 1], fin=False) for i in range(1, len(data)))
           + frame(0))
    check(c.read_text() == data.decode(), "UTF-8 a byte at a time")

    # A frame that arrives a byte at a time.
    for b in text("slowly"):
        c.send(bytes([b]))
    check(c.read_text() == "slowly", "a frame in pieces")

    c.send(text("ping:abc"))
    check(c.read() == (True, PING, b"abc"), "a ping from the server")
    c.send(frame(PONG, b"abc"))
    check(c.read_text() == "pong abc", "the answer to it")

    # Order: many at once, more than may wait for the handler.
    c.send(b"".join(text(f"n{i}") for i in range(1000)))
    for i in range(1000):
        check(c.read_text() == f"n{i}", f"order at {i}")
    c.send(text("burst:1000"))
    for i in range(1000):
        check(c.read_text() == f"burst {i}", f"burst at {i}")

    # Four threads send at once: whole frames, each thread's in order.
    c.send(text("threads:100"))
    following = [0, 0, 0, 0]
    for _ in range(400):
        t, i, filler = c.read_text().split(" ")
        check(filler == t * 3000 and int(i) == following[int(t)], f"a message of thread {t} is garbled")
        following[int(t)] += 1
    c.send(text("later"))
    check(c.read_text() == "from the scheduler", "a send from the scheduler")
    check(c.read_close() == (1000, "scheduled"), "a close from the scheduler")
    c.send(close_frame(1000))
    check(c.ended(), "the connection ends")

    g = Client("/echo?tag=greeted", glued=text("early") + frame(PING, b"g") + text("too"))
    frames = [g.read() for _ in range(4)]
    check(sorted(f[2] for f in frames) == sorted([b"hello", b"g", b"early", b"too"])
          and [f[2] for f in frames if f[1] == TEXT] == [b"hello", b"early", b"too"],
          f"frames glued to the handshake: {frames}")
    g.drop()


def violations():
    monitor = Monitor()
    big = b"x" * 8193
    cases = [
        ("reserved bit", frame(TEXT, b"a", rsv=4), 1002),
        ("opcode 3", frame(3, b"a"), 1002),
        ("opcode 11", frame(11, b""), 1002),
        ("no mask", frame(TEXT, b"a", masked=False), 1002),
        ("a fragmented ping", frame(PING, b"a", fin=False), 1002),
        ("a long ping", frame(PING, b"a" * 126), 1002),
        ("a long close", frame(CLOSE, struct.pack(">H", 1000) + b"a" * 124), 1002),
        ("continuation first", frame(0, b"a"), 1002),
        ("a message inside another", frame(TEXT, b"a", fin=False) + frame(TEXT, b"b"), 1002),
        ("16 bits for a short length", frame(TEXT, b"a" * 125, form=16), 1002),
        ("64 bits for a short length", frame(TEXT, b"a" * 65535, form=64)[:14], 1002),
        ("the high bit of a length", b"\x81\xff" + struct.pack(">Q", 1 << 63), 1002),
        ("too big", frame(TEXT, big), 1009),
        ("too big, by its header", b"\x81\xff" + struct.pack(">Q", 1 << 40), 1009),
        ("too big in fragments", frame(TEXT, big[:5000], fin=False) + frame(0, big[5000:]), 1009),
        ("a bare continuation byte", frame(TEXT, b"\x80"), 1007),
        ("an overlong form", frame(TEXT, b"\xc0\xaf"), 1007),
        ("an overlong form of three", frame(TEXT, b"\xe0\x80\xaf"), 1007),
        ("a surrogate", frame(TEXT, b"\xed\xa0\x80"), 1007),
        ("past the last code point", frame(TEXT, b"\xf4\x90\x80\x80"), 1007),
        ("a byte that is never UTF-8", frame(TEXT, b"\xff"), 1007),
        ("a sequence cut off", frame(TEXT, b"\xe2\x82"), 1007),
        ("a bad byte in a later fragment", frame(TEXT, b"\xe2", fin=False) + frame(0, b"A"), 1007),
        ("a close of one byte", frame(CLOSE, b"\x03"), 1002),
        ("close code 999", close_frame(999), 1002),
        ("close code 1004", close_frame(1004), 1002),
        ("close code 1005", close_frame(1005), 1002),
        ("close code 1006", close_frame(1006), 1002),
        ("close code 1015", close_frame(1015), 1002),
        ("close code 2999", close_frame(2999), 1002),
        ("close code 5000", close_frame(5000), 1002),
        ("a close reason that is no UTF-8", close_frame(1000, b"\xff"), 1007),
        ("a binary message", frame(BINARY, b"\x00\xff"), 1003),
        ("a fragmented binary message", frame(BINARY, b"a", fin=False) + frame(0, b"b"), 1003),
    ]
    for i, (what, data, code) in enumerate(cases):
        tag = f"v{i}"
        c = Client(f"/echo?tag={tag}")
        c.send(text("before") + data)
        check(c.read_text() == "before", f"{what}: the message before it is answered first")
        got, reason = c.read_close()
        check(got == code, f"{what}: close code {got} ({reason}), not {code}")
        check(len(reason.encode()) <= 123, f"{what}: reason too long")
        if code != 1003:
            check(monitor.expect(f"error {tag} ").startswith(f"error {tag} IOException"), f"{what}: no IOException")
        line = monitor.expect(f"closed {tag} ")
        check(line.startswith(f"closed {tag} {code} "), f"{what}: {line}")
        c.drop()
    for i in range(len(cases)):
        check(monitor.closes(f"v{i}") == 1, f"v{i}: afterConnectionClosed not exactly once")


def closing():
    monitor = Monitor()
    # From the client, with what it sent before answered first.
    c = Client("/echo?tag=c1")
    c.send(text("a") + text("b") + close_frame(3001, b"bye") + text("ignored"))
    check(c.read_text() == "a" and c.read_text() == "b", "messages before a close")
    check(c.read_close() == (3001, ""), "the close is answered with its code")
    check(c.ended(), "and the connection ends")
    check(monitor.expect("closed c1 ") == "closed c1 3001 bye", "status of c1")

    c = Client("/echo?tag=c2")
    c.send(close_frame())
    check(c.read_close() == (None, ""), "an empty close")
    check(monitor.expect("closed c2 ") == "closed c2 1005 null", "status of c2")

    # From the server.
    c = Client("/echo?tag=c3")
    c.send(text("close:4001"))
    check(c.read_close() == (4001, "as asked"), "close(CloseStatus)")
    check(monitor.expect("open after close: ") == "open after close: false", "isOpen()")
    check(monitor.expect("refused: ") == "refused: Message will not be sent because the WebSocket session has been closed",
          "a send after close()")
    check(monitor.expect("closed c3 ") == "closed c3 4001 as asked", "status of c3, before the client replies")
    c.send(text("late") + frame(PING) + close_frame(4001))
    check(c.ended(), "the server closes once the client replies")

    for tag, message in (("c4", "throw"), ("throws-early", None)):
        c = Client(f"/echo?tag={tag}")
        if message:
            c.send(text(message))
        check(c.read_close()[0] == 1011, f"{tag}: an exception closes with 1011")
        check(monitor.expect(f"closed {tag} ").startswith(f"closed {tag} 1011"), f"status of {tag}")
        c.drop()

    # Lost connections: 1006, once.
    lost = []
    for i in range(20):
        c = Client(f"/echo?tag=lost{i}")
        if i % 3 == 1:
            c.send(text("x" * 100)[:20])  # half a frame
        if i % 3 == 2:
            check(c.ask("x") == "x", "echo")
        c.drop(reset=i % 2 == 0)
        lost.append(f"lost{i}")
    for tag in lost:
        line = monitor.expect(f"error {tag} ")
        check(line.startswith(f"error {tag} IOException"), f"{tag}: {line}")
        check(monitor.expect(f"closed {tag} ") == f"closed {tag} 1006 null", f"{tag}: not 1006")
    for tag in ["c1", "c2", "c3", "c4", "throws-early"] + lost:
        check(monitor.closes(tag) == 1, f"{tag}: afterConnectionClosed not exactly once")


def slow_clients():
    monitor = Monitor()
    c = Client("/echo?tag=term", receive_buffer=4096)
    c.send(text("terminate:4000"))
    check(monitor.expect("flooded ") == "flooded limit exceeded, buffer within limit true", "TERMINATE")
    check(monitor.expect("closed term ") == "closed term 4500 null", "SESSION_NOT_RELIABLE")
    other = Client("/echo?tag=other")
    check(other.ask("still here") == "still here", "others are served meanwhile")
    other.drop()
    c.drop()

    c = Client("/echo?tag=drop", receive_buffer=4096)
    c.send(text("drop:4000"))
    check(monitor.expect("flooded ") == "flooded sent all, buffer within limit true", "DROP")
    numbers = []
    while True:
        message = c.read_text()
        if message == "last":
            break
        numbers.append(int(message.split(" ", 1)[0]))
    check(numbers == sorted(set(numbers)) and len(numbers) < 4000, f"DROP: {len(numbers)} of 4000 came")
    check(c.ask("after") == "after", "DROP keeps the session")
    c.drop()
    monitor.expect("closed drop ")
    check(monitor.closes("term") == 1 and monitor.closes("drop") == 1, "once")


def waits():
    """What takes as long as the server's own limits, beside the other tests."""
    monitor = Monitor()
    # A plain session blocks its sender until the client reads, for 20 seconds.
    stuck = Client("/echo?tag=stuck", receive_buffer=4096)
    stuck.send(text("stuck"))
    # A client that never answers a close frame is dropped after 30 seconds.
    mute = Client("/echo?tag=mute")
    mute.send(text("close:1000"))
    check(mute.read_close()[0] == 1000, "close")
    check(monitor.expect("stuck stuck ") == "stuck stuck gave up", "a plain send gives up")
    check(monitor.expect("closed stuck ") == "closed stuck 1006 null", "and the session ends")
    mute.s.settimeout(60)
    check(mute.ended(), "a close handshake times out")
    check(monitor.closes("stuck") == 1 and monitor.closes("mute") == 1, "once")
    stuck.drop()


def settings(binary):
    server = Server(binary, SERVER_SERVLET_CONTEXTPARAMETERS_ORG_APACHE_TOMCAT_WEBSOCKET_TEXTBUFFERSIZE="100")
    c = Client("/echo", server)
    check(c.ask("x" * 100) == "x" * 100, "the configured limit")
    c.send(text("x" * 101))
    check(c.read_close()[0] == 1009, "past the configured limit")
    server.stop()


def shutdown(binary):
    server = Server(binary)
    monitor = Monitor(server)
    clients = [Client(f"/echo?tag=s{i}", server) for i in range(5)]
    silent = Client("/echo?tag=silent", server)  # never answers the close
    server.process.send_signal(signal.SIGTERM)
    for c in clients:
        check(c.read_close() == (1001, ""), "going away")
        c.send(close_frame(1001))
    check(silent.read_close() == (1001, ""), "going away")
    check(monitor.c.read_close() is not None, "the monitor")
    for c in clients:
        check(c.ended(), "closed at shutdown")
    check(server.process.wait(20) == 143, f"exit code {server.process.returncode}")
    server.follower.join(5)
    check(any("Graceful shutdown complete" in line for line in server.log), "not graceful: " + "".join(server.log[-20:]))


def status_of(pid, field):
    with open(f"/proc/{pid}/status") as f:
        for line in f:
            if line.startswith(field + ":"):
                return int(line.split()[1])
    return 0


def cpu_seconds(pid):
    with open(f"/proc/{pid}/stat") as f:
        fields = f.read().rsplit(")", 1)[1].split()
    return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


def many(binary, count=5000):
    import resource
    soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
    if hard != resource.RLIM_INFINITY and hard < count + 200:
        print(f"SKIP: {count} connections need ulimit -n {count + 200}; it is {hard}")
        return
    resource.setrlimit(resource.RLIMIT_NOFILE, (max(soft, count + 200), hard))
    server = Server(binary)  # which inherits the limit

    def traffic(c, rounds=2000):
        start, cpu = time.time(), cpu_seconds(server.process.pid)
        for i in range(rounds):
            check(c.ask(f"t{i}") == f"t{i}", "echo among idle connections")
        return (time.time() - start) / rounds, (cpu_seconds(server.process.pid) - cpu) / rounds

    active = Client("/echo", server)
    active.ask("warm")
    before = status_of(server.process.pid, "VmRSS")
    alone = traffic(active)
    idle = [Client("/echo", server) for _ in range(count)]
    for c in idle[::500]:
        check(c.ask("hi") == "hi", "an idle connection answers")
    among = traffic(active)
    used = status_of(server.process.pid, "VmRSS") - before
    threads = status_of(server.process.pid, "Threads")
    print(f"{count} idle connections: {used / 1024:.1f} MB ({used * 1024 // count} bytes each), {threads} threads; "
          f"a round trip {alone[0] * 1e6:.0f} us alone, {among[0] * 1e6:.0f} us among them "
          f"(server CPU {alone[1] * 1e6:.0f} and {among[1] * 1e6:.0f} us)")
    check(threads < 50, f"{threads} threads")
    if not SANITIZED:
        check(used < count * 20, f"{used} KB for {count} idle connections")
    server.process.send_signal(signal.SIGTERM)
    for c in idle:
        check(c.read_close() == (1001, ""), "going away")
        c.drop()
    check(server.process.wait(30) == 143, f"exit code {server.process.returncode}")


binary = os.path.abspath(sys.argv[1])
SERVER = Server(binary)
failures = []


def background():
    try:
        waits()
    except BaseException as e:
        failures.append(e)


waiting = threading.Thread(target=background)
waiting.start()
handshakes()
messages()
violations()
closing()
slow_clients()
settings(binary)
if not WINDOWS:
    shutdown(binary)
if LINUX:
    many(binary)
waiting.join()
check(not failures, f"{failures}")
SERVER.stop()
# Nothing but what the tests meant to fail.
for line in SERVER.log:
    check("ThreadSanitizer" not in line and "AddressSanitizer" not in line, "".join(SERVER.log))
print("websocket: ok")
