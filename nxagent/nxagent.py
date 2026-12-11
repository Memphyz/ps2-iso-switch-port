#!/usr/bin/env python3
"""PC side of nxagent: drives the console over TCP (docs/guia/12-agente.md).

Host: --host, else NXAGENT_HOST, else the first line of nxagent/host.txt.
"""

import argparse
import ftplib
import io
import os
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
CONTENTS = f"sdmc:/atmosphere/contents/{PROGRAM_ID}"


class AgentError(Exception):
    pass


class Agent:
    def __init__(self, host, port=PORT, timeout=30.0):
        self.host = host
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.rfile = self.sock.makefile("rb")

    def close(self):
        self.rfile.close()
        self.sock.close()

    def _send_line(self, *fields):
        for f in fields:
            if "\t" in str(f) or "\n" in str(f):
                raise AgentError(f"tab or newline in argument: {f!r}")
        self.sock.sendall(("\t".join(str(f) for f in fields) + "\n").encode())

    def _read_reply(self, sink=None, progress=None):
        head = self.rfile.readline()
        if not head:
            raise AgentError("connection closed")
        head = head.decode(errors="replace").rstrip("\n")
        if head.startswith("ERR"):
            raise AgentError(head[4:])
        if not head.startswith("OK "):
            raise AgentError(f"bad reply: {head!r}")
        size = int(head[3:])
        if sink is None:
            data = self.rfile.read(size)
            if len(data) != size:
                raise AgentError("short reply")
            return data
        left = size
        while left:
            chunk = self.rfile.read(min(left, 1 << 16))
            if not chunk:
                raise AgentError("short reply")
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

    def put(self, local, remote, progress=None):
        size = os.path.getsize(local)
        self._send_line("PUT", remote, size)
        sent = 0
        with open(local, "rb") as f:
            while True:
                chunk = f.read(1 << 16)
                if not chunk:
                    break
                self.sock.sendall(chunk)
                sent += len(chunk)
                if progress:
                    progress(sent, size)
        return self._read_reply()

    def put_bytes(self, data, remote):
        self._send_line("PUT", remote, len(data))
        self.sock.sendall(data)
        return self._read_reply()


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


def takeover(a, host, wait=8.0):
    """Closes the open app and reopens the last-played one holding R, so
    Atmosphère's hbloader opens hbmenu as an application (full memory)."""
    close_app(a)
    # On the HOME menu the cursor sits on the last app: hold R, press A.
    # Atmosphère reads R when the process is created, which comes after the
    # user picker some games show: keep R down and confirm with A until an
    # app is up. Never press A once it is: in hbmenu, A opens an NRO.
    a.call("HOLD", "R")
    time.sleep(0.3)
    t = time.time()
    opened = False
    while time.time() - t < wait:
        a.call("PRESS", "A", 150)
        step = time.time()
        while time.time() - step < 1.5:
            try:
                a.text("APP")
                opened = True
                break
            except AgentError:
                time.sleep(0.25)
        if opened:
            break
    time.sleep(1.5)  # hbloader checks R as the process starts
    a.call("HOLD", "")
    return opened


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


def c_run(a, args):
    """Reopens the homebrew menu in title takeover (full memory) and sends
    the NRO over the nxlink protocol. With -s, the NRO's stdout comes back
    to this terminal."""
    if not takeover(a, a.host):
        sys.exit("o title takeover não abriu nada: veja a tela com 'shot'")
    s = connect_netloader(a, args.menu_wait)
    if not s:
        sys.exit("nenhum netloader na porta 28280")
    listener = None
    if args.stdout:
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind(("0.0.0.0", NXLINK_STDIO_PORT))
        listener.listen(1)
    remote = args.path or f"/switch/{Path(args.nro).name}"
    nxlink_send(s, args.nro, remote, args.nro_args)
    print(f"{Path(args.nro).name} enviado e aberto", file=sys.stderr)
    if listener:
        nxlink_stdout(listener, args.seconds)
        listener.close()


def c_update(a, args):
    """Sends a new build of the agent; it runs from the next boot."""
    nsp = Path(args.nsp) if args.nsp else NSP_BUILD
    a.put(str(nsp), f"{CONTENTS}/exefs.nsp")
    a.put_bytes(b"", f"{CONTENTS}/flags/boot2.flag")
    print(f"{nsp.name} enviado. Reinicie (reboot) para carregar.")
    if args.reboot:
        a.call("REBOOT")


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
    ftp.quit()
    print(f"instalado em sdmc:{base}. Reinicie o console para o agente subir.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--host")
    p.add_argument("--port", type=int, default=PORT)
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
    add("takeover", c_takeover, "abrir o hbmenu como aplicativo (segurando R no último jogo)")
    s = add("run", c_run, "abrir um NRO como aplicativo via hbmenu + nxlink")
    s.add_argument("nro")
    s.add_argument("nro_args", nargs="*")
    s.add_argument("-s", "--stdout", action="store_true", help="trazer o stdout do NRO")
    s.add_argument("-p", "--path", help="onde o hbmenu grava o NRO (ex.: /switch/jogo/jogo.nro)")
    s.add_argument("--menu-wait", type=float, default=8.0, help="s até apertar Y (hbmenu clássico)")
    s.add_argument("--seconds", type=float, default=0, help="parar de ler o stdout depois de N s")
    s = add("update", c_update, "enviar uma build nova do agente")
    s.add_argument("--nsp")
    s.add_argument("--reboot", action="store_true")
    s = add("bootstrap", None, "primeira instalação pelo FTP do DBI")
    s.add_argument("--nsp")
    s.add_argument("--ftp-port", type=int, default=5000)

    args = p.parse_args()
    host = resolve_host(args.host)
    if args.cmd == "bootstrap":
        c_bootstrap(host, args)
        return
    try:
        a = Agent(host, args.port)
    except OSError as e:
        sys.exit(f"sem conexão com o agente em {host}:{args.port}: {e}")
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
