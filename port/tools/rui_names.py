# Names inside ST_Profils_M.rui. The file is a stored ZIP with, per language, StringTables/<lang>/ST_Profils(M).lua (text) and .dat (the
# same strings, binary). Earlier versions of the mods replaced words in place, which left sizes, offsets and crcs of the ZIP wrong and
# the .dat with the old names. build() writes a valid file from the disc's one: names by text id, whole words in the career texts, new ids.
#   .dat: 45 bytes of header, u32 count, count x u32 offset, u32 data size, then per string (sorted by id): u8 length + id, u8 0,
#         u16 characters, UTF-16 text, u8 0, float letter scale
import io, re, struct, zipfile
HDR = 45


def read_dat(d):
    n, = struct.unpack_from('<I', d, HDR)
    off = struct.unpack_from('<%dI' % n, d, HDR + 4)
    base = HDR + 8 + 4 * n
    assert struct.unpack_from('<I', d, base - 4)[0] == len(d) - base
    res = []
    for o in off:
        p = base + o
        q = p + 1 + d[p]
        c, = struct.unpack_from('<H', d, q + 1)
        e = q + 3 + 2 * c
        assert d[q] == 0 and d[e] == 0
        res.append((d[p + 1:q].decode(), d[q + 3:e].decode('utf-16le'), d[e + 1:e + 5]))
    return res


def write_dat(head, strings):
    off, body = [], b''
    parts = []
    size = 0
    for k, s, scale in strings:
        off.append(size)
        b = bytes([len(k)]) + k.encode() + b'\0' + struct.pack('<H', len(s.encode('utf-16le')) // 2) + s.encode('utf-16le') + b'\0' + scale
        parts.append(b)
        size += len(b)
    return head + struct.pack('<I', len(off)) + struct.pack('<%dI' % len(off), *off) + struct.pack('<I', size) + b''.join(parts)


def esc(s):
    return ''.join(c if ord(c) < 128 else '\\x%04x' % ord(c) for c in s).encode()


def build(disc, names, words, added):
    """disc: bytes of the original file; names {id: text}; words {old: new} (whole words, every text); added {id: {lang: text}}"""
    src = zipfile.ZipFile(io.BytesIO(disc))
    out = io.BytesIO()
    word = {re.compile(r'(?<![A-Za-z])%s(?![A-Za-z])' % re.escape(a)): b for a, b in words.items()}
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_STORED) as z:
        for i in src.infolist():
            d, lang = src.read(i), i.filename.split('/')[1]
            if i.filename.endswith('.dat'):
                old = read_dat(d)
                assert write_dat(d[:HDR], old) == d, 'unexpected .dat layout'
                new = []
                for k, s, scale in old:
                    for a, b in word.items():
                        s = a.sub(b, s)
                    new.append((k, names.get(k, s), scale))
                assert {x[0] for x in new} >= set(names)
                new = sorted(new + [(k, t[lang], struct.pack('<f', 1)) for k, t in added.items()])
                d = write_dat(d[:HDR], new)
            else:
                def line(m):
                    s = m.group(2)
                    for a, b in word.items():
                        s = re.sub(a.pattern.encode(), lambda _: esc(b), s)
                    k = m.group(1).decode()
                    return m.group(0).replace(b'L"' + m.group(2) + b'"', b'L"' + (esc(names[k]) if k in names else s) + b'"', 1)
                d = re.sub(rb'(PAM_\d+) = \{ L"((?:[^"\\]|\\.)*)"', line, d)
                for k, t in added.items():
                    at = next(m.start() for m in re.finditer(rb'\t(PAM_\d+) = ', d) if m.group(1).decode() > k)
                    d = d[:at] + b'\t%s = { L"%s", "NovaBlackSSK_14", 100, },\n' % (k.encode(), esc(t[lang])) + d[at:]
            n = zipfile.ZipInfo(i.filename, i.date_time)
            n.external_attr, n.create_system = i.external_attr, i.create_system
            z.writestr(n, d)
            n.external_attr = i.external_attr
    res = out.getvalue()
    assert zipfile.ZipFile(io.BytesIO(res)).testzip() is None
    return res
