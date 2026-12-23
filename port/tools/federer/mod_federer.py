# Roger Federer (Top Spin PS2) into the Xbox game, without touching the extracted disc (files go to
# port\bin\override\<disc path>, on top of what mod_player_name.py wrote there).
#   python -I port\tools\federer\mod_federer.py <folder with the converted/extracted Federer files>
# Folder: 00\ and 01\ (convert.py output: PlayerLod00.ooo, PlayerLod01.ooo, Tex.pak), ScoreName00.dds, ScoreName01.dds,
# Vignette1.png (256x256 portrait), VignetteVisage.png (64x64 face) from the PS2 GameIni.wad.
#
# Slots of the PLAYER SELECT grid = order of the TRPlayer records (Db.wad row tables):
#   Grosjean's slot -> Federer: Chang's record (files ChangXX00/01.wad) is moved to Grosjean's place and becomes
#                      Federer (PS2: the "Sampras" record renamed: same profile, stats and style "Sampras").
#   Chang's slot    -> Grosjean: his record is moved there, unchanged.  Chang is no longer in the game.
import os, re, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import mod_player_name as m
from pak import Pak
from tex import encode_dxt5, Image

ROOT, GAME, OUT = m.ROOT, m.GAME, m.OUT
CODENAME, STYLE = 0xFB685056, 0x6DE44026
NAME_KEYS = {0x5E237E06, 0x83A00E68, 0x3124B5B6}              # name template and first/last name text ids
RANK_KEYS = {0xBF396750, 0xF5A52858, 0xB6AD1849}
FIRST_ID, LAST_ID = b'PAM_627718263', b'PAM_2775934035'      # Chang's first/last name texts -> Roger / Federer

INI = (b'[General]\r\n\r\nNewLod = 1\r\n\r\nShadow = ShadowTShirtShort.ooo\r\nName = Sampras\r\nShortName = Fed\r\n'
       b'LongName = R. Federer\r\nE3 = 1\r\n\r\n\r\n')


def src(rel):
    p = os.path.join(OUT, rel)
    return p if os.path.exists(p) else os.path.join(GAME, rel)


def rebuild(d, repl):
    """PAM_PAK with the blocks of the given table indices replaced (new PAM-ZLB blocks), every other byte kept."""
    count = struct.unpack('<H', d[8:10])[0]
    ds = struct.unpack('<I', d[0x10:0x14])[0]
    table = [struct.unpack('<II', d[0x24 + 8 * k:0x2C + 8 * k]) for k in range(count)]
    used = sorted((off, k, size) for k, (size, off) in enumerate(table) if off not in (0xFFFFFFFF, 0xC0000000))
    out = bytearray(d[:ds])
    newtab = list(table)
    for off, k, size in used:
        blk = m.make_block(d[off:off + 8], repl[k]) if k in repl else d[off:off + size]
        while len(out) % 4:
            out.append(0)
        newtab[k] = (len(blk), len(out))
        out += blk
    for k, (size, off) in enumerate(newtab):
        struct.pack_into('<II', out, 0x24 + 8 * k, size, off)
    struct.pack_into('<I', out, 0x14, m.zlib.crc32(bytes(out[0x24:0x24 + 8 * count])) & 0xFFFFFFFF)
    struct.pack_into('<I', out, 0x20, m.zlib.crc32(bytes(out[:0x20])) & 0xFFFFFFFF)
    return bytes(out)


def by_name(path, folder=None):
    """{file name: block index} of a PAK (only the files of one folder when given)."""
    p = Pak(open(path, 'rb'), 0)
    dirs = {ww[0]: n for n, b, dd, ww in p.entries}
    res = {}
    for n, b, dd, ww in p.entries:
        if b < p.cnt and (folder is None or dirs.get(dd) == folder):
            res[n] = b
    return res, p


# ---------------------------------------------------------------- player WADs
def player_wads(fed):
    for o in ('00', '01'):
        rel = os.path.join('Media', 'Wads', 'Players', 'ChangXX%s.wad' % o)
        path = src(rel)
        names, p = by_name(path)
        new = {'PlayerLod00.ooo': os.path.join(fed, o, 'PlayerLod00.ooo'),
               'PlayerLod01.ooo': os.path.join(fed, o, 'PlayerLod01.ooo'),
               'Tex.pak': os.path.join(fed, o, 'Tex.pak'),
               'ScoreName.dds': os.path.join(fed, 'ScoreName%s.dds' % o)}
        repl = {names[n]: open(f, 'rb').read() for n, f in new.items()}
        repl[names['Player.ini']] = INI
        print(rel)
        m.write(rel, rebuild(open(path, 'rb').read(), repl))


# ---------------------------------------------------------------- GameIni.wad (menu copies + thumbnails)
def dxt5_dds(old, png, size):
    img = Image.open(png).convert('RGBA')
    if img.size != size:
        img = img.resize(size, Image.LANCZOS)
    data = encode_dxt5(img)
    assert old[:4] == b'DDS ' and len(old) == 128 + len(data), 'unexpected DDS layout'
    return old[:128] + data


def game_ini(fed):
    rel = os.path.join('Media', 'Wads', 'GameIni.wad')
    path = src(rel)
    d = open(path, 'rb').read()
    n0, p = by_name(path, 'ChangXX00')
    n1, _ = by_name(path, 'ChangXX01')
    repl = {n0['Player.ini']: INI, n1['Player.ini']: INI,
            n0['Vignette1.dds']: dxt5_dds(p.data(n0['Vignette1.dds']), os.path.join(fed, 'Vignette1.png'), (256, 256)),
            n0['VignetteVisage.dds']: dxt5_dds(p.data(n0['VignetteVisage.dds']), os.path.join(fed, 'VignetteVisage.png'),
                                               (64, 64))}
    print(rel)
    m.write(rel, rebuild(d, repl))


