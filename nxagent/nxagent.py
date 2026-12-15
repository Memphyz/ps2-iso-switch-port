#!/usr/bin/env python3
"""PC side of nxagent: drives the console over TCP or USB (docs/guia/12-agente.md).

Host: --host, else NXAGENT_HOST, else the first line of nxagent/host.txt.
Key: NXAGENT_KEY, else nxagent/key.txt (64 hex digits, same as the console's
sdmc:/config/nxagent/key).
"""

import argparse
import ftplib
import hashlib
import hmac
import io
import os
import secrets
import socket
import sys
import time
from pathlib import Path

PORT = 6200
PROGRAM_ID = "4200000000004E58"
NETLOADER_PORT = 28280
HERE = Path(__file__).resolve().parent
REPO = HERE.parent
NSP_BUILD = REPO / "build" / "nxagent" / "nxagent.nsp"
RESTART_NRO = REPO / "build" / "nxagent-restart" / "nxagent-restart.nro"
KEY_FILE = HERE / "key.txt"
CONTENTS = f"sdmc:/atmosphere/contents/{PROGRAM_ID}"
CONSOLE_KEY = "sdmc:/config/nxagent/key"
CONSOLE_ALLOW = "sdmc:/config/nxagent/allow"


class AgentError(Exception):
    pass


def load_key():
    text = os.environ.get("NXAGENT_KEY")
    if not text and KEY_FILE.exists():
        text = KEY_FILE.read_text().strip()
    if not text:
        return None
    key = bytes.fromhex(text.strip())
    if len(key) != 32:
        sys.exit("a chave precisa ter 64 dígitos hex")
    return key


class TcpLink:
    def __init__(self, host, port, timeout):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def send(self, data):
        self.sock.sendall(data)

    def recv(self, n):
        return self.sock.recv(n)

    def settimeout(self, t):
        self.sock.settimeout(t)

    def close(self):
        self.sock.close()


class UsbLink:
    """libnx usbComms: VID 057E, PID 3000, one bulk in/out pair. Needs pyusb
    and a WinUSB/libusbK driver on the device (Zadig)."""

    def __init__(self, timeout):
        try:
            import usb.core
            import usb.util
        except ImportError:
            sys.exit("USB precisa do pyusb: py -m pip install pyusb libusb-package")
        backend = None
        try:
            import libusb_package
            backend = libusb_package.get_libusb1_backend()
        except ImportError:
            pass
        dev = usb.core.find(idVendor=0x057E, idProduct=0x3000, backend=backend)
        if dev is None:
            sys.exit("console não encontrado no USB (cabo, 'usb on', driver WinUSB?)")
        dev.set_configuration()
        intf = dev.get_active_configuration()[(0, 0)]
        out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
        inp = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
        self.dev, self.out, self.inp = dev, out, inp
        self.timeout_ms = int(timeout * 1000)

    def send(self, data):
        # A transfer of a whole number of 512-byte packets has no short
        # packet to end it, and the console's read would wait: split it.
        view = memoryview(data)
        while len(view):
            take = min(len(view), 0xFFFF)
            if take % 512 == 0:
                take -= 1
            self.out.write(view[:take], timeout=self.timeout_ms)
            view = view[take:]

    def recv(self, n):
        import usb.core
        try:
            return bytes(self.inp.read(0x10000, timeout=self.timeout_ms))
        except usb.core.USBTimeoutError:
            raise socket.timeout("usb read timed out")

    def settimeout(self, t):
        self.timeout_ms = int((t or 3600) * 1000)

    def close(self):
        import usb.util
        usb.util.dispose_resources(self.dev)


