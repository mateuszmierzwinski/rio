#!/usr/bin/env python3
"""Run a board tool as if this laptop were on the board's home network.

    tools/hil/at_home.py <command> [argument...]
    tools/hil/at_home.py tools/linux/boot_board.sh linux
    RIO_HIL_WRAP=tools/hil/at_home.py ./gen_goregress.sh

Away from home, the board (192.168.86.20), its bridge (.29) and the image
server (.119) are reached only through the workstation's VPN address. Every
board tool names the home addresses, so instead of teaching each one a second
way in, the command runs in a private network namespace (no root needed)
where those addresses exist on the loopback device, and a relay carries each
connection over one SSH session to the workstation. Host keys are still
checked by the tools themselves, against the names they always used.

It is also a guard: outside the namespace 192.168.86.x is whatever the
current network routes it to, and a relay command must never reach a
stranger's machine. Inside it, only the endpoints below exist: no internet
and no Bazel server either, so build first and wrap only the tool.

RIO_WORKSTATION overrides the workstation's login. Like the rest of the board
harness this is an external instrument (kernel/CLAUDE.md, "No Python").
"""
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time

WORKSTATION = os.environ.get("RIO_WORKSTATION", "mmierzwinski@10.9.0.20")
SSH = ["ssh", "-o", "BatchMode=yes", "-o", "HostKeyAlias=192.168.86.119",
       "-o", "StrictHostKeyChecking=yes"]

# (address the tools use, port, where the workstation finds it)
ENDPOINTS = [
    ("192.168.86.20", 22, "192.168.86.20"),      # the board: sshd
    ("192.168.86.20", 8088, "192.168.86.20"),    # statsd
    ("192.168.86.20", 9910, "192.168.86.20"),    # qmcd
    ("192.168.86.29", 2323, "192.168.86.29"),    # the bridge: console
    ("192.168.86.29", 4242, "192.168.86.29"),    # the bridge: power relay
    ("192.168.86.119", 22, "127.0.0.1"),         # the workstation itself
    ("192.168.86.119", 8780, "127.0.0.1"),       # its image server
]


def sock_path(directory, address, port):
    return os.path.join(directory, f"{address}.{port}")


def pump(src, dst):
    """Copies src to dst until it ends, then closes dst's sending side."""
    try:
        while True:
            data = src.recv(65536)
            if not data:
                break
            dst.sendall(data)
    except OSError:
        pass
    try:
        dst.shutdown(socket.SHUT_WR)
    except OSError:
        pass


def serve(client, path):
    """Joins one accepted connection to the tunnel's socket."""
    with client, socket.socket(socket.AF_UNIX) as far:
        try:
            far.connect(path)
        except OSError as e:
            print(f"at_home: {path}: {e}", file=sys.stderr)
            return
        back = threading.Thread(target=pump, args=(far, client), daemon=True)
        back.start()
        pump(client, far)
        back.join()


def listen(directory, address, port):
    """Accepts on a home address for as long as the command runs."""
    path = sock_path(directory, address, port)
    server = socket.create_server((address, port))
    while True:
        client, _ = server.accept()
        threading.Thread(target=serve, args=(client, path), daemon=True).start()


def ssh_shims(directory):
    """ssh and scp that read the user's own configuration only.

    In the namespace root's files look like nobody's, and ssh refuses to
    start over /etc/ssh/ssh_config.d's ownership. The tools call plain `ssh`,
    so the shims go first on their PATH."""
    shims = os.path.join(directory, "bin")
    os.mkdir(shims)
    config = os.path.expanduser("~/.ssh/config")
    config = config if os.path.exists(config) else "/dev/null"
    for name in ("ssh", "scp"):
        path = os.path.join(shims, name)
        with open(path, "w", encoding="ascii") as f:
            f.write(f'#!/bin/sh\nexec /usr/bin/{name} -F "{config}" "$@"\n')
        os.chmod(path, 0o755)
    return shims


def inside(directory, command):
    """In the namespace: the home addresses, the relays, then the command."""
    subprocess.run(["ip", "link", "set", "lo", "up"], check=True)
    for address in sorted({e[0] for e in ENDPOINTS}):
        subprocess.run(["ip", "addr", "add", f"{address}/32", "dev", "lo"], check=True)
    for address, port, _ in ENDPOINTS:
        threading.Thread(target=listen, args=(directory, address, port), daemon=True).start()
    time.sleep(0.2)  # the listeners bind
    env = dict(os.environ, PATH=ssh_shims(directory) + ":" + os.environ["PATH"])
    return subprocess.run(command, check=False, env=env).returncode


def open_tunnel(directory):
    """One SSH session forwarding a local socket per endpoint; None if it fails."""
    forwards = []
    for address, port, target in ENDPOINTS:
        forwards += ["-L", f"{sock_path(directory, address, port)}:{target}:{port}"]
    tunnel = subprocess.Popen(SSH + ["-N", "-o", "ExitOnForwardFailure=yes",
                                     "-o", "ServerAliveInterval=15", *forwards, WORKSTATION],
                              stdin=subprocess.DEVNULL)
    last = sock_path(directory, *ENDPOINTS[-1][:2])
    for _ in range(150):
        if os.path.exists(last):
            return tunnel
        if tunnel.poll() is not None:
            return None
        time.sleep(0.2)
    tunnel.terminate()
    return None


def main():
    if len(sys.argv) > 3 and sys.argv[1] == "--inside":
        sys.exit(inside(sys.argv[2], sys.argv[3:]))
    if len(sys.argv) < 2 or sys.argv[1].startswith("-"):
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    with tempfile.TemporaryDirectory(prefix="rio-home.") as directory:
        tunnel = open_tunnel(directory)
        if tunnel is None:
            sys.exit(f"at_home: no tunnel to {WORKSTATION}")
        try:
            rc = subprocess.run(["unshare", "--map-current-user", "--net", "--keep-caps",
                                 sys.executable, os.path.abspath(__file__), "--inside",
                                 directory, *sys.argv[1:]], check=False).returncode
        finally:
            tunnel.terminate()
            tunnel.wait()
    sys.exit(rc)


if __name__ == "__main__":
    main()
