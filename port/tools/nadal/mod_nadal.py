# Rafael Nadal (user's Tripo AI model) into the game, in place of T. Tukur (left-handed, files TukurXX00/01).
#   python port\tools\nadal\mod_nadal.py            installs into port\bin\override (run after mod_player_name / mod_federer)
#   python port\tools\nadal\mod_nadal.py --undo     puts back the override files saved in backup\ (state before Nadal)
# PLAYER SELECT order (= Db.wad row tables): Nadal goes right after Kuerten; Grosjean, Blake and Robredo move one place.
# assets\ = output of src\export.py (model, textures) and src\art.py (portraits, scoreboard name).
import os, re, shutil, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, 'src'), os.path.join(os.path.dirname(HERE), 'federer'), os.path.dirname(HERE)]
import mod_player_name as m
import mod_federer as fe

A, BK = os.path.join(HERE, 'assets'), os.path.join(HERE, 'backup')
W_ = os.path.join('Media', 'Wads')
WADS = [os.path.join(W_, 'Players', 'TukurXX%s.wad' % o) for o in ('00', '01')]
RUIS = [os.path.join('Media', p, 'ST_Profils_M.rui') for p in ('Rui', 'MenuPart\\Rui', 'CareerPart\\Rui', 'PlayerCreatorMenuPart\\Rui')]
FILES = WADS + [os.path.join(W_, 'GameIni.wad'), os.path.join(W_, 'Db.wad')] + RUIS + [os.path.join(W_, 'GamePart.wad'), 'nadal_moves.txt', 'nadal_reglas.txt']
ORDER = ['Kuerten', 'TukurXX', 'GrosJea', 'BlakeXX', 'Robredo']       # new order of these five consecutive slots
STYLE, STYLE_ID = 'Hewitt', '102'         # 102 = 'Chang' in the exe's style table: free, two-handed backhand -> src\moves.py
INI = (b'[General]\r\n\r\nNewLod = 1\r\n\r\nShadow = ShadowTShirtShort.ooo\r\nName = Hewitt\r\nShortName = Nad\r\n'
       b'LongName = R. Nadal\r\n\r\n\r\n[Accessories]\r\n\r\n\r\n')
ATTR = {
    'MoveSpeed': 10, 'AccelSpeed': 10, 'Endurance': 7, 'Style': STYLE_ID, 'PlayStyle': 0,
    'Forehand': 10, 'ForehandPower': 10, 'ForehandAccuracy': 8, 'ForehandAngle': 9, 'ForehandFx': 10,
    'Backhand': 9, 'BackhandPower': 8, 'BackhandAccuracy': 8, 'BackhandAngle': 8, 'BackhandFx': 8,
    'Serve': 8, 'ServePower': 8, 'ServeAccuracy': 8, 'ServeAngle': 8, 'ServeFx': 9, 'ServeMastery': 8,
    'Volley': 6, 'VolleyPower': 6, 'VolleyAccuracy': 6, 'VolleyAngle': 6, 'VolleyFx': 5, 'VolleyMastery': 6,
}
# profile fields: same category as the top players; country / nationality texts = Robredo's (Spain)
COPY_ROBREDO = (0x6496D4DA, 0x66BB8549, 0x8CDE5729, 0x7B00651C, 0x5373C966, 0x6B1C93CC)
CATEGORY = (0x6496D4DA, 0x8CDE5729, 0x7B00651C)
PROFILE = {0xA13010B2: '20', 0x76508B38: '185', 0xD32E8E0D: '85', 0x27BA8E29: '470'}


def rd(p):
    return open(p, 'rb').read()


