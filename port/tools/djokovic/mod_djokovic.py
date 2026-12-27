# Novak Djokovic (user's model Djoko\) into the game, twice:
#   "Djoko Prime"  in place of T. Robredo (files Robredo00/01), Style 116
#   "Djoko 2026"   in place of P. Houston (files Houston00/01), Style 117: same player, green shirt, navy shorts, white shoes, and his
#                  top spin, risk and drop shots can go out when badly aimed (port\src\djokovic.cpp)
#   python port\tools\djokovic\mod_djokovic.py            installs into port\bin\override (run after Del Potro, Federer and Nadal)
#   python port\tools\djokovic\mod_djokovic.py --undo     puts back the override files saved in backup\ (state before Djokovic)
# PLAYER SELECT order (= Db.wad row tables): both go right after Nadal, in the top row (8 places, all taken); Blake goes down to the first
# place of the bottom row, where Robredo was, and Grosjean to the second one, where Houston was.
# assets\, assets2026\ = output of src\djoko.py (model, textures) and src\art.py (portraits, scoreboard name).
# TOPSPIN_OVERRIDE = another output folder instead of port\bin\override (tests).
import os, re, shutil, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(os.path.dirname(HERE), 'federer'), os.path.dirname(HERE)]
import mod_player_name as m
import mod_federer as fe
import rui_names
if 'TOPSPIN_OVERRIDE' in os.environ:
    m.OUT = os.path.abspath(os.environ['TOPSPIN_OVERRIDE'])

A, BK = os.path.join(HERE, 'assets'), os.path.join(HERE, 'backup')
W_ = os.path.join('Media', 'Wads')
# record -> TPLayerInfo texts replaced, new name, short name, Style, assets
PL = {'Robredo': (('T. Robredo', 'Robredo', 'Tomy'), 'Djoko Prime', 'Djo', '116', A),
      'Houston': (('P. Houston', 'Houston', 'Hou'), 'Djoko 2026', 'D26', '117', os.path.join(HERE, 'assets2026'))}
WADS = [os.path.join(W_, 'Players', '%s%s.wad' % (w, o)) for w in PL for o in ('00', '01')]
RUIS = [os.path.join('Media', p, 'ST_Profils_M.rui') for p in ('Rui', 'MenuPart\\Rui', 'CareerPart\\Rui', 'PlayerCreatorMenuPart\\Rui')]
INI_WAD, DB_WAD = os.path.join(W_, 'GameIni.wad'), os.path.join(W_, 'Db.wad')
PART_WAD, RULES = os.path.join(W_, 'GamePart.wad'), 'djokovic_reglas.txt'
FILES = WADS + [INI_WAD, DB_WAD] + RUIS + [PART_WAD, RULES]
OLD = ['Kuerten', 'TukurXX', 'GrosJea', 'BlakeXX', 'Robredo', 'Houston']         # six consecutive slots, after mod_nadal
ORDER = ['Kuerten', 'TukurXX', 'Robredo', 'Houston', 'BlakeXX', 'GrosJea']
STYLE = 'Hewitt'                          # sounds; Style 116 / 117 do not exist in the exe: the port (src\djokovic.cpp) gives them his strokes and rules
INI = (b'[General]\r\n\r\nNewLod = 1\r\n\r\nShadow = ShadowTShirtShort.ooo\r\nName = Hewitt\r\nShortName = %s\r\n'
       b'LongName = %s\r\n\r\n\r\n')
