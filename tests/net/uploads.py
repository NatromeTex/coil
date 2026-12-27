"""uploads.py <server binary>: multipart uploads (tests/net/uploads).

Filters before the body, the limits, temporary files that don't stay, bounded
memory and connections that stay usable. The server has four worker threads,
so two of them may read bodies at a time.
"""
import base64
import hashlib
import os
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

LINUX = sys.platform.startswith("linux")
MB = 1024 * 1024
ANN = "Authorization: Basic " + base64.b64encode(b"ann:secret").decode()


def fail(message, server=None):
    print("failed:", message)
    if server:
        print("".join(server.log[-30:]))
    sys.exit(1)


class Server:
    def __init__(self, binary, directory, **env):
        self.directory, self.log, self.port = directory, [], 0
        for name in ("tmp", "saved"):
            os.makedirs(os.path.join(directory, name), exist_ok=True)
        self.process = subprocess.Popen([binary], cwd=directory, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        env=dict(os.environ, SERVER_ADDRESS="127.0.0.1", **env))
        started = threading.Event()

        def follow():
            for raw in self.process.stdout:
                line = raw.decode(errors="replace")
                self.log.append(line)
                if "started on port " in line:
                    self.port = int(line.split("started on port ")[1].split()[0])
                    started.set()

        threading.Thread(target=follow, daemon=True).start()
        if not started.wait(30):
            fail("the server did not start", self)

    def connect(self):
        s = socket.socket()
        s.settimeout(30)
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        s.connect(("127.0.0.1", self.port))
        return s

    def open_temporaries(self):
        """The files in tmp/ that the server has open (Linux), with or without a name."""
        if not LINUX:
            return []
        found, fds = [], f"/proc/{self.process.pid}/fd"
        under = os.path.realpath(os.path.join(self.directory, "tmp")) + "/"
        for fd in os.listdir(fds):
            try:
                target = os.readlink(os.path.join(fds, fd))
            except OSError:
                continue
            if target.startswith(under):
                found.append(target)
        return found

    def clean(self, when):
        """No temporary file stays: waits, as a request ends after its response."""
        deadline = time.time() + 15
        while os.listdir(os.path.join(self.directory, "tmp")) or self.open_temporaries():
            if time.time() > deadline:
                fail(f"temporary files left after {when}: {os.listdir(os.path.join(self.directory, 'tmp'))} "
                     f"{self.open_temporaries()}", self)
            time.sleep(0.02)

    def saved(self, name):
        with open(os.path.join(self.directory, "saved", name), "rb") as f:
            return f.read()

    def stop(self):
        self.process.kill()
        self.process.wait()


class Reader:
    """Responses with a Content-Length, one after another."""

    def __init__(self, s):
        self.s, self.data = s, b""

    def more(self):
        got = self.s.recv(65536)
        self.data += got
        return got

    def response(self):
        while b"\r\n\r\n" not in self.data:
            if not self.more():
                fail(f"connection closed before a response: {self.data!r}")
        head, self.data = self.data.split(b"\r\n\r\n", 1)
        lines = head.decode().split("\r\n")
        headers = dict(line.split(": ", 1) for line in lines[1:])
        length = int(headers.get("Content-Length", 0))
        while len(self.data) < length:
            if not self.more():
                fail("connection closed within a response")
        body, self.data = self.data[:length], self.data[length:]
        return int(lines[0].split()[1]), headers, body.decode(errors="replace")

    def closed(self):
        """The server ends the connection: nothing else comes."""
        try:
            return not self.data and not self.s.recv(1)
        except ConnectionResetError:
            return True


def head(path, *headers, method="POST"):
    return "\r\n".join([f"{method} {path} HTTP/1.1", "Host: localhost", *headers, "", ""]).encode()


def part(name, content, filename=None, type=None, boundary="XyZ", disposition=None):
    lines = [f"--{boundary}", disposition or f'Content-Disposition: form-data; name="{name}"'
             + (f'; filename="{filename}"' if filename is not None else "")]
    if type:
        lines.append(f"Content-Type: {type}")
    return "\r\n".join(lines).encode() + b"\r\n\r\n" + content + b"\r\n"