class Agent:
    def __init__(self, host, port=PORT, timeout=30.0, usb=False, key=None):
        self.host = host
        self.link = UsbLink(timeout) if usb else TcpLink(host, port, timeout)
        self.buf = b""
        self.usb = usb
        self.login(key if key is not None else load_key())

    def login(self, key):
        greet = ""
        if self.usb:
            # A command cut short on the console swallows what comes next
            # and gives up after 15 s without data. So: one HELLO, and if it
            # goes unanswered, 17 s of silence before the next one (talking
            # meanwhile would keep that command alive).
            deadline = time.time() + 45
            self.link.settimeout(3)
            while not greet.startswith("NXAGENT") and time.time() < deadline:
                self._send(b"\nHELLO\n")
                try:
                    greet = self._readline()
                except (socket.timeout, OSError):
                    self.buf = b""
                    time.sleep(17)
                    try:  # what the aborted command answered, if anything
                        while True:
                            self.link.recv(1 << 16)
                    except (socket.timeout, OSError):
                        pass
            if not greet.startswith("NXAGENT"):
                raise AgentError("o agente não respondeu pelo USB")
        else:
            self.link.settimeout(5)
            try:
                greet = self._readline()
            except (socket.timeout, OSError):
                greet = ""  # 0.1/0.2 agents send nothing: no login
        self.link.settimeout(30)
        self.version = None
        if not greet:
            return
        parts = greet.split("\t")
        if parts[0] != "NXAGENT" or len(parts) < 3:
            raise AgentError(f"resposta inesperada: {greet!r}")
        self.version = parts[1]
        if key is None:
            raise AgentError("o agente pede login e não há chave (nxagent/key.txt ou NXAGENT_KEY)")
        mac = hmac.new(key, bytes.fromhex(parts[2]), hashlib.sha256).hexdigest()
        self._send(f"AUTH\t{mac}\n".encode())
        self._read_reply()

    def close(self):
        self.link.close()

    def _send(self, data):
        self.link.send(data)

    def _fill(self):
        chunk = self.link.recv(1 << 16)
        if not chunk:
            raise AgentError("connection closed")
        self.buf += chunk

    def _readline(self):
        while b"\n" not in self.buf:
            self._fill()
        line, _, self.buf = self.buf.partition(b"\n")
        return line.decode(errors="replace").rstrip("\r")

    def _read(self, n):
        while len(self.buf) < n:
            self._fill()
        data, self.buf = self.buf[:n], self.buf[n:]
        return data

    def _send_line(self, *fields):
        for f in fields:
            if "\t" in str(f) or "\n" in str(f):
                raise AgentError(f"tab or newline in argument: {f!r}")
        self._send(("\t".join(str(f) for f in fields) + "\n").encode())

    def _read_reply(self, sink=None, progress=None):
        head = self._readline()
        if head.startswith("ERR"):
            raise AgentError(head[4:])
        if not head.startswith("OK "):
            raise AgentError(f"bad reply: {head!r}")
        size = int(head[3:])
        if sink is None:
            return self._read(size)
        left = size
        while left:
            if not self.buf:
                self._fill()
            chunk, self.buf = self.buf[:left], self.buf[left:]
            sink.write(chunk)
            left -= len(chunk)
            if progress:
                progress(size - left, size)
        return size

    def call(self, *fields, sink=None, progress=None):
        self._send_line(*fields)
        return self._read_reply(sink, progress)

    def text(self, *fields):
        return self.call(*fields).decode(errors="replace")

    def _stream_file(self, local, progress):
        size = os.path.getsize(local)
        sent = 0
        with open(local, "rb") as f:
            while True:
                chunk = f.read(1 << 18)
                if not chunk:
                    break
                self._send(chunk)
                sent += len(chunk)
                if progress:
                    progress(sent, size)

    def put(self, local, remote, progress=None):
        self._send_line("PUT", remote, os.path.getsize(local))
        self._stream_file(local, progress)
        return self._read_reply()

    def put_bytes(self, data, remote):
        self._send_line("PUT", remote, len(data))
        self._send(data)
        return self._read_reply()

    def install(self, local, storage="sd", progress=None):
        self._send_line("INSTALL", os.path.getsize(local), storage)
        self._stream_file(local, progress)
        # The CNMT and records are written after the last byte.
        self.link.settimeout(300)
        try:
            return self._read_reply()
        finally:
            self.link.settimeout(30)


def resolve_host(arg):
    if arg:
        return arg
    if os.environ.get("NXAGENT_HOST"):
        return os.environ["NXAGENT_HOST"]
    hf = HERE / "host.txt"
    if hf.exists():
        line = hf.read_text().strip().splitlines()
        if line:
            return line[0].strip()
    sys.exit("no host: pass --host, set NXAGENT_HOST or write nxagent/host.txt")


def sd(path):
    """Paths without a device are on the SD card."""
    if ":" in path.split("/")[0]:
        return path
    return "sdmc:" + (path if path.startswith("/") else "/" + path)


def progress_bar(done, total):
    if total and sys.stderr.isatty():
        pct = done * 100 // total
        sys.stderr.write(f"\r{done / 1048576:8.1f} / {total / 1048576:.1f} MB  {pct:3d}%")
        if done == total:
            sys.stderr.write("\n")


# ---- commands ----

def c_info(a, args):
    print(a.text("INFO"), end="")