# ---------------------------------------------------------------- Db.wad
def fields(data, r):
    W = lambda o: struct.unpack('<I', data[o:o + 4])[0]
    return {W(W(r + 12 + 4 * k)): W(r + 12 + 4 * k) for k in range(W(r + 4))}


def sval(data, f):
    return data[f + 4:data.index(b'\0', f + 4)].decode('latin1')


def records(data):
    """{(codename, type): record offset} of the player records (TRPlayer / TPlayers) of a Db table."""
    W = lambda o: struct.unpack('<I', data[o:o + 4])[0]
    res = {}
    for who in (b'Sampras', b'GrosJea', b'ChangXX'):
        key = struct.pack('<I', CODENAME) + who + b'\0'
        for fo in [x.start() for x in re.finditer(re.escape(key), data)]:
            for p in range(0, len(data) - 4, 4):
                if W(p) != fo:
                    continue
                r = p - 28
                if r >= 0 and W(r + 8) in m.PLAYER_TYPES and 20 <= W(r + 4) <= 60:
                    res[(who.decode(), W(r + 8))] = r
    return res


def patch_db_block(data):
    W = lambda o: struct.unpack('<I', data[o:o + 4])[0]
    out = bytearray(data)
    n = 0
    info = data.find(b'#^M. Chang\x00')
    if info >= 0:                     # TPLayerInfo rows of ChangXX00/01: LongName, Name (sound/style key), ShortName
        for mt in [x.start() for x in re.finditer(rb'#\^M\. Chang\x00', data)]:
            f = mt - 2
            m.set_field(out, f, 'R. Federer')
            nxt = (f + 4 + len('M. Chang') + 1 + 3) & ~3
            assert sval(data, nxt) == 'Chang'
            m.set_field(out, nxt, 'Sampras')
            nxt2 = (nxt + 4 + 6 + 3) & ~3
            assert sval(data, nxt2) == 'Cha'
            m.set_field(out, nxt2, 'Fed')
            n += 1
        print('  Db.wad TPLayerInfo: %d ChangXX row(s) -> R. Federer' % n)
    recs = records(data)
    for t in m.PLAYER_TYPES:
        if ('ChangXX', t) not in recs:
            continue
        rc, rg, rs = recs[('ChangXX', t)], recs[('GrosJea', t)], recs[('Sampras', t)]
        fc, fg, fs = fields(data, rc), fields(data, rg), fields(data, rs)
        if sval(data, fc[STYLE]) == 'Sampras':
            print('  Db.wad: already done')
            return None
        # 1) order: swap Grosjean's and Chang's entries in every row table that lists both
        sw = 0
        for p in range(0, len(data) - 4, 4):
            if W(p) == rg:
                for q in range(p - 64, p + 68, 4):
                    if W(q) == rc and q != p:
                        struct.pack_into('<I', out, p, rc)
                        struct.pack_into('<I', out, q, rg)
                        sw += 1
        # 2) Chang's record -> Federer = PS2's renamed Sampras record (profile, style, ranking slot of Grosjean)
        for key, f in fc.items():
            if key in (CODENAME,) or key in NAME_KEYS:
                continue
            v = sval(data, fg[key]) if key in RANK_KEYS else sval(data, fs[key])
            m.set_field(out, f, v)
        for key in RANK_KEYS:
            m.set_field(out, fg[key], sval(data, fc[key]))
        # 3) attributes (children): Sampras's values
        nc, nf = W(rc), W(rc + 4)
        sattr = {}
        for k in range(W(rs)):
            c = W(rs + 12 + 4 * (W(rs + 4) + k))
            cf = fields(data, c)
            sattr[sval(data, cf[m.ATTR_NAME])] = sval(data, cf[m.ATTR_VALUE])
        for k in range(nc):
            c = W(rc + 12 + 4 * (nf + k))
            cf = fields(data, c)
            nm = sval(data, cf[m.ATTR_NAME])
            if nm in sattr:
                m.set_field(out, cf[m.ATTR_VALUE], sattr[nm])
        print('  Db.wad: record type %08x: %d order swap(s), Chang -> Federer (%d attributes)' % (t, sw, nc))
        n += 1
    return bytes(out) if n else None


def db():
    rel = os.path.join('Media', 'Wads', 'Db.wad')
    print(rel)
    out = m.repack(src(rel), patch_db_block)
    if out:
        m.write(rel, out)


# ---------------------------------------------------------------- texts
def rui():
    for p in ('Rui', 'MenuPart\\Rui', 'CareerPart\\Rui', 'PlayerCreatorMenuPart\\Rui'):
        rel = os.path.join('Media', p, 'ST_Profils_M.rui')
        path = src(rel)
        if not os.path.exists(path):
            continue
        t = open(path, 'rb').read()
        t2 = re.sub(rb'(' + FIRST_ID + rb' = \{ L")Michael"', rb'\1Roger"', t)
        t2 = re.sub(rb'(' + LAST_ID + rb' = \{ L")Chang"', rb'\1Federer"', t2)
        t2 = re.sub(rb'(?<![A-Za-z])Chang(?![A-Za-z])', b'Federer', t2)
        print(rel, 'changed' if t2 != t else 'unchanged')
        if t2 != t:
            m.write(rel, t2)


if __name__ == '__main__':
    fed = sys.argv[1]
    player_wads(fed)
    game_ini(fed)
    db()
    rui()
