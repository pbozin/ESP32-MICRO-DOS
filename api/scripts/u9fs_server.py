#!/usr/bin/env python3
"""
u9FS - Minimalist Binary RPC File Server for ESP32-MICRO-DOS
Zero external dependencies (Python 3.8+ standard library only).

Usage:
    python3 u9fs_server.py --root ./dos_drive --port 9000
"""

import argparse
import errno
import os
import shutil
import socket
import struct
import threading

MAGIC = b"U9FS"
REQ_FMT = "<4sBBHII"   # magic(4), op(1), flags(1), handle(2), offset(4), length(4) = 16B
RESP_FMT = "<III"      # status(4), value(4), extra(4) = 12B

# Opcodes
OP_OPEN    = 0x01
OP_READ    = 0x02
OP_WRITE   = 0x03
OP_STAT    = 0x04
OP_READDIR = 0x05
OP_MKDIR   = 0x06
OP_UNLINK  = 0x07
OP_RENAME  = 0x08
OP_CLOSE   = 0x09

# Open flags (matches ESP32 / POSIX bitmask)
FLAG_READ   = 0x01
FLAG_WRITE  = 0x02
FLAG_CREATE = 0x04
FLAG_TRUNC  = 0x08
FLAG_APPEND = 0x10


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("Client disconnected")
        buf.extend(chunk)
    return bytes(buf)


def safe_resolve(root_dir: str, rel_path: str) -> str:
    """Resolve virtual path safely inside root_dir; blocks '..' escapes."""
    clean = rel_path.replace("\\", "/").lstrip("/")
    full = os.path.realpath(os.path.join(root_dir, clean))
    root_real = os.path.realpath(root_dir)
    if full != root_real and not full.startswith(root_real + os.sep):
        raise PermissionError("Path traversal blocked")
    return full


