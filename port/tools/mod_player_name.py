# Renames a player (default: Jan-Michael Gambill -> Juan Martin Del Potro) without touching the extracted disc.
# Writes modified copies of the files into port\bin\override\<path inside the disc> (files.cpp serves them instead
# of the disc's).
#   python port\tools\mod_player_name.py
#
# PAM_PAK (.wad): header (magic "PAM_PAK\0", u16, u16, u32 count, u32 dataStart at +0x10, ...) + a table where every
# data block appears as a (u32 size, u32 offset) pair; blocks start 4-aligned from dataStart. Block = "PAM-ZLB\0",
# u32 parts, u32 sizes x3, three crc32 (+24 part offsets, +28 part crcs, +32 header 8..32), part offset (+36 = 44),
# part crc32 of the compressed bytes (+40), zlib. The game checks every crc (and retries the read forever).
# Only single-part blocks (version 1) are rewritten; every other byte is kept.
import os, re, struct, sys, zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
GAME = os.path.join(ROOT, 'game')
OUT = os.path.join(ROOT, 'port', 'bin', 'override')

OLD_LAST, NEW_LAST = 'Gambill', 'Del Potro'
OLD_FIRST, NEW_FIRST_RUI = 'Jan-Michael', 'Juan Mart\\x00edn'     # RUI escapes: \x00ed = i acute
OLD_LONG, NEW_LONG = 'JM. Gambill', 'JM. Del Potro'
OLD_SHORT, NEW_SHORT = 'ShortName = Gam', 'ShortName = DPo'


CHUNK = 0x80000   # every part of a block holds 512 KB of data (the last one the rest)


def read_block(d, i):
    """(header size, [compressed size of every part], parts) of the block at i, or None if it is not a PAM-ZLB block."""
    if d[i:i + 8] != b'PAM-ZLB\x00':
        return None
    n = struct.unpack('<I', d[i + 8:i + 12])[0]
    offs = [struct.unpack('<I', d[i + 36 + 4 * k:i + 40 + 4 * k])[0] for k in range(n)]
    if not n or offs[0] != 36 + 8 * n:
        return None
    lens = []
    for o in offs:
        z = zlib.decompressobj()
        try:
            z.decompress(d[i + o:])
        except zlib.error:
            return None
        lens.append(len(d) - (i + o) - len(z.unused_data))
    return 36 + 8 * n, lens, n


def block_data(d, i):
    hs, lens, n = read_block(d, i)
    offs = [struct.unpack('<I', d[i + 36 + 4 * k:i + 40 + 4 * k])[0] for k in range(n)]
    return b''.join(zlib.decompress(d[i + o:i + o + l]) for o, l in zip(offs, lens))


def repack(path, patch):
    """patch(data) -> new data or None for every single-part block; returns the new file or None if unchanged.
    Header: magic[8], u16 count, u16 entries, u32 names size, u32 dataStart, crc32(offset table) +0x14,
    crc32(entries) +0x18, crc32(names) +0x1C, crc32(header[0:0x20]) +0x20. Offset table at 0x24: count x
    (u32 size, u32 offset); 0xC0000000/0xFFFFFFFF = no data."""
    d = open(path, 'rb').read()
    count = struct.unpack('<H', d[8:10])[0]
    ds = struct.unpack('<I', d[0x10:0x14])[0]
    table = [struct.unpack('<II', d[0x24 + 8 * k:0x2C + 8 * k]) for k in range(count)]
    used = sorted((off, k, size) for k, (size, off) in enumerate(table) if off != 0xFFFFFFFF)
    out = bytearray(d[:ds])
    changed = False
    newtab = list(table)
    for off, k, size in used:
        raw = d[off:off + size]
        blk = raw
        if read_block(d, off):
            data = block_data(d, off)
            nd = patch(data)
            if nd is not None and nd != data:
                blk = make_block(d[off:off + 8], nd)
                changed = True
        while len(out) % 4:
            out.append(0)
        newtab[k] = (len(blk), len(out))
        out += blk
    for k, (size, off) in enumerate(newtab):
        struct.pack_into('<II', out, 0x24 + 8 * k, size, off)
    struct.pack_into('<I', out, 0x14, zlib.crc32(bytes(out[0x24:0x24 + 8 * count])) & 0xFFFFFFFF)
    struct.pack_into('<I', out, 0x20, zlib.crc32(bytes(out[:0x20])) & 0xFFFFFFFF)
    return bytes(out) if changed else None