def c_ls(a, args):
    print(a.text("LS", sd(args.path)), end="")


def c_stat(a, args):
    print(a.text("STAT", sd(args.path)))


def c_get(a, args):
    local = args.local or os.path.basename(args.remote.rstrip("/"))
    fields = ["GET", sd(args.remote)]
    if args.offset or args.length:
        fields += [args.offset or 0]
    if args.length:
        fields += [args.length]
    if local == "-":
        a.call(*fields, sink=sys.stdout.buffer)
        return
    with open(local, "wb") as f:
        n = a.call(*fields, sink=f, progress=progress_bar)
    print(f"{local}: {n} bytes")


def c_put(a, args):
    remote = sd(args.remote)
    if remote.endswith("/"):
        remote += os.path.basename(args.local)
    t = time.time()
    a.put(args.local, remote, progress=progress_bar)
    size = os.path.getsize(args.local)
    dt = max(time.time() - t, 1e-3)
    print(f"{remote}: {size} bytes, {size / dt / 1048576:.1f} MB/s")


def c_rm(a, args):
    a.call("RM", sd(args.path))


def c_mkdir(a, args):
    a.call("MKDIR", sd(args.path))


def c_mv(a, args):
    a.call("MV", sd(args.src), sd(args.dst))


def c_df(a, args):
    free, total = a.text("DF", args.device).split("\t")
    print(f"{args.device}: {int(free) / 2**30:.2f} GB livres de {int(total) / 2**30:.2f} GB")


def c_mount(a, args):
    a.call("MOUNT", args.partition)
    print(f"{args.partition}:/ montado")


def c_umount(a, args):
    a.call("UMOUNT", args.partition)


def c_ps(a, args):
    print(a.text("PS"), end="")


def c_app(a, args):
    try:
        print(a.text("APP"))
    except AgentError:
        print("nenhum aplicativo aberto")


def app_running(a):
    try:
        a.text("APP")
        return True
    except AgentError:
        return False


def close_app(a, timeout=6.0):
    """Closes the app like a person would: HOME, X on its tile, A to
    confirm. Killing the process instead makes the system show "the software
    was closed because an error occurred"; that is the fallback, and the
    dialog is dismissed with A."""
    if not app_running(a):
        return True
    a.call("PRESS", "HOME", 150)
    time.sleep(1.2)
    a.call("PRESS", "X", 150)
    time.sleep(1.0)
    a.call("PRESS", "A", 150)
    t = time.time()
    while time.time() - t < timeout:
        if not app_running(a):
            time.sleep(1.0)
            return True
        time.sleep(0.3)
    try:
        a.call("KILLAPP")
    except AgentError:
        pass
    time.sleep(2.0)
    a.call("PRESS", "A", 150)  # the error dialog
    time.sleep(1.0)
    return not app_running(a)


def c_close(a, args):
    if not close_app(a):
        sys.exit("o aplicativo não fechou")


def c_killapp(a, args):
    try:
        a.call("KILLAPP")
    except AgentError as e:
        if "no application" in str(e):
            return
        raise


def c_kill(a, args):
    a.call("KILL", args.pid)


def c_apps(a, args):
    print(a.text("APPS"), end="")


def c_uninstall(a, args):
    a.call("UNINSTALL", args.program_id)


def botbase_shot(host):
    """sys-botbase's pixelPeek: the JPEG as hex on one line."""
    import binascii
    with socket.create_connection((host, 6000), timeout=20) as s:
        s.sendall(b"pixelPeek\r\n")
        buf = b""
        while not buf.endswith(b"\n"):
            c = s.recv(1 << 16)
            if not c:
                break
            buf += c
    return binascii.unhexlify(buf.strip())


def c_shot(a, args):
    try:
        data = a.call("SHOT")
    except AgentError as e:
        # caps:sc has few sessions; sys-botbase keeps one open.
        if "caps:sc" not in str(e):
            raise
        try:
            data = botbase_shot(a.host)
        except OSError:
            raise e
    out = args.out or time.strftime("shot-%Y%m%d-%H%M%S.jpg")
    Path(out).write_bytes(data)
    print(out)


def c_press(a, args):
    for b in args.buttons:
        a.call("PRESS", b, args.ms)
        if args.gap:
            time.sleep(args.gap / 1000)


def c_hold(a, args):
    a.call("HOLD", args.buttons or "")


def c_stick(a, args):
    a.call("STICK", args.side, args.x, args.y)


def c_detach(a, args):
    a.call("DETACH")


def c_reboot(a, args):
    a.call("REBOOT")