def form(*parts, boundary="XyZ"):
    return b"".join(parts) + f"--{boundary}--\r\n".encode()


def request(path, body, *headers, boundary="XyZ"):
    return head(path, f"Content-Type: multipart/form-data; boundary={boundary}", f"Content-Length: {len(body)}",
                *headers) + body


def chunks(*pieces, trailer=b""):
    return b"".join(b"%x;ext=1\r\n%s\r\n" % (len(p), p) for p in pieces if p) + b"0\r\n" + trailer + b"\r\n"


def chunked_head(path, *headers):
    return head(path, "Content-Type: multipart/form-data; boundary=XyZ", "Transfer-Encoding: chunked", *headers)


def send(server, data):
    """One request on its own connection, sent while the answer is awaited."""
    s = server.connect()

    def push():
        try:
            s.sendall(data)
        except OSError:
            pass  # the server has seen enough

    t = threading.Thread(target=push, daemon=True)
    t.start()
    status, headers, body = Reader(s).response()
    t.join(30)
    s.close()
    return status, headers, body


def expect(server, data, status, text=None):
    got, _, body = send(server, data)
    if got != status or (text is not None and text not in body):
        fail(f"expected {status} {text!r}, got {got} {body[:400]!r} for {data[:200]!r}", server)
    return body


def uploaded(server, response, content, filename):
    status, _, body = response
    fields = body.split("|")
    if status != 200 or fields[0] != filename or fields[1] != str(len(content)):
        fail(f"upload of {filename}: {status} {body[:300]}", server)
    if server.saved(fields[2]) != content:
        fail(f"upload of {filename}: the saved file differs", server)
    return fields


def keep_alive(server):
    content = os.urandom(200000)
    body = form(part("note", b"hello"), part("file", content, "a.bin", "application/octet-stream"))
    s = server.connect()
    reader = Reader(s)
    s.sendall(request("/upload", body) + head("/ping", method="GET"))  # pipelined
    if uploaded(server, reader.response(), content, "a.bin")[3] != "hello":
        fail("the form field is wrong", server)
    if reader.response()[2] != "pong":
        fail("no answer after an upload", server)
    for _ in range(3):
        s.sendall(request("/upload", body))
        uploaded(server, reader.response(), content, "a.bin")
    # Rejected, but small enough to drop: the connection stays.
    s.sendall(request("/private/upload", body) + request("/nope", body) + head("/ping", method="GET"))
    for code in (401, 404):
        status = reader.response()[0]
        if status != code:
            fail(f"expected {code}, got {status}", server)
    if reader.response()[2] != "pong":
        fail("the connection is lost after a rejected upload", server)
    s.sendall(request("/private/upload", body, ANN))
    uploaded(server, reader.response(), content, "a.bin")
    s.close()
    server.clean("uploads")
    # Permissions of a moved file: as any file the program writes.
    if os.name != "nt":
        for name in os.listdir(os.path.join(server.directory, "saved")):
            mode = os.stat(os.path.join(server.directory, "saved", name)).st_mode & 0o777
            if not mode & 0o040 and os.umask(os.umask(0)) & 0o040 == 0:
                fail(f"a moved upload has mode {mode:o}", server)