def make_block(magic, data):
    """Block: magic[8], u32 parts, u32 part size, u32 last part size, u32 total size, crc32(part offsets) +24,
    crc32(part crcs) +28, crc32(bytes 8..32) +32, part offset table +36, part crc table (crc32 of the compressed
    bytes of every part), then the parts (zlib, 512 KB of data each)."""
    chunks = [data[k:k + CHUNK] for k in range(0, len(data), CHUNK)] or [b'']
    comps = [zlib.compress(c, 9) for c in chunks]
    n = len(comps)
    h = bytearray(magic[:8] + bytes(28 + 8 * n))
    struct.pack_into('<IIII', h, 8, n, min(CHUNK, len(data)) if n > 1 else len(data), len(chunks[-1]), len(data))
    o = 36 + 8 * n
    for k, c in enumerate(comps):
        struct.pack_into('<I', h, 36 + 4 * k, o)
        struct.pack_into('<I', h, 36 + 4 * n + 4 * k, zlib.crc32(c) & 0xFFFFFFFF)
        o += len(c)
    struct.pack_into('<I', h, 24, zlib.crc32(bytes(h[36:36 + 4 * n])) & 0xFFFFFFFF)
    struct.pack_into('<I', h, 28, zlib.crc32(bytes(h[36 + 4 * n:36 + 8 * n])) & 0xFFFFFFFF)
    struct.pack_into('<I', h, 32, zlib.crc32(bytes(h[8:32])) & 0xFFFFFFFF)
    return bytes(h) + b''.join(comps)


def blocks(d):
    """PAM-ZLB blocks of a PAK: (offset, data)."""
    count = struct.unpack('<H', d[8:10])[0]
    res = []
    for k in range(count):
        size, off = struct.unpack('<II', d[0x24 + 8 * k:0x2C + 8 * k])
        if off not in (0xFFFFFFFF, 0xC0000000) and read_block(d, off):
            res.append((off, block_data(d, off)))
    return sorted(res)


