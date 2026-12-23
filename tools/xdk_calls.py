"""Inventory the XDK library API surface a title uses.

Scans the title code (.text) of an XBE for direct `call rel32` (E8) instructions whose target
lies in a statically linked XDK library section (D3D, DSOUND, XACTENG, XPP, ...), and lists each
target with its call count. Library sections are named by the linker after the library, so the
section tells which library a function belongs to.

Usage: python xdk_calls.py <file.xbe> [out.txt]
"""
import collections
import struct
import sys

import xbe_info

LIB_SECTIONS = {"D3D", "D3DX", "DSOUND", "XACTENG", "XPP", "XGRPH", "WMADEC", "XMV", "XONLINE", "XNET", "DOLBY"}


def main():
    x = xbe_info.Xbe(sys.argv[1])
    out = open(sys.argv[2], "w") if len(sys.argv) > 2 else sys.stdout
    libs = [s for s in x.sections if s["name"] in LIB_SECTIONS]
    text = next(s for s in x.sections if s["name"] == ".text")
    code = x.data[text["raw"]:text["raw"] + text["rsize"]]

    def lib_of(va):
        for s in libs:
            if s["va"] <= va < s["va"] + s["vsize"]:
                return s["name"]
        return None

    calls = collections.defaultdict(collections.Counter)   # lib -> target -> count
    sites = collections.defaultdict(list)
    for i in range(len(code) - 5):
        if code[i] != 0xE8:
            continue
        tgt = text["va"] + i + 5 + struct.unpack_from("<i", code, i + 1)[0]
        lib = lib_of(tgt)
        if lib:
            calls[lib][tgt] += 1
            if len(sites[tgt]) < 3:
                sites[tgt].append(text["va"] + i)
    print(f"# {sys.argv[1]}: XDK API targets called from .text", file=out)
    for s in libs:
        c = calls.get(s["name"], {})
        print(f"# {s['name']:8} va {s['va']:08X}-{s['va'] + s['vsize']:08X}  targets {len(c):4d}  calls {sum(c.values()):6d}", file=out)
    for lib in sorted(calls):
        print(f"\n[{lib}]", file=out)
        for tgt, n in sorted(calls[lib].items()):
            print(f"  {tgt:08X}  calls {n:5d}  e.g. from {' '.join(f'{a:08X}' for a in sites[tgt])}", file=out)


if __name__ == "__main__":
    main()