def c_shutdown(a, args):
    a.call("SHUTDOWN")


def c_tail(a, args):
    """Follows a growing file, like tail -f."""
    remote = sd(args.path)
    off = 0
    if not args.all:
        try:
            off = int(a.text("STAT", remote).split("\t")[1])
            off = max(0, off - args.bytes)
        except AgentError:
            off = 0
    deadline = time.time() + args.seconds if args.seconds else None
    while deadline is None or time.time() < deadline:
        try:
            data = a.call("GET", remote, off)
        except AgentError:
            data = b""
        if data:
            sys.stdout.buffer.write(data)
            sys.stdout.flush()
            off += len(data)
        time.sleep(args.interval)


def screen(a, tries=8):
    """The screen as a Pillow image (pip install pillow), retrying when
    caps:sc is busy."""
    from io import BytesIO
    from PIL import Image
    for attempt in range(tries):
        try:
            return Image.open(BytesIO(a.call("SHOT"))).convert("RGB")
        except AgentError as e:
            if "caps:sc" not in str(e):
                raise
            try:  # sys-botbase keeps caps:sc's session; it shoots for us
                return Image.open(BytesIO(botbase_shot(a.host))).convert("RGB")
            except OSError:
                if attempt == tries - 1:
                    raise e
            time.sleep(2)


def first_tile_selected(image):
    """Whether the HOME menu shows its first game tile selected: the selected
    tile grows into a light card, whose left edge (x 79-83, y 400-630) is
    light grey; unselected, that strip is the wallpaper."""
    pixels = [image.getpixel((x, y)) for x in (79, 81, 83) for y in range(400, 631, 10)]
    light = sum(1 for p in pixels if min(p) > 170 and max(p) - min(p) < 30)
    return light >= len(pixels) * 0.8


def home_first_tile(a, steps=14):
    """Puts the HOME menu's cursor on its first game tile, wherever it was
    (after a boot it can sit on the buttons above, and A there opens
    Settings). One LEFT at a time, each checked on the screen: holding LEFT
    wraps past the first tile to the row's end. Raises if it never gets
    there, so nothing is pressed on whatever is selected instead."""
    a.call("PRESS", "HOME", 150)
    time.sleep(1.5)
    a.call("PRESS", "DOWN", 100)
    time.sleep(0.6)
    for _ in range(steps):
        if first_tile_selected(screen(a)):
            return
        a.call("PRESS", "LEFT", 100)
        time.sleep(0.6)
    raise AgentError("o cursor não chegou ao primeiro ícone da tela inicial; nada foi aberto")


HOME_ROW = 8  # tiles in the HOME menu's row, before "All Software"
GRID_COLUMNS = 6  # of the "All Software" screen, in the same order


def open_tile(a, steps, hold_r=False, wait=8.0):
    """From the HOME menu (cursor on the first tile), opens the tile `steps`
    to the right and returns the program id that came up, or None. With
    hold_r, R stays down until the process exists: Atmosphère reads it then,
    after the user picker some games show. Never presses A once an app is
    up: in hbmenu, A opens an NRO."""
    close_app(a)
    home_first_tile(a)
    for _ in range(min(steps, HOME_ROW)):
        a.call("PRESS", "RIGHT", 100)
        time.sleep(0.4)
    if steps >= HOME_ROW:
        a.call("PRESS", "A", 150)
        time.sleep(3)
        row, column = divmod(steps, GRID_COLUMNS)
        for key in ["DOWN"] * row + ["RIGHT"] * column:
            a.call("PRESS", key, 100)
            time.sleep(0.4)
    if hold_r:
        a.call("HOLD", "R")
        time.sleep(0.3)
    t = time.time()
    opened = None
    while time.time() - t < wait and not opened:
        a.call("PRESS", "A", 150)
        step = time.time()
        while time.time() - step < 1.5:
            try:
                opened = a.text("APP").split("\t")[1].strip().upper()
                break
            except (AgentError, IndexError):
                time.sleep(0.25)
    if hold_r:
        time.sleep(1.5)  # hbloader checks R as the process starts
        a.call("HOLD", "")
    return opened


def open_title(a, want, hold_r=False, tiles=12):
    """Opens the first HOME tile whose program id `want(id)` accepts. The
    tiles' order is the HOME menu's own (most recently played first), which
    no service here gives, so each tile is tried in turn: a wrong one is
    closed at once, while it still loads (before it writes anything). The
    one opened moves to the front; the ones after it keep their places."""
    for steps in range(tiles):
        got = open_tile(a, steps, hold_r)
        if got and want(got):
            return got
        if got:
            print(f"aberto {got} no ícone {steps}: não é o pedido, fechando", file=sys.stderr)
            close_app(a)
    return None


