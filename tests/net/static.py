"""static.py <static server> <static_only server>: static folders.

Serving, and above all what must not be served: nothing outside the folder, and
nothing past a security rule by naming a file in another way.
"""
import base64
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading

WINDOWS = os.name == "nt"
SECRET = b"TOPSECRET"
MTIME = 1767323045  # Fri, 02 Jan 2026 03:04:05 GMT
BIG = 20 * 1024 * 1024
AUTH = "Authorization: Basic " + base64.b64encode(b"ann:secret").decode()


def fail(message):
    print("failed:", message)
    for server in Server.running:
        print("".join(server.log[-30:]))
        server.process.kill()
    sys.exit(1)


class Server:
    running = []

    def __init__(self, binary, directory, **env):
        self.log = []
        self.port = 0
        self.process = subprocess.Popen(
            [binary], cwd=directory, env=dict(os.environ, SERVER_ADDRESS="127.0.0.1", **env),
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        ready = threading.Event()

        def read():
            for line in self.process.stdout:
                self.log.append(line)
                if "started on port" in line:
                    self.port = int(line.split("started on port ")[1].split()[0])
                if "Started App" in line:
                    ready.set()
            ready.set()

        threading.Thread(target=read, daemon=True).start()
        Server.running.append(self)
        if not ready.wait(30):
            fail("the server did not start")

    def stop(self):
        Server.running.remove(self)
        self.process.kill()
        self.process.wait()

    def connect(self, receive_buffer=None):
        s = socket.socket()
        if receive_buffer:
            s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, receive_buffer)
        s.settimeout(20)
        s.connect(("127.0.0.1", self.port))
        return s

    def request(self, path, *headers, method="GET"):
        """The path goes as it is written: nothing normalizes or encodes it."""
        s = self.connect()
        lines = [f"{method} {path} HTTP/1.1", "Host: localhost", "Connection: close", *headers, "", ""]
        s.sendall("\r\n".join(lines).encode("utf-8"))
        data = b""
        while True:
            got = s.recv(65536)
            if not got:
                break
            data += got
        s.close()
        head, _, body = data.partition(b"\r\n\r\n")
        lines = head.decode().split("\r\n")
        return int(lines[0].split()[1]), dict(line.split(": ", 1) for line in lines[1:]), body


def expect(server, path, status, *headers, method="GET", body=None, has=()):
    got, fields, content = server.request(path, *headers, method=method)
    what = f"{method} {path!r}: {got} {fields} {content[:200]!r}"
    if got != status:
        fail(f"expected {status}: {what}")
    if body is not None and content != body:
        fail(f"expected the body {body[:50]!r}: {what}")
    for name, value in has:
        if fields.get(name) != value:
            fail(f"expected {name}: {value}: {what}")
    return fields, content


def write(path, content):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(content)
    os.utime(path, (MTIME, MTIME))


def populate(root):
    write(f"{root}/outside.txt", SECRET + b" outside")
    write(f"{root}/media/hello.txt", b"0123456789")
    write(f"{root}/media/route.txt", b"from the folder")
    write(f"{root}/media/clip.mp4", b"movie")
    write(f"{root}/media/a b.txt", b"space")
    write(f"{root}/media/caf\u00e9.txt", b"accent")
    write(f"{root}/media/sub/inner.txt", b"inner")
    write(f"{root}/media/private-folder/secret.txt", SECRET + b" folder")
    write(f"{root}/media/locked-document.txt", SECRET + b" file")
    write(f"{root}/fallback/second.txt", b"from the second location")
    with open(f"{root}/media/big.bin", "wb") as f:
        f.write(b"x" * BIG)