def asset(n):
    return rd(os.path.join(A, n))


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
    """The file as it was before Nadal: backup, else the disc."""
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
        names, p = fe.by_name(base(rel))
        repl = {names[n]: asset(n) for n in ('PlayerLod00.ooo', 'PlayerLod01.ooo', 'Tex.pak', 'ScoreName.dds')}
        repl[names['Player.ini']] = INI
        # umpire / TV lines that say "Tukur": cues renamed to ones that do not exist, so nobody is called by the wrong name
        for n in ('SoundScore.pml', 'Soundevent.pml'):
            d = p.data(names[n])
            repl[names[n]] = d.replace(b'_Tukur_', b'_Nadal_') if n == 'SoundScore.pml' else re.sub(rb'(TV \w+ )Tukur', rb'\1Nadal', d)
        m.write(rel, fe.rebuild(rd(base(rel)), repl))


def game_ini():
    rel = FILES[2]
    n0, p = fe.by_name(base(rel), 'TukurXX00')
    n1, _ = fe.by_name(base(rel), 'TukurXX01')
    v = lambda n, s: fe.dxt5_dds(p.data(n0[n + '.dds']), os.path.join(A, n + '.png'), (s, s))
    m.write(rel, fe.rebuild(rd(base(rel)), {n0['Player.ini']: INI, n1['Player.ini']: INI,
            n0['Vignette1.dds']: v('Vignette1', 256), n0['VignetteVisage.dds']: v('VignetteVisage', 64)}))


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
    for x in list(re.finditer(rb'#\^T\. Tukur\x00', data)):              # TPLayerInfo rows
        f = x.start() - 2
        m.set_field(out, f, 'R. Nadal')
        f = (f + 4 + len('T. Tukur') + 1 + 3) & ~3
        assert fe.sval(data, f) == 'Tukur'
        m.set_field(out, f, STYLE)
        f = (f + 4 + 6 + 3) & ~3
        assert fe.sval(data, f) == 'Tuk'
        m.set_field(out, f, 'Nad')
        n += 1
    if n:
        print('  Db.wad PlayerList: %d filas -> R. Nadal' % n)
    recs, at = records(data)
    for t in m.PLAYER_TYPES:
        if ('TukurXX', t) not in recs:
            continue
        r = {w: recs[(w, t)] for w in ORDER}
        f = {w: fe.fields(data, r[w]) for w in ORDER}
        old = sorted(ORDER, key=lambda w: int(fe.sval(data, f[w][0xBF396750])))
        assert old == ['Kuerten', 'GrosJea', 'BlakeXX', 'Robredo', 'TukurXX'], old
        # 1) row tables: the five entries (consecutive) in the new order
        tables = 0
        for p in at.get(r['Kuerten'], []):
            if [W(p + 4 * k) for k in range(5)] == [r[w] for w in old]:
                for k, w in enumerate(ORDER):
                    struct.pack_into('<I', out, p + 4 * k, r[w])
                tables += 1
        assert tables, 'row table not found'
        # 2) ranking numbers follow the new order
        for key in fe.RANK_KEYS:
            v = [fe.sval(data, f[w][key]) for w in old]
            for k, w in enumerate(ORDER):
                m.set_field(out, f[w][key], v[k])
        # 3) Nadal's profile
        tk = f['TukurXX']
        for key in (k for k in COPY_ROBREDO if k in tk):
            m.set_field(out, tk[key], fe.sval(data, f['Robredo'][key]))
        # the top row holds the 8 players of the first category: Robredo takes Tukur's (else he disappears from the grid)
        for key in (k for k in CATEGORY if k in tk):
            m.set_field(out, f['Robredo'][key], fe.sval(data, tk[key]))
        for key, v in PROFILE.items():
            m.set_field(out, tk[key], v)
        # the style name was empty (no room): new field appended to the table, the record points to it
        nf = W(r['TukurXX'] + 4)
        k = next(k for k in range(nf) if W(W(r['TukurXX'] + 12 + 4 * k)) == fe.STYLE)
        while len(out) % 4:
            out.append(0)
        struct.pack_into('<I', out, r['TukurXX'] + 12 + 4 * k, len(out))
        s = STYLE.encode() + b'\0'
        out += struct.pack('<I', fe.STYLE) + s + b'\0' * (-len(s) % 4)
        # 4) attributes
        na = 0
        for k in range(W(r['TukurXX'])):
            c = fe.fields(data, W(r['TukurXX'] + 12 + 4 * (nf + k)))
            nm = fe.sval(data, c[m.ATTR_NAME])
            if nm in ATTR:
                m.set_field(out, c[m.ATTR_VALUE], str(ATTR[nm]))
                na += 1
        print('  Db.wad tipo %08x: %d tabla(s) reordenadas, %d atributos' % (t, tables, na))
        n += 1
    return bytes(out) if n else None


