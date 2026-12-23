"""Minimal XDVDFS (Xbox ISO) reader: list and extract files.

Usage:
  python xdvdfs.py list    <iso>
  python xdvdfs.py extract <iso> <out_dir> [glob ...]
"""
import fnmatch
import os
import struct
import sys

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
PARTITION_OFFSETS = (0, 0x18300000, 0xFD90000, 0x2080000)


def find_base(f):
    for base in PARTITION_OFFSETS:
        f.seek(base + 32 * SECTOR)
        if f.read(20) == MAGIC:
            return base
    raise SystemExit("XDVDFS magic not found")


def walk(f, base, sector, size, prefix=""):
    f.seek(base + sector * SECTOR)
    table = f.read(size)
    seen = set()
    stack = [0]
    while stack:
        off = stack.pop()
        if off in seen or off * 4 + 14 > len(table):
            continue
        seen.add(off)
        p = off * 4
        left, right, start, length, attr, nlen = struct.unpack_from("<HHIIBB", table, p)
        if left == 0xFFFF and right == 0xFFFF and start == 0xFFFFFFFF:
            continue
        name = table[p + 14:p + 14 + nlen].decode("latin-1")
        path = prefix + name
        if left:
            stack.append(left)
        if right:
            stack.append(right)
        if attr & 0x10:
            yield path + "/", start, length, True
            if length:
                yield from walk(f, base, start, length, path + "/")
        else:
            yield path, start, length, False


def main():
    cmd, iso = sys.argv[1], sys.argv[2]
    with open(iso, "rb") as f:
        base = find_base(f)
        f.seek(base + 32 * SECTOR + 20)
        root_sector, root_size = struct.unpack("<II", f.read(8))
        entries = sorted(walk(f, base, root_sector, root_size), key=lambda e: e[0].lower())
        if cmd == "list":
            print(f"# partition base 0x{base:X}, root sector {root_sector}, root size {root_size}")
            for path, start, length, is_dir in entries:
                if not is_dir:
                    print(f"{length:12d}  {path}")
            return
        out = sys.argv[3]
        globs = sys.argv[4:] or ["*"]
        for path, start, length, is_dir in entries:
            if is_dir or not any(fnmatch.fnmatch(path.lower(), g.lower()) for g in globs):
                continue
            dest = os.path.join(out, *path.split("/"))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            f.seek(base + start * SECTOR)
            remaining = length
            with open(dest, "wb") as o:
                while remaining:
                    chunk = f.read(min(remaining, 1 << 20))
                    o.write(chunk)
                    remaining -= len(chunk)
        print("done")


if __name__ == "__main__":
    main()