def serving(server):
    date = "Fri, 02 Jan 2026 03:04:05 GMT"
    expect(server, "/media/hello.txt", 200, body=b"0123456789", has=[
        ("Content-Type", "text/plain"), ("Content-Length", "10"), ("Last-Modified", date),
        ("Accept-Ranges", "bytes"), ("Cache-Control", "max-age=3600")])
    expect(server, "/media/hello.txt", 200, method="HEAD", body=b"", has=[("Content-Length", "10")])
    expect(server, "/media/hello.txt", 206, "Range: bytes=2-4", body=b"234",
           has=[("Content-Range", "bytes 2-4/10")])
    expect(server, "/media/hello.txt", 416, "Range: bytes=20-", body=b"")
    expect(server, "/media/hello.txt", 304, f"If-Modified-Since: {date}", body=b"")
    expect(server, "/media/hello.txt", 200, "If-Modified-Since: Thu, 01 Jan 2026 00:00:00 GMT", body=b"0123456789")
    expect(server, "/media/clip.mp4", 200, has=[("Content-Type", "video/mp4")])
    expect(server, "/media/a%20b.txt", 200, body=b"space")
    expect(server, "/media/caf%C3%A9.txt", 200, body=b"accent")
    expect(server, "/media/h%65llo.txt", 200, body=b"0123456789")
    expect(server, "/media//sub/inner.txt?x=1", 200, body=b"inner")
    expect(server, "/media/second.txt", 200, body=b"from the second location")
    expect(server, "/docs/inner.txt", 200, body=b"inner", has=[("Cache-Control", "no-store")])
    expect(server, "/papers/inner.txt", 200, body=b"inner")
    # A controller's route wins, also where it answers 405 for another method.
    expect(server, "/media/route.txt", 200, body=b"from the controller")
    expect(server, "/media/route.txt", 405, method="POST")
    # Directories and missing files are the normal 404.
    for path in ["/media", "/media/", "/media/sub", "/media/sub/", "/media/none.txt", "/media/hello.txt/x", "/docs",
                 "/nothing/hello.txt"]:
        expect(server, path, 404)
    expect(server, "/media/none.txt", 404, method="POST")
    _, body = expect(server, "/media/none.txt?message=1", 404)
    if b'"path":"/media/none.txt"' not in body:
        fail(f"404 body: {body!r}")
    expect(server, "/media/hello.txt", 405, method="POST", has=[("Allow", "GET,HEAD")])
    expect(server, "/media/hello.txt", 405, method="DELETE", has=[("Allow", "GET,HEAD")])
    expect(server, "/media/hello.txt", 200, method="OPTIONS", body=b"", has=[("Allow", "GET,HEAD,OPTIONS")])
    # CORS as for a controller.
    origin = "Origin: https://app.example"
    expect(server, "/media/hello.txt", 200, origin, has=[("Access-Control-Allow-Origin", "https://app.example")])
    expect(server, "/media/none.txt", 404, origin, has=[("Access-Control-Allow-Origin", "https://app.example")])
    expect(server, "/media/hello.txt", 403, "Origin: https://evil.example", body=b"Invalid CORS request")
    expect(server, "/media/hello.txt", 200, origin, "Access-Control-Request-Method: GET", method="OPTIONS",
           has=[("Access-Control-Allow-Methods", "GET,HEAD,POST")])


def short_name(path):
    import ctypes
    out = ctypes.create_unicode_buffer(500)
    ctypes.windll.kernel32.GetShortPathNameW(path, out, 500)
    return os.path.basename(out.value)


def attacks(server, root):
    # The rules themselves.
    for path in ["/media/private-folder/secret.txt", "/media/%70rivate-folder/secret.txt",
                 "/media//private-folder/secret.txt", "//media/private-folder//secret.txt",
                 "/media/private-folder/%73ecret.txt", "/media/locked-document.txt", "/media/locked%2Ddocument.txt",
                 "/media//locked-document.txt"]:
        expect(server, path, 401)
    expect(server, "/media/private-folder/secret.txt", 200, AUTH, body=SECRET + b" folder")
    expect(server, "/media/locked-document.txt", 200, AUTH, body=SECRET + b" file")
    paths = [
        # Traversal.
        "/media/../outside.txt", "/media/%2e%2e/outside.txt", "/media/%2E%2E/outside.txt", "/media/.%2e/outside.txt",
        "/media/..%2Foutside.txt", "/media/%2e%2e%2foutside.txt", "/media/sub/../../outside.txt",
        "/media/sub/%2e%2e/%2e%2e/outside.txt", "/media/....//outside.txt", "/media/..%5Coutside.txt",
        "/media/..\\outside.txt", "/media/sub%2F..%2F..%2Foutside.txt", "/media/%252e%252e/outside.txt",
        "/media/..;/outside.txt", "/media/%c0%ae%c0%ae/outside.txt",
        f"/media/{root}/outside.txt".replace("\\", "/"), "/media/%2Fetc%2Fpasswd", "/media//etc/passwd",
        # Other ways to say what a rule protects.
        "/media/./private-folder/secret.txt", "/media/sub/../private-folder/secret.txt",
        "/media/private-folder%2Fsecret.txt", "/media/private-folder%5Csecret.txt",
        "/media/private-folder\\secret.txt", "/media/%2e/private-folder/secret.txt",
        "/media/PRIVATE-FOLDER/secret.txt", "/media/Private-Folder/secret.txt", "/media/LOCKED-DOCUMENT.TXT",
        "/media/Locked-Document.txt", "/media/private-folder./secret.txt", "/media/private-folder%20/secret.txt",
        "/media/locked-document.txt.", "/media/locked-document.txt%20", "/media/locked-document.txt/",
        "/media/locked-document.txt%2F", "/media/locked-document.txt%5C", "/media/locked-document.txt::$DATA",
        "/media/locked-document.txt%3A%3A%24DATA", "/media/private-folder::$INDEX_ALLOCATION/secret.txt",
        "/media/private-folder:$I30:$INDEX_ALLOCATION/secret.txt", "/media/locked-document.txt%00",
        "/media/locked-document.txt%00.png", "/media/locked-document*", "/media/locked-document.tx%3F",
        "/media/locked-document%3C.txt", "/media/locked-document.txt%22", "/media/PRIVAT~1/secret.txt",
        "/media/LOCKED~1.TXT", "/MEDIA/locked-document.txt",
        # Drive letters and devices.
        "/media/C:/Windows/win.ini", "/media/C%3A/Windows/win.ini", "/media/C:%5CWindows%5Cwin.ini", "/media/C:",
        "/media/CON", "/media/con", "/media/NUL", "/media/nul.txt", "/media/NUL%20.txt", "/media/aux.h",
        "/media/COM1", "/media/LPT9.log", "/media/COM%C2%B9", "/media/CONIN$", "/media/%5C%5C.%5CNUL",
        "/media/%5C%5C%3F%5Coutside.txt", "/media/sub/NUL",
    ]
    if WINDOWS:
        for name in ["private-folder", "locked-document.txt"]:
            short = short_name(f"{root}\\media\\{name}")
            if short.lower() != name:  # 8.3 names may be turned off on the volume
                paths.append(f"/media/{short}/secret.txt" if name == "private-folder" else f"/media/{short}")
            else:
                print("note: no 8.3 name for", name)
    for path in paths:
        status, _, body = server.request(path)
        if status not in (400, 401, 404) or SECRET in body:
            fail(f"{path!r}: {status} {body[:200]!r}")
    expect(server, "/ping", 200, body=b"pong")


