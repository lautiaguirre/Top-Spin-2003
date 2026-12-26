# Builds actualizacion\djokovic.bin: the step from the Nadal version to the Djokovic version of "Top Spin (PC)".
#   python port\tools\make_update.py
# (actualizacion\nadal.bin, Federer -> Nadal, was built by the version of this file in commit 19fb28a and stays as it is.)
# The package holds only what is new. Everything that comes from the game is a reference ("copy N bytes from offset X")
# to files the player already has, compared after decompressing the PAM-ZLB blocks. Actualizar.ps1 applies it.
#
# Format (gzip): b"TSUP2", u32 files, then per file: u8 kind, str path, and
#   kind 0 (whole file)  : bytes
#   kind 1 (plain delta) : base, extras, delta
#   kind 2 (PAM_PAK)     : base, extras, u32 blocks, per block: u32 table index, delta
#   base / extra = str path + sha256 (kind 2 base: content(), because every PC compresses the blocks a little differently;
#   in TSUP1 also the sha256 of the file).   delta = u32 size, sha256 of the result, u32 ops, ops (i32 offset or -1,
#   u32 length), bytes with the new data.   str / bytes = u32 length + data.
# Source of a delta: kind 1 = base + extras; kind 2 = old block with the same index + every block of the extras.
import gzip, hashlib, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mod_player_name as m

ROOT = m.ROOT
PC = os.path.join(ROOT, 'Top Spin (PC)')
BK = os.path.join(HERE, 'djokovic', 'backup')        # the Nadal version
OUT = os.path.join(ROOT, 'actualizacion', 'djokovic.bin')
B = 8                 # match unit
MIN = 16              # shorter matches are not worth an op

W = 'Media/Wads/'
RUIS = ['Media/%sRui/ST_Profils_M.rui' % p for p in ('', 'MenuPart/', 'CareerPart/', 'PlayerCreatorMenuPart/')]
BODY = 'game/' + W + 'Players/Robredo00.wad'           # Djokovic's model is built on this body


def rd(p):
    return open(p, 'rb').read()


def b_(d):
    return struct.pack('<I', len(d)) + d


def s_(s):
    return b_(s.encode())


def delta(s, t, name):
    idx = {}
    for i in range(0, len(s) - B + 1, B):
        idx.setdefault(s[i:i + B], i)

    def same(a, b):
        n, step = 0, 1 << 16
        while step:
            x = s[a + n:a + n + step]
            if len(x) == step and x == t[b + n:b + n + step]:
                n += step
            else:
                step >>= 1
        return n
    ops, new, i, lit = [], [], 0, 0

    def literal(e):
        if e > lit:
            ops.append((-1, e - lit))
            new.append(t[lit:e])
    while i <= len(t) - B:
        cand = [idx.get(t[i:i + B])]
        if ops and ops[-1][0] >= 0:                    # same distance as the last copy (vertex arrays)
            c = ops[-1][0] + ops[-1][1] + i - lit
            if s[c:c + B] == t[i:i + B]:
                cand.append(c)
        best = (0, 0, 0)
        for j in cand:
            if j is None:
                continue
            k = 0
            while i - k > lit and j - k > 0 and s[j - k - 1] == t[i - k - 1]:
                k += 1
            best = max(best, (k + same(j, i), j - k, i - k))
        n, a, b = best
        if n < MIN:
            i += 1
            continue
        literal(b)
        ops.append((a, n))
        i = lit = b + n
    literal(len(t))
    new = b''.join(new)
    print('    %-34s %9d bytes, nuevos %8d' % (name, len(t), len(new)), flush=True)
    return struct.pack('<I', len(t)) + hashlib.sha256(t).digest() + struct.pack('<I', len(ops)) + \
        b''.join(struct.pack('<iI', a, n) for a, n in ops) + b_(new)


def table(d):
    n = struct.unpack_from('<H', d, 8)[0]
    return [struct.unpack_from('<II', d, 0x24 + 8 * k) for k in range(n)]


def data_of(d, size, off):
    return m.block_data(d[off:off + size], 0)