def takeover(a, host, wait=8.0):
    """Opens hbmenu as an application (full memory): a real game (id
    0100...) opened holding R. Atmosphère only takes over application ids;
    homebrew titles (0500..., like a port's NSP) just open."""
    return open_title(a, lambda t: t.startswith("01"), hold_r=True) is not None

def c_launch(a, args):
    """Opens a title as a normal app, confirming the user picker: the tile
    under the cursor plus --right, or with --title, the tile of that program
    id, found by the order APPS gives."""
    if args.title:
        want = args.title.upper()
        if app_running(a):
            sys.exit(f"há um aplicativo aberto ({a.text('APP').strip()}): feche antes")
        # APPS lists the titles in the HOME menu's own order, so the tile is
        # known and no other title is opened on the way.
        ids = [line.split("\t")[0].strip().upper() for line in a.text("APPS").splitlines()]
        if want not in ids:
            sys.exit(f"{want} não está instalado; nada foi aberto")
        got = open_tile(a, ids.index(want), wait=15)
        if got != want:
            sys.exit(f"abriu {got or 'nada'} em vez de {want}: veja a tela com 'shot'")
    elif not open_tile(a, args.right, wait=15):
        sys.exit("nenhum aplicativo abriu: veja a tela com 'shot'")
    print(a.text("APP"))

def c_takeover(a, args):
    if not takeover(a, a.host):
        sys.exit("nenhum aplicativo abriu: veja a tela com 'shot'")
    print(a.text("APP"))


NXLINK_STDIO_PORT = 28771


def nxlink_send(s, nro, remote_name, nro_args):
    """nxlink's upload, without its UDP discovery (sphaira does not answer
    it): name, size, one zlib stream in chunks, then the argv block."""
    import struct
    import zlib

    def send_i32(s, v):
        s.sendall(struct.pack("<i", v))

    def recv_i32(s):
        data = b""
        while len(data) < 4:
            c = s.recv(4 - len(data))
            if not c:
                raise AgentError("netloader closed the connection")
            data += c
        return struct.unpack("<i", data)[0]

    payload = Path(nro).read_bytes()
    name = remote_name.encode()
    # Name and size go together: the server answers once, after the size.
    send_i32(s, len(name))
    s.sendall(name)
    send_i32(s, len(payload))
    if recv_i32(s) != 0:
        raise AgentError("netloader refused the file (name or free space)")
    z = zlib.compressobj(6)

    def send_chunks(out):
        # The receiver reads at most 64 KiB per chunk.
        for i in range(0, len(out), 0x8000):
            part = out[i:i + 0x8000]
            send_i32(s, len(part))
            s.sendall(part)

    chunk = 16 * 1024
    for off in range(0, len(payload), chunk):
        send_chunks(z.compress(payload[off:off + chunk]))
    send_chunks(z.flush())
    if recv_i32(s) != 0:
        raise AgentError("netloader: transfer failed")
    # sphaira adds the "<host>_NXLINK_" marker for nxlinkStdio by itself.
    argv = [os.path.basename(remote_name)] + list(nro_args)
    block = b"".join(a.encode() + b"\0" for a in argv)
    send_i32(s, len(block))
    s.sendall(block)
    try:
        recv_i32(s)
    except (AgentError, OSError):
        pass
    s.close()


def nxlink_stdout(listener, seconds):
    """Prints what the NRO writes to stdout (libnx nxlinkStdio)."""
    listener.settimeout(seconds or None)
    try:
        conn, _ = listener.accept()
    except socket.timeout:
        print("(o NRO não conectou o stdout: ele chama nxlinkStdio()?)", file=sys.stderr)
        return
    conn.settimeout(None)
    deadline = time.time() + seconds if seconds else None
    while True:
        if deadline:
            conn.settimeout(max(0.1, deadline - time.time()))
        try:
            data = conn.recv(4096)
        except socket.timeout:
            break
        if not data:
            break
        sys.stdout.buffer.write(data)
        sys.stdout.flush()
    conn.close()