def write(rel, data):
    dst = os.path.join(OUT, rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    open(dst, 'wb').write(data)
    print('  ->', os.path.relpath(dst, ROOT), len(data), 'bytes')


def patch_ini(data):
    if b'LongName = ' + OLD_LONG.encode() not in data:
        return None
    return data.replace(b'LongName = ' + OLD_LONG.encode(), b'LongName = ' + NEW_LONG.encode()) \
               .replace(OLD_SHORT.encode(), NEW_SHORT.encode())


OLD_SCORE = None


def patch_db(data):
    """Db.wad player table (block "TPLayerInfo"): u32 0, u32 names offset (+4), ..., u32 rows (+0x1C), at +0x28 the
    offsets of the table name record and of every row; row = u32 0, u32 field count, u32 hash, field offsets; field =
    u32 key hash + string padded to 4. The longer name is inserted in place and every offset after it is moved."""
    W = lambda i: struct.unpack('<I', data[i:i + 4])[0]
    rec = data.find(b'#^' + OLD_LONG.encode() + b'\x00')
    if rec < 2:
        return None
    rec -= 2
    old_len = (4 + len(OLD_LONG) + 1 + 3) & ~3
    new_field = data[rec:rec + 4] + NEW_LONG.encode() + b'\x00'
    new_field += b'\x00' * (-len(new_field) % 4)
    end = rec + old_len
    delta = len(new_field) - old_len
    rows = W(0x1C)
    tops = [0x28 + 4 * k for k in range(rows + 1)]
    ptrs = [4] + tops
    for t in tops[1:]:
        r = W(t)
        cnt = W(r + 4)
        ptrs += [r + 12 + 4 * k for k in range(cnt)]
    out = bytearray(data[:rec] + new_field + data[end:])
    fixed = 0
    for p in ptrs:
        v = W(p)
        if v >= end:
            q = p + (delta if p >= end else 0)
            struct.pack_into('<I', out, q, v + delta)
            fixed += 1
    print('  Db.wad: %s -> %s, %d offsets moved by %d' % (OLD_LONG, NEW_LONG, fixed, delta))
    short = out.find(b'Gam\x00', rec)
    if 0 <= short < rec + 64:
        out[short:short + 3] = NEW_SHORT.split('= ')[1].encode()
    return bytes(out)


# ---- Del Potro's play: attributes (Db.wad) and one-handed forehand (Player.adb) ----
# Value (0-10) of every attribute of the player record; the menus show stars = value / 2.
STATS = {
    'Forehand': 10, 'ForehandPower': 10, 'ForehandAccuracy': 8, 'ForehandAngle': 8, 'ForehandFx': 9,
    'Backhand': 6, 'BackhandPower': 6, 'BackhandAccuracy': 5, 'BackhandAngle': 5, 'BackhandFx': 5,
    'Serve': 8, 'ServePower': 9, 'ServeAccuracy': 7, 'ServeAngle': 7, 'ServeFx': 7, 'ServeMastery': 8,
    'Volley': 6, 'VolleyPower': 6, 'VolleyAccuracy': 5, 'VolleyAngle': 5, 'VolleyFx': 5, 'VolleyMastery': 5,
}
PROFILE = {}   # profile fields left as on the disc (height and weight unchanged)
CODENAME, ATTR_NAME, ATTR_VALUE = 0xFB685056, 0x5E237E06, 0x1D775834
PLAYER_TYPES = (0xC770CCB6, 0xBBA07D1A)          # TRPlayer (with its attribute records), TPlayers (career)


def set_field(out, f, value):
    """Field = u32 key hash + string padded to 4: replaced in place (the new string must fit in the old slot)."""
    end = out.index(b'\x00', f + 4)
    slot = (end + 4) & ~3
    new = value.encode() + b'\x00'
    assert len(new) <= slot - (f + 4), 'value %r does not fit' % value
    out[f + 4:slot] = new + b'\x00' * (slot - (f + 4) - len(new))


def patch_stats(data):
    """Db tables: record = u32 children, u32 fields, u32 type hash, field offsets, child offsets. A player record's
    children are its attributes (fields: name, value)."""
    W = lambda o: struct.unpack('<I', data[o:o + 4])[0]
    key = struct.pack('<I', CODENAME) + b'Gambill\x00'
    out = bytearray(data)
    n = 0
    for fo in [m.start() for m in re.finditer(re.escape(key), data)]:
        for p in range(0, len(data) - 4, 4):
            if W(p) != fo:
                continue
            r = p - 12 - 4 * 4                 # CodeName is the 5th field
            if r < 0 or W(r + 8) not in PLAYER_TYPES or not 20 <= W(r + 4) <= 60:
                continue
            nc, nf = W(r), W(r + 4)
            for k in range(nf):
                f = W(r + 12 + 4 * k)
                if W(f) in PROFILE:
                    set_field(out, f, PROFILE[W(f)])
            for k in range(nc):
                c = W(r + 12 + 4 * (nf + k))
                fs = {W(W(c + 12 + 4 * j)): W(c + 12 + 4 * j) for j in range(W(c + 4))}
                name = data[fs[ATTR_NAME] + 4:data.index(b'\x00', fs[ATTR_NAME] + 4)].decode()
                if name in STATS:
                    set_field(out, fs[ATTR_VALUE], str(STATS[name]))
            n += 1
    if not n:
        return None
    print('  Db.wad: %d Gambill player record(s): attributes and height set' % n)
    return bytes(out)


ADB_BASE_HDR = 0x34          # 8 categories (u16 index, u16 1, name[32], u32 values, u32 first value), then the
                             # values (u32 index, name[36]), the record schema (name[32], u32 type, offset, size),
                             # then the records (size at +0x2C of the header, count at +0x28)
DONORS = ('Sampras', 'Grosjean')   # one-handed baseline forehands copied over Gambill's two-handed ones


def patch_adb(data):
    if data[:8] != b'PAM_ADB\x00' or b'Gambill\x00' not in data:
        return None
    W = lambda o: struct.unpack('<I', data[o:o + 4])[0]
    ncat, nval, nrec, nfield = W(0x18), W(0x1C), W(0x28), W(0x24)
    recsize = W(0x2C)
    cats, o = {}, ADB_BASE_HDR
    for _ in range(ncat):
        cats[data[o + 4:o + 36].split(b'\x00')[0].decode()] = (W(o + 36), W(o + 40))
        o += 44
    vals = []
    for _ in range(nval):
        vals.append(data[o + 4:o + 40].split(b'\x00')[0].decode())
        o += 40
    fields = {}
    for _ in range(nfield):
        fields[data[o:o + 32].split(b'\x00')[0].decode()] = (W(o + 32), W(o + 36), W(o + 40))
        o += 44
    base = o
    if base + nrec * recsize != len(data):
        print('  Player.adb: unexpected layout, not changed')
        return None

    def val(cat, name):
        n, first = cats[cat]
        return first + vals[first:first + n].index(name)

    def lst(r, name):
        _, off, size = fields[name]
        return [x for x in struct.unpack('<%di' % (size // 4), data[r + off:r + off + size]) if x != -1]

    n, first = cats['Style']
    if any(d not in vals[first:first + n] for d in DONORS):
        return None                       # PlayerW.adb (women): not Del Potro's
    shoot, fh, base_q = val('Action', 'Shoot'), val('Type', 'Forehand'), val('Qualifier', 'Baseline')
    gam, donors = val('Style', 'Gambill'), [val('Style', d) for d in DONORS]
    recs = [base + k * recsize for k in range(nrec)]
    is_fh = lambda r: shoot in lst(r, 'Action') and fh in lst(r, 'Type') and base_q in lst(r, 'Qualifier')
    targets = [r for r in recs if is_fh(r) and lst(r, 'Style') == [gam]]
    src = [r for d in donors for r in recs if is_fh(r) and lst(r, 'Style') == [d]]
    if not targets or not src:
        return None
    out = bytearray(data)
    keep = ('Id', 'Name', 'Action', 'Style', 'Mode', 'Type', 'Specific')    # what makes it Gambill's record
    for k, r in enumerate(targets):
        s = src[k % len(src)]
        for name, (_, off, size) in fields.items():
            if name not in keep:
                out[r + off:r + off + size] = data[s + off:s + off + size]
    print('  Player.adb: %d two-handed Gambill forehands -> %s one-handed forehands' % (len(targets), '/'.join(DONORS)))
    return bytes(out)


PLAYER_SCALE = 1.05   # Del Potro is drawn 5% bigger than the others (render.cpp, override\player_scale.txt)


def tex_signatures(wad):
    """FNV-1a 64 of the first 64 bytes of every texture of a player's Tex.pak (block magic 0x1234569F, u32 count,
    count x 9 u32 entries: type, name hash, data offset, width, height, ...)."""
    res = set()
    for off, b in blocks(open(wad, 'rb').read()):
        if b[:4] != b'\x9fV4\x12':
            continue
        for k in range(struct.unpack('<I', b[4:8])[0]):
            o = struct.unpack('<I', b[8 + 36 * k + 8:8 + 36 * k + 12])[0]
            h = 14695981039346656037
            for c in b[o:o + 64]:
                h = ((h ^ c) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
            res.add(h)
    return res


def write_player_scale():
    """player_scale.txt for render.cpp: his textures (G: only his, X: also used by other players) and the other
    players' textures (O). A shared texture is his when the nearest player texture in memory is one of his own:
    each player's textures are loaded together from his WAD."""
    players = os.path.join(GAME, 'Media', 'Wads', 'Players')
    mine, others = set(), set()
    for f in sorted(os.listdir(players)):
        sig = tex_signatures(os.path.join(players, f))
        (mine if f.startswith('Gambill') else others).update(sig)
    own, shared, other = sorted(mine - others), sorted(mine & others), sorted(others - mine)
    dst = os.path.join(OUT, 'player_scale.txt')
    with open(dst, 'w') as fh:
        fh.write('# Del Potro (Players/Gambill00/01.wad), written by tools/mod_player_name.py\n')
        fh.write('# S <scale>; G/X/O <FNV-1a 64 of the first 64 bytes of a texture>: only his / his and others / others\n')
        fh.write('S %.3f\n' % PLAYER_SCALE)
        for tag, hs in (('G', own), ('X', shared), ('O', other)):
            for h in hs:
                fh.write('%s %016x\n' % (tag, h))
    print('  player_scale.txt: %d own + %d shared textures, %d of other players, scale %.2f' % (len(own), len(shared), len(other), PLAYER_SCALE))


def main():
    global OLD_SCORE
    os.makedirs(OUT, exist_ok=True)
    # 1) player WADs: Player.ini (LongName/ShortName) and ScoreName.dds (scoreboard name image)
    new_dds_path = os.path.join(os.path.dirname(__file__), 'DelPotroScoreName.dds')
    new_dds = open(new_dds_path, 'rb').read() if os.path.exists(new_dds_path) else None
    for n in ('00', '01'):
        rel = os.path.join('Media', 'Wads', 'Players', 'Gambill%s.wad' % n)
        src = os.path.join(GAME, rel)
        d = open(src, 'rb').read()
        for (i, data) in blocks(d):
            if data[:4] == b'DDS ' and len(data) == 2176:
                OLD_SCORE = data
        def patch(data):
            r = patch_ini(data)
            if r is not None:
                return r
            if new_dds and OLD_SCORE is not None and data == OLD_SCORE:
                return new_dds
            return None
        print(rel)
        out = repack(src, patch)
        if out:
            write(rel, out)
    # 2) GameIni.wad: the players' Player.ini copies used by the menus
    rel = os.path.join('Media', 'Wads', 'GameIni.wad')
    print(rel)
    out = repack(os.path.join(GAME, rel), patch_ini)
    if out:
        write(rel, out)
    # 2b) Db.wad: the menus' player table (PLAYER SELECT name)
    rel = os.path.join('Media', 'Wads', 'Db.wad')
    print(rel)
    def patch_all(data):
        data = patch_db(data) or data
        return patch_stats(data) or data
    out = repack(os.path.join(GAME, rel), patch_all)
    if out:
        write(rel, out)
    # 2c) GamePart.wad: Behaviors\Player.adb (men's animation rules): Del Potro's forehand
    rel = os.path.join('Media', 'Wads', 'GamePart.wad')
    print(rel)
    out = repack(os.path.join(GAME, rel), patch_adb)
    if out:
        write(rel, out)
    # 2d) Del Potro's height: textures that identify his draws (render.cpp scales them)
    # height left as it was (the render-time scale was dropped): no player_scale.txt
    # 3) RUI text (profiles, career texts)
    for rel in [os.path.join('Media', p, 'ST_Profils_M.rui') for p in ('Rui', 'MenuPart\\Rui', 'CareerPart\\Rui', 'PlayerCreatorMenuPart\\Rui')]:
        src = os.path.join(GAME, rel)
        if not os.path.exists(src):
            continue
        t = open(src, 'rb').read()
        t2 = t.replace(b'L"%s"' % OLD_LAST.encode(), b'L"%s"' % NEW_LAST.encode()) \
              .replace(b'L"%s"' % OLD_FIRST.encode(), b'L"%s"' % NEW_FIRST_RUI.encode()) \
              .replace(b' %s ' % OLD_LAST.encode(), b' %s ' % NEW_LAST.encode())
        print(rel)
        if t2 != t:
            write(rel, t2)


if __name__ == '__main__':
    main()