ATTR = {                                  # stars x 2 (10 is the game's top: the "sixth star" is in REGLAS)
    'MoveSpeed': 7, 'AccelSpeed': 8, 'Endurance': 0, 'Style': '116', 'PlayStyle': 0,
    'Forehand': 10, 'ForehandPower': 9, 'ForehandAccuracy': 10, 'ForehandAngle': 10, 'ForehandFx': 8,
    'Backhand': 10, 'BackhandPower': 10, 'BackhandAccuracy': 10, 'BackhandAngle': 10, 'BackhandFx': 8,
    'Serve': 10, 'ServePower': 9, 'ServeAccuracy': 10, 'ServeAngle': 10, 'ServeFx': 8, 'ServeMastery': 10,
    'Volley': 6, 'VolleyPower': 6, 'VolleyAccuracy': 6, 'VolleyAngle': 6, 'VolleyFx': 6, 'VolleyMastery': 6,
}
REGLAS = '''# Reglas exclusivas de Djoko Prime y Djoko 2026 (las lee TopSpinCore.dll al empezar cada partido). Sin este archivo juegan como los demas.
# Djoko 2026 tiene las mismas ventajas, pero si apunta mal, B / circulo, RT / R2 y LT / L2 se le pueden ir afuera.
# Moral (In The Zone) siempre llena; top spin (B / circulo) y tiro seguro (A / X) no se van afuera
# (en Djoko 2026, solo el tiro seguro).
# Media zona buena alrededor de la linea del medidor de RT/LT (R2/L2). El juego usa 0.15; 0.5 = imposible fallar.
zona_linea = 0.30
# Duracion de ese medidor: mas de 1 = corre mas lento.
medidor_lento = 1.15
# Potencia de sus golpes y del saque ("sexta estrella").
velocidad_tiro = 1.05
# Error al azar del pique: 1 = el normal, 0 = ninguno.
dispersion = 0.5
# Globo (Y / triangulo): solo puede fallar si la calidad del golpe (0 a 1, segun como llega) es menor que esto.
globo_minimo = 0.35
'''.replace('\n', '\r\n').encode('ascii')
CATEGORY = (0x6496D4DA, 0x8CDE5729, 0x7B00651C)       # the top row holds the 8 players of the first category
COUNTRY = 0x5373C966
KEEP = {fe.CODENAME, 0x4117D17E} | fe.RANK_KEYS | fe.NAME_KEYS      # what makes a record another player
SERBIA = 'PAM_2666734699'                             # new text id: the game has no Serbia
PROFILE = {0xA13010B2: '36', 0x76508B38: '188', 0xD32E8E0D: '77', 0x27BA8E29: '465', COUNTRY: SERBIA}
# first and last names by text id (all the modded players), and the replaced players' names inside the career texts
NAMES = {'PAM_73084820': 'Juan Martín', 'PAM_2120269825': 'Del Potro', 'PAM_627718263': 'Roger', 'PAM_2775934035': 'Federer',
         'PAM_3138301396': 'Rafael', 'PAM_991031792': 'Nadal', 'PAM_3423182146': 'Djoko', 'PAM_1276559718': 'Prime',
         'PAM_570948718': 'Djoko', 'PAM_2719522890': '2026'}
WORDS = {'Chang': 'Federer', 'Gambill': 'Del Potro', 'Tukur': 'Nadal', 'Robredo': 'Djoko Prime', 'Houston': 'Djoko 2026'}


def rd(p):
    return open(p, 'rb').read()


def ini(who):
    return INI % (PL[who][2].encode(), PL[who][1].encode())


def backup():
    nt = os.path.join(BK, 'hecho.txt')
    note = open(nt).read().split('\n') if os.path.exists(nt) else []
    known = {x.split('\t')[0] for x in note}
    for rel in FILES:
        if rel in known:
            continue
        s = os.path.join(m.OUT, rel)
        if os.path.exists(s):
            d = os.path.join(BK, rel)
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.copy2(s, d)
        note.append('%s\t%d' % (rel, os.path.exists(s)))
    open(nt, 'w').write('\n'.join(note))


def base(rel):
    """The file as it was before Djokovic: backup, else the disc."""
    p = os.path.join(BK, rel)
    return p if os.path.exists(p) else os.path.join(m.GAME, rel)


def undo():
    for line in open(os.path.join(BK, 'hecho.txt')):
        rel, had = line.rstrip('\n').split('\t')
        dst = os.path.join(m.OUT, rel)
        if had == '1':
            shutil.copy2(os.path.join(BK, rel), dst)
        elif os.path.exists(dst):
            os.remove(dst)
        print('restaurado', rel)


