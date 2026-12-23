"""Merge XbSymbolDatabase output with the xdk_calls inventory.

Usage: python xref_symbols.py <symbols.txt> <xdk_calls.txt> <out.txt>
Writes every XDK function the title calls, with its name/calling convention when known, and a
coverage summary per library section.
"""
import re
import sys
import collections

sym_re = re.compile(r"^(\w+?)__(FUN|VAR|UNK)__(?:(\w+?)__)?(\w+)(\(.*\))? = 0x([0-9a-f]+)$")


def load_symbols(path):
    syms = {}
    for line in open(path):
        m = sym_re.match(line.strip())
        if m:
            lib, kind, conv, name, params, addr = m.groups()
            syms[int(addr, 16)] = (lib, kind, conv or "", name, params or "")
    return syms


def main():
    syms = load_symbols(sys.argv[1])
    out = open(sys.argv[3], "w")
    section = None
    cov = collections.defaultdict(lambda: [0, 0, 0, 0])   # named targets, targets, named calls, calls
    rows = []
    for line in open(sys.argv[2]):
        if line.startswith("["):
            section = line.strip()[1:-1]
            continue
        m = re.match(r"\s+([0-9A-F]{8})\s+calls\s+(\d+)", line)
        if not m:
            continue
        addr, n = int(m.group(1), 16), int(m.group(2))
        s = syms.get(addr)
        c = cov[section]
        c[1] += 1; c[3] += n
        if s:
            c[0] += 1; c[2] += n
        rows.append((section, addr, n, s))
    print("# coverage: section  named/targets  named-calls/calls", file=out)
    for sec, (nt, t, nc, cl) in sorted(cov.items()):
        print(f"# {sec:8} {nt:4}/{t:<4} {nc:5}/{cl:<5} ({100 * nc // max(cl, 1)}% of calls)", file=out)
    for sec, addr, n, s in rows:
        name = f"{s[0]}::{s[3]} [{s[2]}] {s[4]}" if s else "?"
        print(f"{sec:8} {addr:08X} calls {n:5}  {name}", file=out)
    out.close()
    print(open(sys.argv[3]).read().split("\n", 12)[:12] and "\n".join(open(sys.argv[3]).read().splitlines()[:10]))


if __name__ == "__main__":
    main()
