"""Patch xemu 0.8.134 (Windows x64) so a bad APU streaming segment skips the
voice instead of aborting the emulator (xemu issue #380, "segment_offset != 0").

In hw/xbox/mcpx/apu/vp/vp.c (voice_get_samples) the two asserts
    assert(segment_offset != 0);   // line 959
    assert(segment_length != 0);   // line 960
are compiled as JZ jumps to _assert() calls. Both jumps are retargeted to the
function's existing `return -1` block (the same one used when a voice is paused).

Usage: python patch_xemu_apu.py <xemu.exe> [--revert]
"""
import hashlib
import shutil
import sys

EXPECTED_SHA256 = "f59a9df35f7d3be20da091d14066d4670e97ec9ee27ddf1d9d4b1abf99d2fe72"

# (file offset, original bytes, patched bytes, description)
PATCHES = [
    (0x28D60A, bytes.fromhex("0f841a100000"), bytes.fromhex("0f846e0f0000"),
     "JZ segment_offset==0 -> return -1 (was assert, vp.c:959)"),
    (0x28D612, bytes.fromhex("0f84b8100000"), bytes.fromhex("0f84660f0000"),
     "JZ segment_length==0 -> return -1 (was assert, vp.c:960)"),
]


def main():
    path = sys.argv[1]
    revert = "--revert" in sys.argv
    data = bytearray(open(path, "rb").read())
    for off, orig, new, desc in PATCHES:
        cur = bytes(data[off:off + len(orig)])
        want_from, want_to = (new, orig) if revert else (orig, new)
        if cur == want_to:
            print(f"already applied: {desc}")
            continue
        if cur != want_from:
            sys.exit(f"unexpected bytes at 0x{off:X}: {cur.hex()} -- wrong xemu version? aborting, nothing written")
    if not revert and hashlib.sha256(data).hexdigest() == EXPECTED_SHA256:
        backup = path[:-4] + ".original.exe"
        shutil.copy2(path, backup)
        print(f"backup: {backup}")
    for off, orig, new, desc in PATCHES:
        data[off:off + len(orig)] = orig if revert else new
        print(("reverted: " if revert else "patched: ") + desc)
    open(path, "wb").write(data)
    print("sha256:", hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    main()