def rui():
    for rel in RUIS:
        if not os.path.exists(base(rel)):
            continue
        t = rd(base(rel))
        t2 = re.sub(rb'(PAM_3138301396 = \{ L")Teni"', rb'\1Rafael"', t)
        t2 = re.sub(rb'(PAM_991031792 = \{ L")Tukur"', rb'\1Nadal"', t2)
        assert t2 != t, rel
        m.write(rel, t2)


REGLAS = '''# Latigazo de Nadal con mas fuerza (lo lee TopSpinCore.dll al empezar cada partido). Sin este archivo pega como siempre.
# Se aplica a los drives con latigazo a los que llega muy justo despues de correr. No cambia adonde va la pelota.
# Fuerza respecto de un drive normal: 1.15 = 15 % mas rapido.
potencia_latigazo = 1.15
# Metros que tuvo que correr hacia el costado desde que le pego el rival.
corrida_metros = 3.5
# Velocidad (metros por segundo) a la que todavia venia corriendo justo antes de pegarle (si llega estirado vale igual).
apuro = 2.5
# Tiro fuerte de drive de Nadal (R2 / RT) con mas top spin (el de reves y las voleas no cambian). Rige entero si suelta en la zona naranja y baja en proporcion cuanto mas lejos suelta.
# Cuanto gira de mas la pelota (1 = como siempre).
efecto_riesgo = 1.4
# Cuanto mas rapido cae en el aire (1 = como siempre).
caida_riesgo = 1.15
# Cuanto mas empinada sale del pique (1 = como siempre; 1.2 = pica cerca de un quinto mas alto).
pique_riesgo = 1.2
# Cuanto peor sale la respuesta del rival con un R2 perfecto: 0.12 = 12 % mas lenta y menos precisa (0 = nada).
respuesta_peor = 0.12
'''.replace('\n', '\r\n').encode('ascii')


def rule_files(new, adb):
    import moves as mv
    ids = sorted(new[i] for i in mv.LASSO + mv.CLAY)
    m.write(FILES[-2], b'Nadal: estilo de juego propio (golpes y corrida)\r\nlatigo = ' + ' '.join(map(str, ids)).encode()
            + b'\r\ndrive = ' + ' '.join(map(str, sorted({x[0] for x in mv.drives(adb)[0]}))).encode() + b'\r\n')
    m.write(FILES[-1], REGLAS)


def moves():
    """His own strokes and run: GamePart.wad (Player.art, Player.adb); nadal_moves.txt turns on the matching patch of the
    port (core_main.cpp: the style 102 also picks its own running rules)."""
    import moves as mv
    rel = FILES[-3]
    names, p = fe.by_name(base(rel))
    art, new = mv.build_art(p.data(names['Player.art']), p.data(names['Player.evx']))
    adb = mv.build_adb(p.data(names['Player.adb']), new)
    m.write(rel, fe.rebuild(rd(base(rel)), {names['Player.art']: art, names['Player.adb']: adb}))
    rule_files(new, adb)


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
    else:
        backup()
        wads()
        game_ini()
        rel = FILES[3]
        m.write(rel, m.repack(base(rel), patch_db))
        rui()
        moves()