class ClientSession:
    def __init__(self, conn: socket.socket, addr, root_dir: str, verbose: bool):
        self.conn = conn
        self.addr = addr
        self.root_dir = root_dir
        self.verbose = verbose
        self.handles: dict[int, object] = {}
        self.next_handle = 1

    def alloc_handle(self, file_obj) -> int:
        # Reuse freed slots up to 0xFFFE (0xFFFF reserved as invalid)
        for h in range(1, 0xFFFF):
            if h not in self.handles:
                self.handles[h] = file_obj
                return h
        raise OSError(errno.EMFILE, "Too many open files")

    def close_all(self):
        for f in self.handles.values():
            try:
                f.close()
            except Exception:
                pass
        self.handles.clear()

    def send_resp(self, status: int, value: int = 0, extra: int = 0, data: bytes = b""):
        hdr = struct.pack(RESP_FMT, status & 0xFFFFFFFF, value & 0xFFFFFFFF, extra & 0xFFFFFFFF)
        self.conn.sendall(hdr + data)

    def handle_packet(self, op: int, flags: int, handle: int, offset: int, length: int, payload: bytes):
        if op == OP_OPEN:
            vpath = payload.rstrip(b"\x00").decode("utf-8", errors="replace")
            full_path = safe_resolve(self.root_dir, vpath)

            if os.path.isdir(full_path):
                # Directories don't need an OS file descriptor; handle 0 = virtual dir handle
                self.send_resp(0, value=0, extra=1)
                return

            if not os.path.exists(full_path) and not (flags & FLAG_CREATE):
                self.send_resp(errno.ENOENT)
                return

            if flags & FLAG_CREATE:
                os.makedirs(os.path.dirname(full_path), exist_ok=True)
                if not os.path.exists(full_path) or (flags & FLAG_TRUNC):
                    open(full_path, "wb").close()

            mode = "r+b" if (flags & (FLAG_WRITE | FLAG_CREATE | FLAG_APPEND)) else "rb"
            f = open(full_path, mode)
            f.seek(0, os.SEEK_END)
            size = f.tell()
            f.seek(0, os.SEEK_SET)
            h = self.alloc_handle(f)
            if self.verbose:
                print(f"[{self.addr[0]}] OPEN '{vpath}' -> h={h} size={size}")
            self.send_resp(0, value=h, extra=size)

        elif op == OP_READ:
            f = self.handles.get(handle)
            if not f:
                self.send_resp(errno.EBADF)
                return
            f.seek(offset, os.SEEK_SET)
            data = f.read(length)
            self.send_resp(0, value=len(data), extra=0, data=data)

        elif op == OP_WRITE:
            f = self.handles.get(handle)
            if not f:
                self.send_resp(errno.EBADF)
                return
            if flags & FLAG_APPEND:
                f.seek(0, os.SEEK_END)
            else:
                f.seek(offset, os.SEEK_SET)
            written = f.write(payload)
            f.flush()
            self.send_resp(0, value=written, extra=f.tell())

        elif op == OP_STAT:
            vpath = payload.rstrip(b"\x00").decode("utf-8", errors="replace")
            full_path = safe_resolve(self.root_dir, vpath)
            if not os.path.exists(full_path):
                self.send_resp(errno.ENOENT)
                return
            st = os.stat(full_path)
            is_dir = 1 if os.path.isdir(full_path) else 0
            size = 0 if is_dir else st.st_size
            self.send_resp(0, value=size, extra=is_dir)

        elif op == OP_READDIR:
            vpath = payload.rstrip(b"\x00").decode("utf-8", errors="replace")
            full_path = safe_resolve(self.root_dir, vpath)
            if not os.path.isdir(full_path):
                self.send_resp(errno.ENOTDIR)
                return
            entries = sorted(os.listdir(full_path))
            if offset >= len(entries):
                # End of directory: extra = 0 (0 payload bytes)
                self.send_resp(0, value=0, extra=0)
                return
            name = entries[offset]
            entry_full = os.path.join(full_path, name)
            is_dir = 1 if os.path.isdir(entry_full) else 0
            size = 0 if is_dir else os.path.getsize(entry_full)
            name_bytes = name.encode("utf-8") + b"\x00"
            packed_extra = (is_dir << 31) | (len(name_bytes) & 0x7FFFFFFF)
            self.send_resp(0, value=size, extra=packed_extra, data=name_bytes)

        elif op == OP_MKDIR:
            vpath = payload.rstrip(b"\x00").decode("utf-8", errors="replace")
            full_path = safe_resolve(self.root_dir, vpath)
            os.makedirs(full_path, exist_ok=True)
            self.send_resp(0)

        elif op == OP_UNLINK:
            vpath = payload.rstrip(b"\x00").decode("utf-8", errors="replace")
            full_path = safe_resolve(self.root_dir, vpath)
            if not os.path.exists(full_path):
                self.send_resp(errno.ENOENT)
            elif os.path.isdir(full_path):
                os.rmdir(full_path)
                self.send_resp(0)
            else:
                os.remove(full_path)
                self.send_resp(0)

        elif op == OP_RENAME:
            parts = payload.split(b"\x00")
            if len(parts) < 2:
                self.send_resp(errno.EINVAL)
                return
            src = safe_resolve(self.root_dir, parts[0].decode("utf-8", errors="replace"))
            dst = safe_resolve(self.root_dir, parts[1].decode("utf-8", errors="replace"))
            if not os.path.exists(src):
                self.send_resp(errno.ENOENT)
                return
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.move(src, dst)
            self.send_resp(0)

        elif op == OP_CLOSE:
            f = self.handles.pop(handle, None)
            if f:
                f.close()
            self.send_resp(0)

        else:
            self.send_resp(errno.ENOSYS)

    def run(self):
        print(f"[+] Connected: {self.addr[0]}:{self.addr[1]}")
        try:
            while True:
                hdr = recv_exact(self.conn, 16)
                magic, op, flags, handle, offset, length = struct.unpack(REQ_FMT, hdr)
                if magic != MAGIC:
                    print(f"[!] Bad magic from {self.addr[0]}: {magic!r}")
                    break
                if length > 65536:
                    print(f"[!] Oversized payload rejected: {length}")
                    break
                payload = recv_exact(self.conn, length) if length > 0 else b""
                try:
                    self.handle_packet(op, flags, handle, offset, length, payload)
                except OSError as e:
                    self.send_resp(e.errno or errno.EIO)
        except ConnectionError:
            pass
        finally:
            self.close_all()
            self.conn.close()
            print(f"[-] Disconnected: {self.addr[0]}:{self.addr[1]}")


def main():
    parser = argparse.ArgumentParser(description="u9FS Server for ESP32-MICRO-DOS")
    parser.add_argument("--host", default="0.0.0.0", help="Bind IP (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=9000, help="TCP port (default: 9000)")
    parser.add_argument("--root", default="./net_drive", help="Directory to export")
    parser.add_argument("-v", "--verbose", action="store_true", help="Log file operations")
    args = parser.parse_args()

    os.makedirs(args.root, exist_ok=True)
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((args.host, args.port))
    srv.listen(4)
    print(f"u9FS serving '{os.path.abspath(args.root)}' on {args.host}:{args.port}")

    try:
        while True:
            conn, addr = srv.accept()
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            session = ClientSession(conn, addr, args.root, args.verbose)
            threading.Thread(target=session.run, daemon=True).start()
    except KeyboardInterrupt:
        print("\nShutting down u9FS server.")
    finally:
        srv.close()


if __name__ == "__main__":
    main()