def parsing(server):
    body = (b"preamble, not a part\r\n"
            + part("f", b"one", "a.txt", "text/plain")
            + part("f", b"", "")  # no file chosen
            + part("f", b"two", 'quo\\"te%22.txt')
            + part("f", b"3", None,
                   disposition="Content-Disposition: form-data; name=\"f\"; filename=\"x\"; "
                               "filename*=UTF-8''%e2%82%ac%20rates.txt")
            + part("f", b"4", disposition='content-disposition: FORM-DATA;name=f;filename="C:\\dir\\b;c.txt"')
            + part("name", "Zoë".encode())
            + part("name", b"")
            + part("x", b"ignored", disposition="Content-Disposition: attachment")
            + b"--XyZ--\r\nepilogue\r\n")
    got = expect(server, request("/parts?q=1", body), 200)
    want = ("f,a.txt,text/plain,3,false;f,,null,0,true;f,quo\"te%22.txt,null,3,false;f,€ rates.txt,null,1,false;"
            "f,C:\\dir\\b;c.txt,null,1,false;q=1;name=Zoë;")
    if got != want:
        fail(f"parts: {got!r}", server)

    # A boundary parameter in quotes, with characters that need them.
    quoted = head("/read", 'Content-Type: multipart/form-data; charset=utf-8; boundary="a b:c"',
                  f"Content-Length: {len(form(part('file', b'q', 'q', boundary='a b:c'), boundary='a b:c'))}")
    expect(server, quoted + form(part("file", b"q", "q", boundary="a b:c"), boundary="a b:c"), 200, "q")

    # What only looks like a delimiter is content.
    tricky = b"a\r\n--XyZq\r\n--Xy\r\n--XyZ-\r\n--XyZ \tz\r\n\r\n--\r--XyZ\n--XyZ\r\nXyZ\r"
    body = form(part("file", tricky, "t"))
    if expect(server, request("/read", body), 200).encode() != tricky:
        fail("content with boundary lookalikes changed", server)

    # The request split at every offset of its body, and chunked in two there.
    s = server.connect()
    reader = Reader(s)
    message = request("/read", body)
    start = len(message) - len(body)
    for i in range(start, len(message)):
        s.sendall(message[:i])
        time.sleep(0.001)  # so that it likely arrives alone
        s.sendall(message[i:])
        status, _, got = reader.response()
        if status != 200 or got.encode() != tricky:
            fail(f"split at {i - start}: {status} {got!r}", server)
    for i in range(len(body)):
        pieces = chunks(body[:i], body[i:], trailer=b"X-Sum: 1\r\n")
        s.sendall(chunked_head("/read") + pieces[:i + 7])
        s.sendall(pieces[i + 7:])
        status, _, got = reader.response()
        if status != 200 or got.encode() != tricky:
            fail(f"chunked, split at {i}: {status} {got!r}", server)
    s.close()
    server.clean("parsing")


def refusals(server):
    """The filters answer before the body: a little of it is enough."""
    for path, headers, code in [("/private/upload", [], 401), ("/admin/upload", [ANN], 403), ("/nope", [], 404),
                                ("/ping", [], 405)]:
        s = server.connect()
        s.sendall(head(path, "Content-Type: multipart/form-data; boundary=XyZ", "Content-Length: 1000000000",
                       *headers) + part("file", b"x" * 100000, "big"))
        reader = Reader(s)
        status, got, _ = reader.response()
        if status != code or got.get("Connection") != "close" or not reader.closed():
            fail(f"{path}: {status} {got}", server)
        s.close()
        if server.open_temporaries() or os.listdir(os.path.join(server.directory, "tmp")):
            fail(f"{path}: a refused upload was written to disk", server)
    # A client that sends everything while it listens sees the answer, too.
    expect(server, request("/private/upload", form(part("file", bytes(8 * MB), "big"))), 401)

    # The login reads parameters for anyone, but no more than a form's worth.
    s = server.connect()
    s.sendall(head("/login", "Content-Type: multipart/form-data; boundary=XyZ", "Content-Length: 5000000")
              + part("file", b"x" * 1000, "big"))
    status, got, _ = Reader(s).response()
    if status != 302 or not got.get("Location", "").endswith("/login?error"):
        fail(f"a large login: {status} {got}", server)
    s.close()

    # 100 Continue only for a body that is wanted.
    body = form(part("file", b"abc", "c"))
    message = head("/upload", "Content-Type: multipart/form-data; boundary=XyZ", f"Content-Length: {len(body)}",
                   "Expect: 100-continue")
    s = server.connect()
    reader = Reader(s)
    s.sendall(message)
    while b"\r\n\r\n" not in reader.data:
        reader.more()
    if not reader.data.startswith(b"HTTP/1.1 100 Continue\r\n\r\n"):
        fail(f"no 100 Continue: {reader.data!r}", server)
    reader.data = reader.data.split(b"\r\n\r\n", 1)[1]
    s.sendall(body)
    uploaded(server, reader.response(), b"abc", "c")
    s.close()
    s = server.connect()
    reader = Reader(s)
    s.sendall(message.replace(b"POST /upload", b"POST /private/upload"))
    status, got, _ = reader.response()
    if status != 401 or got.get("Connection") != "close" or not reader.closed():
        fail(f"100-continue without a login: {status} {got}", server)
    s.close()


