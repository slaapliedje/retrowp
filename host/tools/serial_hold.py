#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""serial_hold.py UPSTREAM LISTEN -- hold one connection to an emulator's
TCP serial port (127.0.0.1:UPSTREAM) open for as long as this runs, and
relay it to one client at a time on 127.0.0.1:LISTEN.

Amiberry drops the port's carrier (DCD) whenever its TCP client goes. On
AMIX that hangs the line up: the shell logged in there dies, init
restarts ttymon, ttymon is hung up again while nobody is connected, and
after enough of that in a short time init gives up on the line ("Command
is respawning too rapidly") and nothing answers it for minutes. Holding
the connection keeps the carrier up, so the shell lives from one
client to the next (unix_ci.py's serial login finds it at its prompt).

What the machine writes while no client is connected is thrown away.
"""
import select
import socket
import sys
import time


def main(argv):
    if len(argv) != 2:
        sys.exit('usage: serial_hold.py UPSTREAM LISTEN')
    up_port, listen_port = int(argv[0]), int(argv[1])
    lsock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    lsock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    lsock.bind(('127.0.0.1', listen_port))
    lsock.listen(1)
    up = None
    while up is None:
        try:
            up = socket.create_connection(('127.0.0.1', up_port), timeout=5)
        except OSError:
            time.sleep(1)
    up.settimeout(None)
    print('serial_hold: holding %d, relaying on %d' % (up_port, listen_port), flush=True)
    client = None
    while True:
        socks = [up, lsock] + ([client] if client else [])
        r, _, _ = select.select(socks, [], [])
        if lsock in r:
            new, _ = lsock.accept()
            if client:          # the newer client wins, as with one port
                client.close()
            client = new
        if up in r:
            d = up.recv(4096)
            if not d:
                print('serial_hold: the emulator closed the port', flush=True)
                return 1
            if client:
                try:
                    client.sendall(d)
                except OSError:
                    client.close()
                    client = None
        if client and client in r:
            try:
                d = client.recv(4096)
            except OSError:
                d = b''
            if d:
                up.sendall(d)
            else:
                client.close()
                client = None


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
