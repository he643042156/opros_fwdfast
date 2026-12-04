#!/usr/bin/env python3
"""Keep the QEMU serial socket open for the whole RouterOS boot; also relay
bytes written to a FIFO into the guest serial input.

RouterOS sermgr kills its services when the console hangs up, so the guest
needs a client attached from the moment it starts.  Input side: the named
pipe (argv[3]) is polled non-blocking; anything written there is sent to the
serial socket, giving the harness a serial-console channel without a second
connection.
"""
import os
import select
import socket
import sys
import time

sock_path, out_path = sys.argv[1], sys.argv[2]
fifo_path = sys.argv[3] if len(sys.argv) > 3 else None

s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
for _ in range(600):
    try:
        s.connect(sock_path)
        break
    except OSError:
        time.sleep(0.1)
else:
    sys.exit("serial socket never appeared")

fifo = None
if fifo_path:
    if not os.path.exists(fifo_path):
        os.mkfifo(fifo_path, 0o600)
    # O_RDWR on a FIFO never blocks and keeps both ends open.
    fifo = os.open(fifo_path, os.O_RDWR | os.O_NONBLOCK)

with open(out_path, "ab", buffering=0) as out:
    while True:
        watch = [s] + ([fifo] if fifo is not None else [])
        r, _, _ = select.select(watch, [], [], 1.0)
        if not r:
            continue
        if s in r:
            try:
                data = s.recv(65536)
            except OSError:
                break
            if not data:
                break
            out.write(data)
        if fifo is not None and fifo in r:
            try:
                chunk = os.read(fifo, 4096)
            except OSError:
                chunk = b""
            if chunk:
                try:
                    s.sendall(chunk)
                except OSError:
                    break