def wads():
    for rel in WADS:
        who = os.path.basename(rel)[:7]
        names, p = fe.by_name(base(rel))
        repl = {names[n]: rd(os.path.join(PL[who][4], n)) for n in ('PlayerLod00.ooo', 'PlayerLod01.ooo', 'Tex.pak', 'ScoreName.dds')}
        repl[names['Player.ini']] = ini(who)
        n0, q = fe.by_name(base(WADS[0]))                                  # both with Robredo's voice
        repl[names['Soundevent.pml']] = q.data(n0['Soundevent.pml'])
        # umpire cue renamed to one that does not exist, so he is not called "Robredo" (Soundevent.pml only has his shout)
        d = q.data(n0['SoundScore.pml'])
        assert d.count(b'_Robredo_') == 2
        repl[names['SoundScore.pml']] = d.replace(b'_Robredo_', b'_Djokovi_')
        m.write(rel, fe.rebuild(rd(base(rel)), repl))


def game_ini():
    repl = {}
    for who in PL:
        n0, p = fe.by_name(base(INI_WAD), who + '00')
        n1, _ = fe.by_name(base(INI_WAD), who + '01')
        v = lambda n, s: fe.dxt5_dds(p.data(n0[n + '.dds']), os.path.join(PL[who][4], n + '.png'), (s, s))
        repl.update({n0['Player.ini']: ini(who), n1['Player.ini']: ini(who),
                     n0['Vignette1.dds']: v('Vignette1', 256), n0['VignetteVisage.dds']: v('VignetteVisage', 64)})
    m.write(INI_WAD, fe.rebuild(rd(base(INI_WAD)), repl))


def records(data):
    W = lambda o: struct.unpack_from('<I', data, o)[0]
    at = {}
    for p in range(0, len(data) - 4, 4):
        at.setdefault(W(p), []).append(p)
    res = {}
    for who in ORDER:
        for x in re.finditer(re.escape(struct.pack('<I', fe.CODENAME) + who.encode() + b'\0'), data):
            for p in at.get(x.start(), []):
                r = p - 28
                if r >= 0 and W(r + 8) in m.PLAYER_TYPES and 20 <= W(r + 4) <= 60:
                    res[(who, W(r + 8))] = r
    return res, at