def limits(server):
    over = form(part("file", bytes(MB + 1), "big"))
    expect(server, request("/upload", over), 413, "Maximum upload size exceeded")
    expect(server, request("/upload", form(part("file", bytes(MB), "fits"))), 200)
    expect(server, chunked_head("/upload") + chunks(over), 413, "Maximum upload size exceeded")
    # The whole request, by its length and then without one.
    many = [part("f", bytes(MB - 1000), "f") for _ in range(11)]
    expect(server, request("/parts", form(*many)), 413)
    expect(server, chunked_head("/parts") + chunks(*many, b"--XyZ--\r\n"), 413)
    expect(server, chunked_head("/parts") + chunks(b"x" * MB, *[b"x" * MB] * 10), 413)  # a preamble without end
    expect(server, request("/parts", form(*[part("f", b"", "") for _ in range(51)])), 413)
    expect(server, request("/parts", form(*[part("f", b"", "") for _ in range(50)])), 200)
    expect(server, request("/parts", form(part("f", b"", "n" * 600))), 413)
    expect(server, request("/parts", form(part("f", b"", "f"), *[part("v", bytes(MB), None)] * 3)), 413)
    # Other bodies: 2 MB, whether the length is told or not.
    for path, length in [("/text", 2 * MB), ("/text", 100000), ("/text", 3)]:
        data = b"x" * length
        expect(server, head(path, f"Content-Length: {length}") + data, 200, str(length))
        expect(server, head(path, "Transfer-Encoding: chunked") + chunks(data[:1], data[1:]), 200, str(length))
    expect(server, head("/text", f"Content-Length: {2 * MB + 1}") + bytes(2 * MB + 1), 413)
    expect(server, head("/text", "Transfer-Encoding: chunked") + chunks(bytes(MB), bytes(MB + 1)), 413)
    server.clean("limits")


def malformed(server):
    good = form(part("file", b"abc", "c"))
    for body in [good[:-11], b"no delimiter at all", b"--XyZ\r\nno colon\r\n\r\n\r\n--XyZ--",
                 b"--XyZ\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\nendless"]:
        expect(server, request("/upload", body), 400, "Failed to parse multipart servlet request")
    expect(server, head("/upload", "Content-Type: multipart/form-data", f"Content-Length: {len(good)}") + good, 400)
    expect(server, chunked_head("/upload") + b"zz\r\nabc\r\n0\r\n\r\n", 400)
    expect(server, head("/upload", "Content-Length: 0"), 500, "Current request is not a multipart request")
    expect(server, request("/upload", form(part("other", b"abc", "c"))), 400, "Required part 'file' is not present.")
    expect(server, request("/upload", form(part("file", b"a field"))), 400, "Required part 'file' is not present.")
    # Framing that two servers could read differently.
    for headers in (["Content-Length: 3", "Transfer-Encoding: chunked"], ["Content-Length: 3", "Content-Length: 4"],
                    ["Transfer-Encoding: chunked", "Transfer-Encoding: identity"]):
        expect(server, head("/text", *headers) + b"0\r\n\r\n", 400)
    server.clean("malformed bodies")


def stalls(server):
    """Uploads that stop coming: two keep workers, four wait, others are served."""
    body = form(part("file", bytes(500000), "slow"))
    stalled = []
    for _ in range(6):
        s = server.connect()
        s.sendall(request("/upload", body)[:200000])
        stalled.append(Reader(s))
    for _ in range(3):
        expect(server, head("/ping", method="GET"), 200, "pong")
    # One that has all arrived needs no worker to wait for it.
    expect(server, request("/upload", form(part("file", b"abc", "c"))), 200)
    expect(server, head("/text", "Content-Length: 3") + b"abc", 200, "3")
    for reader in stalled:
        status = reader.response()[0]  # after server.tomcat.connection-timeout
        if status != 408 or not reader.closed():
            fail(f"a stalled upload got {status}", server)
        reader.s.close()
    server.clean("stalled uploads")