def is_block(d, off):
    """A compressed block (GamePart.wad has one of 24 bytes stored as is: not one of these)."""
    return off < len(d) and d[off:off + 8] == b'PAM-ZLB\0' and d[off + struct.unpack_from('<I', d, off + 36)[0]] == 0x78


def ref(rel, path):
    return s_(rel) + hashlib.sha256(rd(path)).digest()


def whole(rel, d):
    print('  ', rel, len(d))
    return b'\0' + s_(rel) + b_(d)


def content(d):
    """sha256 of what a PAM_PAK holds, whatever the compression."""
    t, h = table(d), hashlib.sha256(d[:0x14])
    h.update(d[0x24 + 8 * len(t):struct.unpack_from('<I', d, 0x10)[0]])
    for z, o in t:
        if o < len(d):
            h.update(data_of(d, z, o) if is_block(d, o) else d[o:o + z])
    return h.digest()


def plain(rel, base_rel, base, extras=()):
    print('  ', rel)
    return b'\1' + s_(rel) + ref(base_rel, base) + struct.pack('<I', len(extras)) + \
        b''.join(ref(e, os.path.join(PC, e)) for e in extras) + \
        delta(b''.join([rd(base)] + [rd(os.path.join(PC, e)) for e in extras]), rd(os.path.join(PC, rel)), 'archivo')


def wad(rel, base_rel, base, extras=()):
    print('  ', rel)
    old, new = rd(base), rd(os.path.join(PC, rel))
    to, tn = table(old), table(new)
    ds = struct.unpack_from('<I', old, 0x10)[0]
    head = 0x24 + 8 * len(to)
    # only crcs and the offset table may differ in the header
    assert len(to) == len(tn) and old[:0x14] == new[:0x14] and old[0x18:0x20] == new[0x18:0x20] and old[head:ds] == new[head:ds]
    ext = b''.join(data_of(d, z, o) for d in (rd(os.path.join(PC, e)) for e in extras) for z, o in table(d) if is_block(d, o))
    res = []
    for k, ((z0, o0), (z1, o1)) in enumerate(zip(to, tn)):
        if not is_block(old, o0):
            assert old[o0:o0 + z0] == new[o1:o1 + z1] if o0 < len(old) else (z0, o0) == (z1, o1)
            continue
        if old[o0:o0 + z0] == new[o1:o1 + z1]:
            continue
        a, b = data_of(old, z0, o0), data_of(new, z1, o1)
        if a != b:
            res.append(struct.pack('<I', k) + delta(a + ext, b, 'bloque %d' % k))
    return b'\2' + s_(rel) + s_(base_rel) + content(old) + struct.pack('<I', len(extras)) + \
        b''.join(ref(e, os.path.join(PC, e)) for e in extras) + struct.pack('<I', len(res)) + b''.join(res)


def dll():
    """The port's own code, without the path of the build folder in its debug record."""
    d = rd(os.path.join(PC, 'TopSpinCore.dll'))
    i = d.index(b'TopSpinCore.pdb\0')
    s = d.rindex(b'RSDS', 0, i) + 24
    return d[:s] + b'TopSpinCore.pdb'.ljust(i + 15 - s, b'\0') + d[i + 15:]


if __name__ == '__main__':
    files = [whole('TopSpinCore.dll', dll())]
    for r in ('LEEME.txt', 'override/djokovic_reglas.txt'):
        files.append(whole(r, rd(os.path.join(PC, r))))
    for r in RUIS:
        files.append(plain('override/' + r, 'override/' + r, os.path.join(BK, r), ['game/' + r]))
    for n in ('Db', 'GameIni', 'GamePart'):
        r = W + n + '.wad'
        files.append(wad('override/' + r, 'override/' + r, os.path.join(BK, r)))
    for o in ('00', '01'):
        r = W + 'Players/Robredo%s.wad' % o
        files.append(wad('override/' + r, 'game/' + r, os.path.join(PC, 'game', r), [BODY]))
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    data = b'TSUP2' + struct.pack('<I', len(files)) + b''.join(files)
    open(OUT, 'wb').write(gzip.compress(data, 9, mtime=0))
    print(OUT, len(data), '->', os.path.getsize(OUT))