def connect_netloader(a, menu_wait, limit=25.0):
    """One connection to the netloader, kept: sphaira's server spins forever
    on a client that closes before sending the name, so its port is never
    probed. Refused connections are harmless and retried. The classic
    hbmenu only listens after Y (NetLoader)."""
    t = time.time()
    pressed_y = False
    while time.time() - t < limit:
        try:
            s = socket.create_connection((a.host, NETLOADER_PORT), timeout=2)
            s.settimeout(30)
            return s
        except OSError:
            pass
        if not pressed_y and time.time() - t > menu_wait:
            a.call("PRESS", "Y", 150)
            pressed_y = True
        time.sleep(0.5)
    return None


def run_nro(a, nro, nro_args=(), stdout=False, seconds=0.0, path=None, menu_wait=8.0, detach=False):
    if not takeover(a, a.host):
        sys.exit("o title takeover não abriu nada: veja a tela com 'shot'")
    s = connect_netloader(a, menu_wait)
    if not s:
        sys.exit("nenhum netloader na porta 28280")
    if detach:
        # The virtual controller's work memory belongs to the agent: hid
        # must let go of it before the agent process is killed, or hid (and
        # with it the whole UI) hangs.
        a.call("DETACH")
    listener = None
    if stdout:
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind(("0.0.0.0", NXLINK_STDIO_PORT))
        listener.listen(1)
    remote = path or f"/switch/{Path(nro).name}"
    nxlink_send(s, nro, remote, list(nro_args))
    print(f"{Path(nro).name} enviado e aberto", file=sys.stderr)
    if listener:
        nxlink_stdout(listener, seconds)
        listener.close()


def c_run(a, args):
    """Reopens the homebrew menu in title takeover (full memory) and sends
    the NRO over the nxlink protocol. With -s, the NRO's stdout comes back
    to this terminal."""
    run_nro(a, args.nro, args.nro_args, args.stdout, args.seconds, args.path, args.menu_wait)


def wait_agent(host, port, seconds=40.0):
    t = time.time()
    while time.time() - t < seconds:
        try:
            return Agent(host, port, timeout=10)
        except (OSError, AgentError):
            time.sleep(1.0)
    return None


def restart_agent(a, port):
    """Runs nxagent-restart.nro: it stops the agent and starts the ExeFS on
    the SD card. Then closes the homebrew menu left open."""
    if not RESTART_NRO.exists():
        sys.exit(f"falta {RESTART_NRO}: compile nxagent/restart")
    host = a.host
    run_nro(a, str(RESTART_NRO), stdout=True, seconds=15, path="/switch/nxagent/nxagent-restart.nro",
            detach=True)
    time.sleep(1.0)
    b = wait_agent(host, port)
    if not b:
        sys.exit("o agente não voltou: veja sdmc:/config/nxagent/agent.log pelo FTP")
    close_app(b)
    print(f"agente {b.version or '(sem login)'} no ar")
    return b


def c_update(a, args):
    """Sends a new build of the agent and restarts it (no reboot)."""
    nsp = Path(args.nsp) if args.nsp else NSP_BUILD
    a.put(str(nsp), f"{CONTENTS}/exefs.nsp")
    a.put_bytes(b"", f"{CONTENTS}/flags/boot2.flag")
    print(f"{nsp.name} enviado")
    if args.reboot:
        a.call("REBOOT")
        return
    if not args.no_restart:
        restart_agent(a, args.port).close()


def c_restart(a, args):
    restart_agent(a, args.port).close()


def c_rekey(a, args):
    """New random key: written to the console, then to nxagent/key.txt (the
    old one kept as key.txt.old), then the agent restarts to load it."""
    key = secrets.token_hex(32)
    a.put_bytes((key + "\n").encode(), CONSOLE_KEY)
    if KEY_FILE.exists():
        KEY_FILE.replace(KEY_FILE.with_suffix(".txt.old"))
    KEY_FILE.write_text(key + "\n")
    print(f"chave nova em {KEY_FILE} e {CONSOLE_KEY}")
    if not args.no_restart:
        restart_agent(a, args.port).close()


def local_ip_for(host):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect((host, 9))
        return s.getsockname()[0]


def ip_in(ip, rule):
    import ipaddress
    try:
        return ipaddress.ip_address(ip) in ipaddress.ip_network(rule, strict=False)
    except ValueError:
        return False