def patch_db(data):
    W = lambda o: struct.unpack_from('<I', data, o)[0]
    out, n = bytearray(data), 0
    for olds, long_, short, _, _ in PL.values():                           # TPLayerInfo rows
        for x in list(re.finditer(re.escape(b'#^' + olds[0].encode() + b'\0'), data)):
            f = x.start() - 2
            for old, new in zip(olds, (long_, STYLE, short)):
                assert fe.sval(data, f) == old, fe.sval(data, f)
                m.set_field(out, f, new)
                f = (f + 4 + len(old) + 1 + 3) & ~3
            n += 1
    if n:
        print('  Db.wad PlayerList: %d filas -> Djoko Prime / Djoko 2026' % n)
    recs, at = records(data)
    for t in m.PLAYER_TYPES:
        if ('Robredo', t) not in recs:
            continue
        r = {w: recs[(w, t)] for w in ORDER}
        f = {w: fe.fields(data, r[w]) for w in ORDER}
        old = sorted(ORDER, key=lambda w: int(fe.sval(data, f[w][0xBF396750])))
        assert old == OLD, old
        # 1) row tables: the six entries (consecutive) in the new order
        tables = 0
        for p in at.get(r['Kuerten'], []):
            if [W(p + 4 * k) for k in range(len(old))] == [r[w] for w in old]:
                for k, w in enumerate(ORDER):
                    struct.pack_into('<I', out, p + 4 * k, r[w])
                tables += 1
        assert tables, 'row table not found'
        # 2) ranking numbers follow the new order
        for key in fe.RANK_KEYS:
            v = [fe.sval(data, f[w][key]) for w in old]
            for k, w in enumerate(ORDER):
                m.set_field(out, f[w][key], v[k])
        # 3) both Djokovics go up to the first category, Blake and Grosjean take theirs
        dj = f['Robredo']
        for up, down in (('Robredo', 'BlakeXX'), ('Houston', 'GrosJea')):
            for key in (k for k in CATEGORY if k in dj):
                a, b = fe.sval(data, f[up][key]), fe.sval(data, f[down][key])
                assert a != b
                m.set_field(out, f[up][key], b)
                m.set_field(out, f[down][key], a)
        # 4) profile and attributes
        for key, v in list(PROFILE.items()) + [(fe.STYLE, STYLE)]:
            if key in dj:
                m.set_field(out, dj[key], v)
        na = 0
        nf = W(r['Robredo'] + 4)
        for k in range(W(r['Robredo'])):
            c = fe.fields(data, W(r['Robredo'] + 12 + 4 * (nf + k)))
            nm = fe.sval(data, c[m.ATTR_NAME])
            if nm in ATTR:
                m.set_field(out, c[m.ATTR_VALUE], str(ATTR[nm]))
                na += 1
        assert na in (0, len(ATTR)), na
        # 5) Djoko 2026: everything but the identity and the Style is the very same field of Djoko Prime (the offsets point to it)
        h, same = r['Houston'], 0
        for k in range(W(h + 4)):
            o = h + 12 + 4 * k
            key = W(W(o))
            if key in dj and key not in KEEP:
                struct.pack_into('<I', out, o, dj[key])
                same += 1
        kids = lambda rec: [W(rec + 12 + 4 * (W(rec + 4) + k)) for k in range(W(rec))]
        attr = lambda c: fe.sval(data, fe.fields(data, c)[m.ATTR_NAME])
        prime = {attr(c): fe.fields(data, c)[m.ATTR_VALUE] for c in kids(r['Robredo'])}
        assert set(prime) == {attr(c) for c in kids(h)}
        for c in kids(h):
            if attr(c) == 'Style':
                m.set_field(out, fe.fields(data, c)[m.ATTR_VALUE], PL['Houston'][3])
                continue
            o = next(c + 12 + 4 * k for k in range(W(c + 4)) if W(W(c + 12 + 4 * k)) == m.ATTR_VALUE)
            struct.pack_into('<I', out, o, prime[attr(c)])
        assert same >= 20, same
        print('  Db.wad tipo %08x: %d tabla(s) reordenadas, %d atributos' % (t, tables, na))
        n += 1
    return bytes(out) if n else None


def rui():
    """Always from the disc's file: the ones left by the earlier mods are not valid ZIPs (see rui_names.py)."""
    new = {SERBIA: {'eng': 'Serbia', 'fre': 'Serbie', 'ger': 'Serbien'}}
    for rel in RUIS:
        m.write(rel, rui_names.build(rd(os.path.join(m.GAME, rel)), NAMES, WORDS, new))


def moves():
    """His own strokes, run and match rules: GamePart.wad (on top of Nadal's) and djokovic_reglas.txt (see port\\src\\djokovic.cpp)."""
    sys.path.insert(0, os.path.join(HERE, 'src'))
    import moves as mv
    names, p = fe.by_name(base(PART_WAD))
    art, new = mv.build_art(p.data(names['Player.art']), p.data(names['Player.evx']))
    adb = mv.build_adb(p.data(names['Player.adb']), new)
    m.write(PART_WAD, fe.rebuild(rd(base(PART_WAD)), {names['Player.art']: art, names['Player.adb']: adb}))
    m.write(RULES, REGLAS)


if __name__ == '__main__':
    if sys.argv[1:] not in ([], ['--undo']):
        sys.exit('uso: mod_djokovic.py [--undo]')
    if '--undo' in sys.argv:
        undo()
    else:
        backup()
        wads()
        game_ini()
        m.write(DB_WAD, m.repack(base(DB_WAD), patch_db))
        rui()
        moves()
        import stats                      # federer\stats.py: Db.wad was rebuilt from the backup, before his new attributes
        stats.install(m.OUT)
        sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'retratos'))
        import instalar                   # PLAYER SELECT pictures of Nadal and both Djokovics (GameIni.wad was rebuilt too)
        instalar.install(m.OUT)
