"""process.py <server binary>: child processes in a web server (tests/net/process).

Arguments arrive as they were given, children get nothing of the server's, a
client that leaves ends the process that streamed to it, and waiting for a
process or a permit blocks no other request.
"""
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse

WINDOWS = os.name == "nt"
log = []
port = 0
server = None


def fail(message):
    print("failed:", message)
    print("".join(log[-30:]))
    if server:
        server.kill()
    sys.exit(1)


def connect():
    s = socket.socket()
    s.settimeout(20)
    s.connect(("127.0.0.1", port))
    return s


def request(path, **params):
    if params:
        path += "?" + urllib.parse.urlencode(params, doseq=True)
    return f"GET {path} HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n".encode()


def get(path, **params):
    s = connect()
    s.sendall(request(path, **params))
    data = b""
    while True:
        got = s.recv(65536)
        if not got:
            break
        data += got
    s.close()
    head, _, body = data.partition(b"\r\n\r\n")
    status = int(head.split()[1])
    if status != 200:
        fail(f"{path}: {status} {body!r}")
    return body.decode()


def until(what, test):
    end = time.time() + 20
    while time.time() < end:
        if test():
            return
        time.sleep(0.02)
    fail(f"timed out waiting until {what}")


def running(pid):
    """Is there still a process `pid`, running or a zombie?"""
    if WINDOWS:
        import ctypes
        handle = ctypes.windll.kernel32.OpenProcess(0x1000, False, pid)
        if not handle:
            return False
        status = ctypes.c_ulong()
        ctypes.windll.kernel32.GetExitCodeProcess(handle, ctypes.byref(status))
        ctypes.windll.kernel32.CloseHandle(handle)
        return status.value == 259  # STILL_ACTIVE
    return os.path.exists(f"/proc/{pid}") if os.path.isdir("/proc") else os.system(f"kill -0 {pid} 2>/dev/null") == 0


def children():
    """The server's child processes, zombies too (Linux)."""
    found = []
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            with open(f"/proc/{name}/stat") as f:
                fields = f.read().rsplit(") ", 1)[1].split()
        except OSError:
            continue
        if int(fields[1]) == server.pid:
            found.append((int(name), fields[0]))
    return found


def logged(prefix, start):
    for line in log[start:]:
        if prefix in line:
            return line[line.index(prefix):].strip()
    return None


def arguments():
    given = ["plain", "", "two words", "tab\there", 'say "hi"', "back\\slash", "ends\\", "ends with space\\",
             'mix\\"ed', "\\\\server\\share\\", "a&b|c>d<e^f", "%PATH%", "$HOME `id` ;", "*", "caf\u00e9 \u65e5\u672c \U0001F600",
             "new\nline", "'single'", "-n", "trailing\\\\"]
    value = 'x "y" \\ \u00fc %z%'
    out = get("/args", a=given, env=value).splitlines()
    if out != [ascii(given), ascii(value)]:
        fail(f"arguments:\n{out}\n{[ascii(given), ascii(value)]}")


def inherited():
    if WINDOWS:
        return
    # Listing the folder opens it, as descriptor 3.
    script = "import os; print(sorted(int(f) for f in os.listdir('/proc/self/fd')))"
    if os.path.isdir("/proc/self/fd"):
        held = connect()  # an accepted socket is open in the server
        out = get("/open", script=script).strip()
        held.close()
        if out != "[0, 1, 2, 3]":
            fail(f"a child has these descriptors: {out}")


def concurrent(directory):
    """Pipes of processes that start at once don't leak into each other: a
    short one's output ends although one that started with it is still running."""
    marker = os.path.join(directory, "release")
    wait = f"import os,time\nwhile not os.path.exists({marker!r}): time.sleep(0.01)"
    for _ in range(8):
        answers = {}
        threads = [threading.Thread(target=lambda i=i, s=s: answers.__setitem__(i, get("/open", script=s)))
                   for i, s in enumerate([wait, "print('ok')", "print('ok')"])]
        for t in threads:
            t.start()
        for t in threads[1:]:
            t.join(20)
        ended = [answers.get(1, "").strip(), answers.get(2, "").strip()]
        with open(marker, "w"):
            pass
        threads[0].join(20)
        os.remove(marker)
        if ended != ["ok", "ok"] or answers.get(0) != "":
            fail(f"concurrent: {ended} {answers}")


ENDLESS = "import sys\nwhile True: sys.stdout.write('y\\n' * 512)"
# Keeps writing although nobody reads, and ignores being asked to end.
STUBBORN = ("import os,signal,sys\nsignal.signal(signal.SIGTERM, signal.SIG_IGN)\n"
            "while True:\n try: os.write(1, b'y' * 4096)\n except OSError: pass")


def disconnect(script):
    mark = len(log)
    s = connect()
    s.sendall(request("/stream", script=script))
    got = b""
    while len(got) < 100000:
        piece = s.recv(65536)
        if not piece:
            fail("the stream ended")
        got += piece
    s.close()
    until("the handler saw the client leave", lambda: logged("client left: ", mark))
    words = dict(w.split("=") for w in logged("client left: ", mark).split()[2:])
    # close() returns when the process has ended, and the permit is back.
    if words["alive"] != "false" or words["free"] != "1":
        fail(f"after the client left: {words}")
    if logged("permit=true", mark) is None:
        fail("the permit was not free: an earlier stream kept it")
    pid = int(words["pid"])
    until(f"process {pid} is gone", lambda: not running(pid))


def disconnects():
    for _ in range(4):  # more than there are workers
        disconnect(ENDLESS)
    if not WINDOWS:
        disconnect(STUBBORN)
    if get("/ping") != "pong":
        fail("ping")


def waiting():
    """Requests that wait in acquire() and waitFor() block no others, although
    one component holds both."""
    answers = {}
    threads = [threading.Thread(target=lambda p=p: answers.__setitem__(p, get(p))) for p in ("/enter", "/join")]
    for t in threads:
        t.start()
    until("a request waits for the permit", lambda: get("/queued") == "1")
    if get("/alive") != "true":
        fail("the helper is not alive")
    get("/release")
    threads[0].join(20)
    get("/end")
    threads[1].join(20)
    if answers != {"/enter": "entered", "/join": "exit true"}:
        fail(f"waiting: {answers}")


def forgotten(directory):
    marker = os.path.join(directory, "marker")
    for _ in range(3):
        if os.path.exists(marker):
            os.remove(marker)
        get("/forget", marker=marker)
        until("the forgotten process finished", lambda: os.path.exists(marker) and os.path.getsize(marker) == 4)
    if not WINDOWS and os.path.isdir("/proc"):
        until("no child or zombie is left", lambda: not children())


def main():
    global port, server
    directory = tempfile.mkdtemp(prefix="coil-process-")
    env = dict(os.environ, SERVER_ADDRESS="127.0.0.1", COIL_TEST_PYTHON=sys.executable)
    server = subprocess.Popen([os.path.abspath(sys.argv[1])], env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True, errors="replace")
    ready = threading.Event()

    def read():
        global port
        for line in server.stdout:
            log.append(line)
            if "started on port" in line:
                port = int(line.split("started on port ")[1].split()[0])
            if "Started App" in line:
                ready.set()
        ready.set()

    threading.Thread(target=read, daemon=True).start()
    try:
        if not ready.wait(30) or not port:
            fail("the server did not start")
        arguments()
        inherited()
        concurrent(directory)
        disconnects()
        waiting()
        forgotten(directory)
    finally:
        server.kill()
        server.wait()
        shutil.rmtree(directory, ignore_errors=True)


main()
print("ok")
