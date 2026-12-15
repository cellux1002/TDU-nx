#!/usr/bin/env python3
"""Tiny TCP relay used by scripts/push.sh.

Docker Desktop's default network cannot reach the LAN (and its
"host networking" option wants a Docker account sign-in), so push.sh runs
this on the Mac and points the container's nxlink at host.docker.internal.

    lan-relay.py <listen-port> <target-host> <target-port>
"""
import socket
import sys
import threading


def pipe(src, dst, label):
    total = 0
    try:
        while True:
            data = src.recv(65536)
            if not data:
                break
            dst.sendall(data)
            total += len(data)
    except OSError as e:
        print("relay: %s error: %s (after %d bytes)" % (label, e, total), flush=True)
    finally:
        print("relay: %s ended, %d bytes" % (label, total), flush=True)
        try:
            dst.shutdown(socket.SHUT_WR)  # propagate EOF one-way only
        except OSError:
            pass


def main():
    lport = int(sys.argv[1]) if len(sys.argv) > 1 else 28280
    thost = sys.argv[2] if len(sys.argv) > 2 else "192.168.0.28"
    tport = int(sys.argv[3]) if len(sys.argv) > 3 else 28280

    ls = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    ls.bind(("0.0.0.0", lport))
    ls.listen(5)
    print("relay: 0.0.0.0:%d -> %s:%d" % (lport, thost, tport), flush=True)

    while True:
        client, caddr = ls.accept()
        print("relay: conn from %s" % (caddr,), flush=True)
        try:
            target = socket.create_connection((thost, tport), timeout=5)
            target.settimeout(None)  # timeout only for connect — recv must block
        except OSError as e:
            print("relay: connect failed: %s" % e, flush=True)
            client.close()
            continue
        threading.Thread(target=pipe, args=(client, target, "c->s"), daemon=True).start()
        threading.Thread(target=pipe, args=(target, client, "s->c"), daemon=True).start()


if __name__ == "__main__":
    main()