def c_allow(a, args):
    """allow: who may connect over the network (read on every connection)."""
    if args.action == "show":
        try:
            print(a.text("GET", CONSOLE_ALLOW), end="")
        except AgentError:
            print("(sem lista: qualquer endereço pode tentar o login)")
        return
    if args.action == "clear":
        try:
            a.call("RM", CONSOLE_ALLOW)
        except AgentError:
            pass
        print("lista removida: qualquer endereço pode tentar o login")
        return
    if not args.rules:
        sys.exit("allow set precisa de endereços ou redes (ex.: 192.168.15.0/24)")
    me = local_ip_for(a.host)
    if not any(ip_in(me, r) for r in args.rules) and not args.force:
        sys.exit(f"este PC ({me}) ficaria de fora; inclua-o ou use --force")
    a.put_bytes(("\n".join(args.rules) + "\n").encode(), CONSOLE_ALLOW)
    print("permitidos: " + ", ".join(args.rules))


def c_usb(a, args):
    print(a.text("USB", args.state))


def c_install(a, args):
    """Streams a NSP into the console (nothing staged on the SD card)."""
    t = time.time()
    out = a.install(args.nsp, "nand" if args.nand else "sd", progress=progress_bar)
    size = os.path.getsize(args.nsp)
    print(f"instalado em {time.time() - t:.0f} s ({size / max(time.time() - t, 1e-3) / 1048576:.1f} MB/s)")
    for line in out.decode().splitlines():
        tid, ver, kind, count = line.split("\t")
        print(f"  {tid}  v{ver}  {kind}  {count} conteúdos")


def c_installfile(a, args):
    a.link.settimeout(3600)
    out = a.text("INSTALLFILE", sd(args.path), "nand" if args.nand else "sd")
    print(out, end="")