def wait_for_temporary(server):
    deadline = time.time() + 15
    while LINUX and not server.open_temporaries():
        if time.time() > deadline:
            fail("an upload has no temporary file", server)
        time.sleep(0.01)


def large(server):
    block = os.urandom(MB)
    start = part("file", b"", "large.bin")[:-2]
    end = b"\r\n--XyZ--\r\n"
    count = 300
    length = len(start) + count * MB + len(end)
    s = server.connect()
    s.sendall(head("/upload", "Content-Type: multipart/form-data; boundary=XyZ", f"Content-Length: {length}") + start)
    digest = hashlib.sha256()
    for _ in range(count):
        s.sendall(block)
        digest.update(block)
    s.sendall(end)
    status, _, got = Reader(s).response()
    fields = got.split("|")
    if status != 200 or fields[1] != str(count * MB):
        fail(f"large upload: {status} {got[:300]}", server)
    s.close()
    path = os.path.join(server.directory, "saved", fields[2])
    saved = hashlib.sha256()
    with open(path, "rb") as f:
        for piece in iter(lambda: f.read(MB), b""):
            saved.update(piece)
    if saved.digest() != digest.digest():
        fail("large upload: the saved file differs", server)
    os.remove(path)
    if LINUX:
        with open(f"/proc/{server.process.pid}/status") as f:
            peak = next(int(line.split()[1]) for line in f if line.startswith("VmHWM:")) // 1024
        # AddressSanitizer and ThreadSanitizer keep shadows of their own.
        if peak > 100 and not os.environ.get("UPLOADS_SANITIZED"):
            fail(f"a {count} MB upload needed {peak} MB of memory", server)
    server.clean("a large upload")

    # A client that leaves in the middle.
    s = server.connect()
    s.sendall(head("/upload", "Content-Type: multipart/form-data; boundary=XyZ", f"Content-Length: {length}") + start
              + block * 3)
    wait_for_temporary(server)
    s.close()
    server.clean("a client that left")
    expect(server, head("/ping", method="GET"), 200, "pong")


def shutdown(server):
    """A stop lets an upload finish."""
    body = form(part("file", bytes(3 * MB), "last"))
    s = server.connect()
    message = request("/upload", body)
    s.sendall(message[:2 * MB])
    wait_for_temporary(server)
    server.process.send_signal(signal.SIGTERM)
    time.sleep(0.2)
    s.sendall(message[2 * MB:])
    status = Reader(s).response()[0]
    if status != 200:
        fail(f"the upload during a stop got {status}", server)
    s.close()
    server.process.wait(timeout=20)
    if os.listdir(os.path.join(server.directory, "tmp")):
        fail("temporary files left after a stop", server)


def bad_setting(binary, directory):
    got = subprocess.run([binary], cwd=directory, capture_output=True, timeout=30,
                         env=dict(os.environ, SERVER_ADDRESS="127.0.0.1", COIL_SERVLET_MULTIPART_MAXFILESIZE="10XB"))
    want = b"Invalid value '10XB' for 'coil.servlet.multipart.max-file-size'"
    if got.returncode == 0 or want not in got.stdout + got.stderr:
        fail(f"a bad size: {got.returncode} {got.stdout[-500:]} {got.stderr[-500:]}")


def main():
    binary = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(dir=os.path.dirname(binary)) as directory:  # on disk, unlike some /tmp
        servers = []
        try:
            server = Server(binary, directory)  # Spring's limits
            servers.append(server)
            keep_alive(server)
            parsing(server)
            refusals(server)
            limits(server)
            malformed(server)
            stalls(server)
            server.stop()
            server = Server(binary, directory, COIL_SERVLET_MULTIPART_MAXFILESIZE="400MB",
                            COIL_SERVLET_MULTIPART_MAXREQUESTSIZE="-1", SERVER_TOMCAT_CONNECTIONTIMEOUT="20s")
            servers.append(server)
            large(server)
            if os.name != "nt":  # Windows: no SIGTERM
                shutdown(server)
            bad_setting(binary, directory)
        finally:
            for server in servers:
                server.stop()
    print("ok")


main()
