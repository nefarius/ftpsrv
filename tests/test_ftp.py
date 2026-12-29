#!/usr/bin/env python3
"""End-to-end FTP protocol checks against a host ftpsrv build."""

from __future__ import annotations

import os
import re
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ELF = ROOT / "ftpsrv-posix.elf"


class Ftp:
    def __init__(self, host: str, port: int, timeout: float = 5.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(timeout)
        self.host = host
        self.greet = self.reply()

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass

    def send(self, line: str) -> None:
        self.sock.sendall((line + "\r\n").encode())

    def reply(self) -> str:
        buf = b""
        while True:
            chunk = b""
            while not chunk.endswith(b"\n"):
                piece = self.sock.recv(1)
                if not piece:
                    return buf.decode("utf-8", "replace")
                chunk += piece
            buf += chunk
            if len(chunk) >= 4 and chunk[3:4] == b" ":
                return buf.decode("utf-8", "replace")

    def cmd(self, line: str) -> str:
        self.send(line)
        return self.reply()

    def pasv(self) -> socket.socket:
        reply = self.cmd("PASV")
        match = re.search(r"\((\d+),(\d+),(\d+),(\d+),(\d+),(\d+)\)", reply)
        if not match:
            raise AssertionError(f"PASV failed: {reply!r}")
        port = (int(match.group(5)) << 8) | int(match.group(6))
        return socket.create_connection((self.host, port), timeout=5)

    def epsv(self) -> socket.socket:
        reply = self.cmd("EPSV")
        match = re.search(r"\(\|\|\|(\d+)\|\)", reply)
        if not match:
            raise AssertionError(f"EPSV failed: {reply!r}")
        return socket.create_connection((self.host, int(match.group(1))), timeout=5)


def expect(reply: str, prefix: str, name: str) -> None:
    if not reply.startswith(prefix):
        raise AssertionError(f"{name}: expected {prefix!r}, got {reply!r}")
    print(f"  [PASS] {name}")


def start_server(port: int) -> subprocess.Popen:
    log = open(ROOT / "tests" / "ftpsrv-host.log", "w")
    proc = subprocess.Popen(
        [str(ELF), "-p", str(port), "-l"],
        stdout=log,
        stderr=log,
    )
    deadline = time.time() + 5
    while time.time() < deadline:
        try:
            sock = socket.create_connection(("127.0.0.1", port), timeout=0.2)
            sock.close()
            return proc
        except OSError:
            if proc.poll() is not None:
                raise RuntimeError("ftpsrv exited before accepting connections")
            time.sleep(0.05)
    proc.kill()
    raise RuntimeError("ftpsrv did not start")


def pick_port() -> int:
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def transfer_download(ftp: Ftp, command: str) -> bytes:
    data_sock = ftp.pasv()
    ftp.send(command)
    expect(ftp.reply(), "150", command)
    data = b""
    while True:
        chunk = data_sock.recv(4096)
        if not chunk:
            break
        data += chunk
    data_sock.close()
    expect(ftp.reply(), "226", command + " complete")
    return data


def transfer_upload(ftp: Ftp, command: str, payload: bytes) -> None:
    data_sock = ftp.pasv()
    ftp.send(command)
    expect(ftp.reply(), "150", command)
    data_sock.sendall(payload)
    data_sock.close()
    expect(ftp.reply(), "226", command + " complete")


def abort_listing(ftp: Ftp, command: str) -> None:
    data_sock = ftp.pasv()
    ftp.send(command)
    expect(ftp.reply(), "150", command + " start")
    ftp.sock.settimeout(0.5)
    try:
        ftp.sock.recv(16, socket.MSG_PEEK)
        raise AssertionError(f"{command}: listing finished before the data socket stalled")
    except socket.timeout:
        pass
    data_sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
    data_sock.close()
    ftp.sock.settimeout(5)
    expect(ftp.reply(), "426", command + " data abort")
    expect(ftp.cmd("NOOP"), "200", "control session survives " + command + " abort")


def main() -> int:
    if not ELF.exists():
        subprocess.check_call(["make", "-f", "Makefile.linux", "all"], cwd=ROOT)

    work = Path(tempfile.mkdtemp(prefix="ftpsrv-test-"))
    (work / "hello.txt").write_text("hello")
    (work / "dir").mkdir()
    port = pick_port()
    proc = start_server(port)
    failures = 0

    def check(cond: bool, name: str) -> None:
        nonlocal failures
        if cond:
            print(f"  [PASS] {name}")
        else:
            print(f"  [FAIL] {name}")
            failures += 1

    try:
        ftp = Ftp("127.0.0.1", port)
        check(ftp.greet.startswith("220"), "greeting")
        expect(ftp.cmd("USER anonymous"), "230", "USER")
        expect(ftp.cmd("PASS x"), "230", "PASS")
        feat = ftp.cmd("FEAT")
        check("MLST" in feat and "SIZE" in feat and "UTF8" in feat, "FEAT lists MLST/SIZE/UTF8")
        expect(ftp.cmd("SYST"), "215", "SYST")
        expect(ftp.cmd("NOOP"), "200", "NOOP")
        expect(ftp.cmd("TYPE I"), "200", "TYPE I")
        expect(ftp.cmd("TYPE L"), "200", "TYPE L")
        expect(ftp.cmd("TYPE l 8"), "200", "TYPE l 8")
        expect(ftp.cmd("TYPE X"), "501", "TYPE rejects invalid mode")
        expect(ftp.cmd("SELF OFF"), "200", "SELF OFF")
        expect(ftp.cmd("SELF ON"), "200", "SELF ON")
        expect(ftp.cmd("SELF"), "200", "SELF toggle")
        expect(ftp.cmd("SELF ON"), "200", "SELF ON restore")
        expect(ftp.cmd("OPTS UTF8 ON"), "200", "OPTS UTF8 ON")
        expect(ftp.cmd(f"CWD {work}"), "250", "CWD")
        expect(ftp.cmd("PWD"), "257", "PWD")
        expect(ftp.cmd("CDUP"), "250", "CDUP")
        expect(ftp.cmd(f"CWD {work}"), "250", "CWD back")

        listing = transfer_download(ftp, "MLSD").decode()
        check("hello.txt" in listing, "MLSD lists hello.txt")
        check("type=cdir" in listing and " ." in listing, "MLSD marks . as cdir")
        check("type=pdir" in listing and " .." in listing, "MLSD marks .. as pdir")
        listing = transfer_download(ftp, "MLSD dir").decode()
        check("type=" in listing, "MLSD accepts a path argument")
        listing = transfer_download(ftp, "LIST").decode()
        check("hello.txt" in listing, "LIST lists hello.txt")

        bulk = work / "bulk"
        bulk.mkdir()
        # Long names push the listing past typical TCP send/receive buffers so an
        # unread data socket stalls instead of absorbing the whole transfer.
        pad = "n" * 180
        for i in range(50000):
            (bulk / f"{i:05d}-{pad}.txt").write_text("x")
        abort_listing(ftp, "LIST bulk")
        abort_listing(ftp, "MLSD bulk")
        expect(ftp.cmd("MLST hello.txt"), "250", "MLST")
        expect(ftp.cmd("MLST"), "250", "MLST without a path uses cwd")
        expect(ftp.cmd("MDTM hello.txt"), "213", "MDTM")
        expect(ftp.cmd("SIZE hello.txt"), "213", "SIZE")

        transfer_upload(ftp, "STOR uploaded.txt", b"abcdef")
        check((work / "uploaded.txt").read_bytes() == b"abcdef", "STOR wrote uploaded.txt")
        check(transfer_download(ftp, "RETR uploaded.txt") == b"abcdef", "RETR uploaded.txt")
        expect(ftp.cmd("REST -1"), "501", "negative REST")
        ftp.cmd("REST 99")
        data_sock = ftp.pasv()
        ftp.send("RETR uploaded.txt")
        expect(ftp.reply(), "550", "REST past EOF")
        data_sock.close()

        transfer_upload(ftp, "APPE uploaded.txt", b"XYZ")
        check((work / "uploaded.txt").read_bytes() == b"abcdefXYZ", "APPE appended")

        expect(ftp.cmd("RNTO nowhere"), "503", "RNTO without RNFR")
        expect(ftp.cmd("RNFR uploaded.txt"), "350", "RNFR")
        expect(ftp.cmd("RNTO renamed.txt"), "250", "RNTO")
        expect(ftp.cmd("RNTO again.txt"), "503", "stale RNTO")
        check((work / "renamed.txt").exists(), "rename created renamed.txt")

        expect(ftp.cmd("MKD nested"), "257", "MKD")
        expect(ftp.cmd("RMD nested"), "250", "RMD")
        expect(ftp.cmd("CHMOD 644 renamed.txt"), "200", "CHMOD")
        expect(ftp.cmd("DELE renamed.txt"), "250", "DELE")

        data_sock = ftp.pasv()
        ftp.send("RETR dir")
        expect(ftp.reply(), "550", "RETR directory rejected")
        data_sock.close()

        fifo = work / "pipe"
        os.mkfifo(fifo)
        ftp.sock.settimeout(2)
        data_sock = ftp.pasv()
        ftp.send("RETR pipe")
        expect(ftp.reply(), "550", "RETR FIFO rejected")
        data_sock.close()
        ftp.sock.settimeout(5)

        # PASV peer check / bounce: PORT to a different address is rejected.
        expect(ftp.cmd("PORT 1,2,3,4,4,5"), "500", "PORT bounce rejected")

        ftp.send("NOOP " + ("A" * 5000))
        expect(ftp.reply(), "500", "overlong line")
        ftp.close()

        # Concurrent sessions and the connection cap.
        holders = [Ftp("127.0.0.1", port) for _ in range(32)]
        extra = socket.create_connection(("127.0.0.1", port), timeout=5)
        extra.settimeout(5)
        banner = extra.recv(64)
        check(banner.startswith(b"421"), "connection cap returns 421")
        extra.close()
        for holder in holders:
            holder.close()

        idle = Ftp("127.0.0.1", port)
        proc.send_signal(signal.SIGTERM)
        idle.sock.settimeout(3)
        leftover = idle.sock.recv(16)
        check(leftover == b"", "SIGTERM wakes an idle session")
        idle.close()
        proc.wait(timeout=6)
        check(proc.returncode == 0, "SIGTERM exits cleanly")

        # Restart for KILL.
        proc = start_server(port)
        killer = Ftp("127.0.0.1", port)
        expect(killer.cmd("KILL"), "221", "KILL")
        killer.close()
        proc.wait(timeout=6)
        check(proc.returncode == 0, "KILL exits cleanly")
    except Exception as exc:
        print(f"  [FAIL] {exc}")
        failures += 1
    finally:
        if proc.poll() is None:
            proc.send_signal(signal.SIGTERM)
            try:
                proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                proc.kill()
        for child in sorted(work.rglob("*"), reverse=True):
            if child.is_dir() and not child.is_symlink():
                child.rmdir()
            else:
                child.unlink()
        work.rmdir()

    if failures:
        print(f"{failures} check(s) failed")
        return 1
    print("all protocol checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
