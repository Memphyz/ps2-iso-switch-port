"""Receive Ghost Rider's log over TCP (GOW_LOG_HOST in sdmc:/switch/ghostrider/env.txt).

    py switch/ghostrider/tools/log_listen.py <out file> [seconds]

Listens on port 28771 (nxlink's), takes connections one after another
(one per game launch) and appends what arrives to the file until the time
runs out. Read the file while it grows.
"""
import socket
import sys
import time

out = sys.argv[1]
seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 3600
end = time.time() + seconds
listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
listener.bind(("0.0.0.0", 28771))
listener.listen(1)
listener.settimeout(1.0)
with open(out, "ab", buffering=0) as log:
    while time.time() < end:
        try:
            conn, peer = listener.accept()
        except socket.timeout:
            continue
        log.write(f"\n=== connection from {peer[0]} at {time.strftime('%H:%M:%S')} ===\n".encode())
        conn.settimeout(1.0)
        while time.time() < end:
            try:
                data = conn.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                break
            if not data:
                break
            log.write(data)
        conn.close()
