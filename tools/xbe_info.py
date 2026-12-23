"""XBE header parser + XBE->PE converter (for loading in Ghidra/REA).

Usage:
  python xbe_info.py info  <file.xbe>
  python xbe_info.py pe    <file.xbe> <out.exe>
  python xbe_info.py imports <file.xbe>
"""
import struct
import sys

XOR_ENTRY_RETAIL = 0xA8FC57AB
XOR_ENTRY_DEBUG = 0x94859D4B
XOR_THUNK_RETAIL = 0x5B6D40B6
XOR_THUNK_DEBUG = 0xEFB1F152


def cstr(data, off):
    end = data.index(b"\0", off)
    return data[off:end].decode("latin-1")


class Xbe:
    def __init__(self, path):
        self.data = d = open(path, "rb").read()
        assert d[:4] == b"XBEH", "not an XBE"
        (self.base, self.hdr_size, self.img_size, self.img_hdr_size, self.timestamp,
         self.cert_addr, self.nsec, self.sec_addr, self.init_flags, entry, self.tls_addr,
         self.stack, self.heap_reserve, self.heap_commit, self.pe_base, self.pe_size,
         self.pe_csum, self.pe_ts, self.debug_path, self.debug_file, self.debug_ufile,
         thunk, self.import_dir, self.nlib, self.lib_addr, self.klib_addr, self.xapi_addr,
         self.logo_addr, self.logo_size) = struct.unpack_from("<" + "I" * 29, d, 0x104)
        if (entry ^ XOR_ENTRY_RETAIL) < 0x10000000:
            self.kind = "retail"
            self.entry = entry ^ XOR_ENTRY_RETAIL
            self.thunk = thunk ^ XOR_THUNK_RETAIL
        else:
            self.kind = "debug"
            self.entry = entry ^ XOR_ENTRY_DEBUG
            self.thunk = thunk ^ XOR_THUNK_DEBUG
        self.sections = []
        for i in range(self.nsec):
            o = self.sec_addr - self.base + i * 56
            flags, va, vsize, raw, rsize, name_addr = struct.unpack_from("<6I", d, o)
            name = cstr(d, name_addr - self.base)
            self.sections.append(dict(name=name, flags=flags, va=va, vsize=vsize, raw=raw, rsize=rsize))
        self.libs = []
        for i in range(self.nlib):
            o = self.lib_addr - self.base + i * 16
            name = d[o:o + 8].rstrip(b"\0").decode("latin-1")
            major, minor, build, flags = struct.unpack_from("<4H", d, o + 8)
            self.libs.append((name, f"{major}.{minor}.{build}", flags))
        c = self.cert_addr - self.base
        (self.cert_size, self.cert_ts, self.title_id) = struct.unpack_from("<III", d, c)
        self.title = d[c + 12:c + 12 + 80].decode("utf-16le").split("\0")[0]
        self.alt_ids = struct.unpack_from("<16I", d, c + 92)
        self.media, self.region, self.ratings, self.disk, self.version = struct.unpack_from("<5I", d, c + 156)

    def va_to_off(self, va):
        for s in self.sections:
            if s["va"] <= va < s["va"] + s["rsize"]:
                return s["raw"] + va - s["va"]
        return None

    def kernel_imports(self):
        out = []
        off = self.va_to_off(self.thunk)
        while off is not None:
            (v,) = struct.unpack_from("<I", self.data, off)
            if v == 0:
                break
            out.append(v & 0x7FFFFFFF)
            off += 4
        return out


def info(path):
    x = Xbe(path)
    print(f"file          : {path}")
    print(f"title         : {x.title}  (TitleID {x.title_id:08X}, version {x.version}, disk {x.disk})")
    print(f"kind          : {x.kind}   base 0x{x.base:X}  entry 0x{x.entry:X}  image size 0x{x.img_size:X}")
    print(f"region 0x{x.region:X}  media 0x{x.media:X}  init_flags 0x{x.init_flags:X}  stack 0x{x.stack:X}")
    print(f"debug path    : {cstr(x.data, x.debug_path - x.base) if x.debug_path else ''}")
    print(f"thunk table   : 0x{x.thunk:X}  kernel imports: {len(x.kernel_imports())}")
    print("libraries     : " + ", ".join(f"{n} {v}" for n, v, _ in x.libs))
    print("sections:")
    for s in x.sections:
        print(f"  {s['name']:<10} va 0x{s['va']:08X} vsize 0x{s['vsize']:07X} raw 0x{s['raw']:07X} rsize 0x{s['rsize']:07X} flags 0x{s['flags']:X}")


def to_pe(path, out):
    """Build a PE32 image with the XBE sections at the same VAs (no imports)."""
    x = Xbe(path)
    secs = [s for s in x.sections if s["vsize"]]
    file_align, sect_align = 0x200, 0x20
    hdr_size = 0x400
    nsec = len(secs)
    body = bytearray()
    table = bytearray()
    raw_ptr = hdr_size
    for s in secs:
        raw = x.data[s["raw"]:s["raw"] + s["rsize"]]
        pad = (-len(raw)) % file_align
        chars = 0x40000000  # readable
        if s["flags"] & 0x4:
            chars |= 0x20000000 | 0x20  # exec + code
        else:
            chars |= 0x40  # initialized data
        if s["flags"] & 0x1:
            chars |= 0x80000000  # writable
        name = s["name"].encode()[:8].ljust(8, b"\0")
        table += name + struct.pack("<IIIIIIHHI", s["vsize"], s["va"] - x.base, len(raw) + pad,
                                    raw_ptr if raw else 0, 0, 0, 0, 0, chars)
        body += raw + b"\0" * pad
        raw_ptr += len(raw) + pad
    last = secs[-1]
    image_size = (last["va"] + last["vsize"] - x.base + 0xFFF) & ~0xFFF
    dos = bytearray(b"MZ" + b"\0" * 0x3A + struct.pack("<I", 0x80)).ljust(0x80, b"\0")
    coff = struct.pack("<4sHHIIIHH", b"PE\0\0", 0x14C, nsec, x.timestamp, 0, 0, 0xE0, 0x0102)
    opt = struct.pack("<HBBIIIIIIIIIHHHHHHIIIIHHIIIIII", 0x10B, 7, 0, 0, 0, 0,
                      x.entry - x.base, 0, 0, x.base, sect_align, file_align,
                      4, 0, 0, 0, 4, 0, 0, image_size, hdr_size, 0, 2, 0,
                      x.stack, 0x1000, 0x100000, 0x1000, 0, 16)
    opt += b"\0" * (16 * 8)
    header = (dos + coff + opt + table).ljust(hdr_size, b"\0")
    open(out, "wb").write(header + body)
    print(f"wrote {out}: {nsec} sections, image size 0x{image_size:X}, thunk table 0x{x.thunk:X}")


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "info":
        for p in sys.argv[2:]:
            info(p)
            print()
    elif cmd == "pe":
        to_pe(sys.argv[2], sys.argv[3])
    elif cmd == "imports":
        print(Xbe(sys.argv[2]).kernel_imports())