def links(server, root):
    """A link in the folder is followed, as Spring does."""
    if WINDOWS:  # a junction needs no administrator
        os.makedirs(f"{root}/elsewhere", exist_ok=True)
        write(f"{root}/elsewhere/linked.txt", b"linked")
        made = subprocess.run(["cmd", "/c", "mklink", "/J", f"{root}\\media\\joined", f"{root}\\elsewhere"],
                              capture_output=True)
        if made.returncode != 0:
            fail(f"mklink: {made.stderr!r}")
        expect(server, "/media/joined/linked.txt", 200, body=b"linked")
        expect(server, "/media/JOINED/linked.txt", 404)
    else:
        os.symlink(f"{root}/outside.txt", f"{root}/media/link.txt")
        os.symlink("nowhere", f"{root}/media/broken.txt")
        os.mkfifo(f"{root}/media/fifo")
        expect(server, "/media/link.txt", 200, body=SECRET + b" outside")
        expect(server, "/media/broken.txt", 404)
        expect(server, "/media/fifo", 404)
        # Names that only Windows reads differently are just names here.
        write(f"{root}/media/a:b.", b"colon")
        expect(server, "/media/a:b.", 200, body=b"colon")


def slow_download(server):
    """The one worker is free while the server thread sends a file."""
    s = server.connect(receive_buffer=4096)
    s.sendall(b"GET /media/big.bin HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
    data = s.recv(4096)
    expect(server, "/ping", 200, body=b"pong")
    while True:
        got = s.recv(1 << 20)
        if not got:
            break
        data += got
    s.close()
    if len(data.partition(b"\r\n\r\n")[2]) != BIG:
        fail(f"big.bin: {len(data)} bytes")


def static_only(binary, root):
    server = Server(binary, root, STATIC_LOCATION="file:" + os.path.join(root, "media"))
    expect(server, "/hello.txt", 200, body=b"0123456789")
    expect(server, "/missing", 404, body=b"No static resource missing.")
    server.stop()
    for location in ["classpath:/static/", "http://example.com/"]:
        run = subprocess.run([binary], cwd=root, env=dict(os.environ, SERVER_ADDRESS="127.0.0.1",
                                                          STATIC_LOCATION=location),
                             capture_output=True, text=True, timeout=30)
        name = location.split(":")[0]
        wanted = f"IllegalStateException: {name}: resource locations are not supported: '{location}'; use file:"
        if run.returncode != 1 or wanted not in run.stdout + run.stderr:
            fail(f"{location}: {run.returncode} {run.stdout} {run.stderr}")


def main():
    binary, only = (os.path.abspath(p) for p in sys.argv[1:3])
    root = tempfile.mkdtemp(prefix="coil-static-")
    try:
        populate(root)
        server = Server(binary, root)
        serving(server)
        attacks(server, root)
        links(server, root)
        slow_download(server)
        server.stop()
        static_only(only, root)
    finally:
        for server in list(Server.running):
            server.stop()
        if WINDOWS and os.path.isdir(f"{root}/media/joined"):
            os.rmdir(f"{root}/media/joined")  # the link, not what it leads to
        shutil.rmtree(root, ignore_errors=True)


main()
print("ok")