def c_bootstrap(host, args):
    """First install, through an FTP server already on the console (DBI)."""
    nsp = Path(args.nsp) if args.nsp else NSP_BUILD
    ftp = ftplib.FTP()
    ftp.connect(host, args.ftp_port, timeout=30)
    ftp.login()
    base = f"/atmosphere/contents/{PROGRAM_ID}"
    for d in ("/atmosphere/contents", base, base + "/flags"):
        try:
            ftp.mkd(d)
        except ftplib.error_perm:
            pass
    with open(nsp, "rb") as f:
        ftp.storbinary(f"STOR {base}/exefs.nsp", f)
    ftp.storbinary(f"STOR {base}/flags/boot2.flag", io.BytesIO(b""))
    # The login key: made here, so the PC has it before the agent first runs.
    if not KEY_FILE.exists():
        KEY_FILE.write_text(secrets.token_hex(32) + "\n")
    for d in ("/config", "/config/nxagent"):
        try:
            ftp.mkd(d)
        except ftplib.error_perm:
            pass
    ftp.storbinary("STOR /config/nxagent/key", io.BytesIO(KEY_FILE.read_bytes()))
    ftp.quit()
    print(f"instalado em sdmc:{base}, chave em {KEY_FILE}. Reinicie o console para o agente subir.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--host")
    p.add_argument("--port", type=int, default=PORT)
    p.add_argument("--usb", action="store_true", help="falar pelo cabo USB em vez da rede")
    sub = p.add_subparsers(dest="cmd", required=True)

    def add(name, fn, help_text):
        s = sub.add_parser(name, help=help_text)
        s.set_defaults(fn=fn)
        return s

    add("info", c_info, "versões, app aberto, memória do agente")
    add("ls", c_ls, "listar pasta").add_argument("path")
    add("stat", c_stat, "tipo e tamanho").add_argument("path")
    s = add("get", c_get, "baixar arquivo ('-' para stdout)")
    s.add_argument("remote")
    s.add_argument("local", nargs="?")
    s.add_argument("--offset", type=int, default=0)
    s.add_argument("--length", type=int, default=0)
    s = add("put", c_put, "enviar arquivo (remoto terminando em / mantém o nome)")
    s.add_argument("local")
    s.add_argument("remote")
    add("rm", c_rm, "apagar arquivo ou pasta (recursivo)").add_argument("path")
    add("mkdir", c_mkdir, "criar pasta (com as de cima)").add_argument("path")
    s = add("mv", c_mv, "mover ou renomear")
    s.add_argument("src")
    s.add_argument("dst")
    add("df", c_df, "espaço livre").add_argument("device", nargs="?", default="sdmc")
    add("mount", c_mount, "montar partição da NAND: user, system, safe, prodinfof").add_argument("partition")
    add("umount", c_umount, "desmontar partição").add_argument("partition")
    add("ps", c_ps, "processos: pid, program id")
    add("app", c_app, "aplicativo aberto")
    add("close", c_close, "fechar o aplicativo aberto (HOME, X, A)")
    add("killapp", c_killapp, "encerrar o aplicativo à força (o sistema mostra erro)")
    add("kill", c_kill, "encerrar um processo").add_argument("pid")
    add("apps", c_apps, "títulos instalados")
    add("uninstall", c_uninstall, "desinstalar um título (program id em hex)").add_argument("program_id")
    add("shot", c_shot, "capturar a tela (JPEG)").add_argument("out", nargs="?")
    s = add("press", c_press, "apertar botões: A B X Y L R ZL ZR PLUS MINUS UP DOWN LEFT RIGHT HOME CAPTURE LSTICK RSTICK; 'R+A' junto")
    s.add_argument("buttons", nargs="+")
    s.add_argument("--ms", type=int, default=100)
    s.add_argument("--gap", type=int, default=150, help="ms entre apertos")
    add("hold", c_hold, "segurar botões (vazio solta)").add_argument("buttons", nargs="?")
    s = add("stick", c_stick, "analógico L|R x y (-32767..32767)")
    s.add_argument("side")
    s.add_argument("x", type=int)
    s.add_argument("y", type=int)
    add("detach", c_detach, "desconectar o controle virtual")
    add("reboot", c_reboot, "reiniciar o console")
    add("shutdown", c_shutdown, "desligar o console")
    s = add("tail", c_tail, "acompanhar um arquivo que cresce")
    s.add_argument("path")
    s.add_argument("--all", action="store_true", help="desde o começo")
    s.add_argument("--bytes", type=int, default=4096)
    s.add_argument("--interval", type=float, default=0.5)
    s.add_argument("--seconds", type=float, default=0)
    s = add("launch", c_launch, "abrir o jogo selecionado na tela inicial (o 1o é o último instalado/jogado)")
    s.add_argument("--right", type=int, default=0, help="ícones à direita do primeiro")
    s.add_argument("--title", help="program id: abre o ícone desse título")
    add("takeover", c_takeover, "abrir o hbmenu como aplicativo (segurando R no último jogo)")
    s = add("run", c_run, "abrir um NRO como aplicativo via hbmenu + nxlink")
    s.add_argument("nro")
    s.add_argument("nro_args", nargs="*")
    s.add_argument("-s", "--stdout", action="store_true", help="trazer o stdout do NRO")
    s.add_argument("-p", "--path", help="onde o hbmenu grava o NRO (ex.: /switch/jogo/jogo.nro)")
    s.add_argument("--menu-wait", type=float, default=8.0, help="s até apertar Y (hbmenu clássico)")
    s.add_argument("--seconds", type=float, default=0, help="parar de ler o stdout depois de N s")
    s = add("update", c_update, "enviar uma build nova do agente e reiniciá-lo")
    s.add_argument("--nsp")
    s.add_argument("--reboot", action="store_true", help="reiniciar o console em vez do agente")
    s.add_argument("--no-restart", action="store_true")
    add("restart", c_restart, "reiniciar o agente (sem reiniciar o console)")
    s = add("rekey", c_rekey, "gerar uma chave de login nova")
    s.add_argument("--no-restart", action="store_true")
    s = add("allow", c_allow, "quem pode conectar pela rede: show, set <ip|rede>..., clear")
    s.add_argument("action", choices=["show", "set", "clear"])
    s.add_argument("rules", nargs="*")
    s.add_argument("--force", action="store_true")
    add("usb", c_usb, "transporte USB: on, off, status").add_argument("state", choices=["on", "off", "status"])
    s = add("install", c_install, "instalar um NSP (enviado direto, sem passar pelo SD)")
    s.add_argument("nsp")
    s.add_argument("--nand", action="store_true", help="na memória interna, em vez do SD")
    s = add("installfile", c_installfile, "instalar um NSP que já está no SD")
    s.add_argument("path")
    s.add_argument("--nand", action="store_true")
    s = add("bootstrap", None, "primeira instalação pelo FTP do DBI")
    s.add_argument("--nsp")
    s.add_argument("--ftp-port", type=int, default=5000)

    args = p.parse_args()
    host = resolve_host(args.host)
    if args.cmd == "bootstrap":
        c_bootstrap(host, args)
        return
    try:
        a = Agent(host, args.port, usb=args.usb)
    except OSError as e:
        sys.exit(f"sem conexão com o agente em {host}:{args.port}: {e}")
    except AgentError as e:
        sys.exit(f"login: {e}")
    try:
        args.fn(a, args)
    except AgentError as e:
        sys.exit(f"erro: {e}")
    except KeyboardInterrupt:
        pass
    finally:
        try:
            a.close()
        except OSError:
            pass


if __name__ == "__main__":
    main()
