# Juan Martin del Potro (user's model Delpo\) into the game, in place of Jan-Michael Gambill (files Gambill00/01), who was already called
# "JM. Del Potro" (mod_player_name.py).
#   python port\tools\delpotro\mod_delpotro.py            installs into port\bin\override (LAST one: after Federer, Nadal and Djokovic)
#   python port\tools\delpotro\mod_delpotro.py --undo     puts back the override files saved in backup\ (state before this mod)
# Model, textures, portraits, his own strokes, serve and run (src\golpes.py, src\saque.py) and his height, 1.98 m (port\src\delpotro.cpp).
# Attributes: ATTR below (the menu shows value / 2 stars and the game stops at 10; the forehand's stars above 5 and his R2 rules are in
# delpotro_reglas.txt, port\src\delpotro.cpp). Style 105 -> 118, a number the port gives to him alone (port\src\djokovic.cpp).
# mod_djokovic.py, mod_nadal.py rebuild GamePart.wad and Db.wad from their own backups: after running them, run this one again
# with an empty backup\ (delete it only then).
import os, re, shutil, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
T = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(T, 'retratos'), os.path.join(T, 'federer'), T]
import mod_player_name as m
import mod_federer as fe
if 'TOPSPIN_OVERRIDE' in os.environ:
    m.OUT = os.path.abspath(os.environ['TOPSPIN_OVERRIDE'])
A, BK = os.path.join(HERE, 'assets'), os.path.join(HERE, 'backup')
W_ = os.path.join('Media', 'Wads')
WADS = [os.path.join(W_, 'Players', 'Gambill%s.wad' % o) for o in ('00', '01')]
INI_WAD, DB_WAD, PART_WAD = (os.path.join(W_, n) for n in ('GameIni.wad', 'Db.wad', 'GamePart.wad'))
RULES, MOVES = 'delpotro_reglas.txt', 'delpotro_moves.txt'
FILES = WADS + [INI_WAD, DB_WAD, PART_WAD, RULES, MOVES]
STYLE, HEIGHT = '118', 0x76508B38
ATTR = {                                  # stars x 2: forehand 5 (+2 in the rules), backhand 3, serve 4, volley 3
    'Forehand': 10, 'ForehandPower': 10, 'ForehandAccuracy': 10, 'ForehandAngle': 10, 'ForehandFx': 10,
    'Backhand': 6, 'BackhandPower': 6, 'BackhandAccuracy': 6, 'BackhandAngle': 6, 'BackhandFx': 6,
    'Serve': 8, 'ServePower': 9, 'ServeAccuracy': 8, 'ServeAngle': 8, 'ServeFx': 7, 'ServeMastery': 8,
    'Volley': 6, 'VolleyPower': 6, 'VolleyAccuracy': 6, 'VolleyAngle': 6, 'VolleyFx': 6, 'VolleyMastery': 6}
SPEED = ('MoveSpeed', 'AccelSpeed', 'Endurance')                      # copied from Federer's record (ChangXX)
INI = (b'[General]\r\n\r\nNewLod = 1\r\n\r\nShadow = ShadowTShirtShort.ooo\r\nName = Gambill\r\nShortName = DPo\r\n'
       b'LongName = JM. Del Potro\r\n\r\n\r\n')
REGLAS = '''# Del Potro (lo lee TopSpinCore.dll al empezar cada partido). Sin este archivo juega como los demas y tiene la altura de todos.
# Altura en metros. El esqueleto del juego mide 1.85; crecen juntos el cuerpo, la raqueta y el punto donde le pega a la pelota.
altura = 1.98
# Velocidad al correr contra la de otro jugador con su misma ficha (la de Federer): 0.97 = 3% mas lento.
velocidad = 0.97
# Estrellas de derecha. El juego llega a 5: cada una de mas suma 5% de velocidad y saca un 30% de error (tiros comunes de derecha).
estrellas_derecha = 7
# R2 / RT: potencia contra la de un R2 normal, de derecha y de reves.
r2_derecha = 1.10
r2_reves = 0.80
# Segundo R2: despues de soltar el primero en la zona naranja la barra vuelve a correr; hay que tocar R2 en la linea.
# Potencia total si los dos salen perfectos (ademas, no se puede ir afuera). Si el segundo no es perfecto suma una parte.
doble_r2 = 1.40
doble_r2_reves = 1.40
# Segundos que tarda la segunda barra en llegar a la linea (si la pelota llega antes, corre mas rapido).
segundo_r2 = 0.40
# Cuando lo maneja la maquina: cada cuantos R2 perfectos intenta el segundo (0 a 1).
maquina_doble = 0.35
'''.replace('\n', '\r\n').encode('ascii')


def rd(p):
    with open(p, 'rb') as f:
        return f.read()


def backup():
    nt = os.path.join(BK, 'hecho.txt')
    if os.path.exists(nt):
        return
    note = []
    for rel in FILES:
        s, d = os.path.join(m.OUT, rel), os.path.join(BK, rel)
        if os.path.exists(s):
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.copy2(s, d)
        note.append('%s\t%d' % (rel, os.path.exists(s)))
    with open(nt, 'w') as f:
        f.write('\n'.join(note))


def base(rel):
    return os.path.join(BK, rel)


def put(rel, data):
    """A new file each time: the test runs have hard links to the old one."""
    p = os.path.join(m.OUT, rel)
    with open(p + '.tmp', 'wb') as f:
        f.write(data)
    os.replace(p + '.tmp', p)
    print(rel, len(data))


def undo():
    for line in open(os.path.join(BK, 'hecho.txt')):
        rel, had = line.rstrip('\n').split('\t')
        if had == '1':
            put(rel, rd(base(rel)))
        elif os.path.exists(os.path.join(m.OUT, rel)):
            os.remove(os.path.join(m.OUT, rel))
            print('quitado', rel)


def wads():
    for rel in WADS:
        n, p = fe.by_name(base(rel))
        repl = {n[x]: rd(os.path.join(A, x)) for x in ('PlayerLod00.ooo', 'PlayerLod01.ooo', 'Tex.pak', 'ScoreName.dds')}
        repl[n['Player.ini']] = INI
        d = p.data(n['SoundScore.pml'])                               # the umpire has no recording of his name: not "Gambill"
        assert d.count(b'_Gambill_') == 2
        repl[n['SoundScore.pml']] = d.replace(b'_Gambill_', b'_DelPotr_')
        put(rel, fe.rebuild(rd(base(rel)), repl))


def game_ini():
    repl = {}
    for w in ('Gambill00', 'Gambill01'):
        n, p = fe.by_name(base(INI_WAD), w)
        repl[n['Player.ini']] = INI
        if w == 'Gambill00':
            for f, s in (('Vignette1', 256), ('VignetteVisage', 64)):
                repl[n[f + '.dds']] = fe.dxt5_dds(p.data(n[f + '.dds']), os.path.join(A, f + '.png'), (s, s))
    put(INI_WAD, fe.rebuild(rd(base(INI_WAD)), repl))


def patch_db(data):
    W = lambda o: struct.unpack_from('<I', data, o)[0]
    out, done = bytearray(data), 0

    def attrs(who):
        for x in re.finditer(re.escape(struct.pack('<I', fe.CODENAME) + who + b'\0'), data):
            for p in range(0, len(data) - 4, 4):
                r = p - 28
                if W(p) == x.start() and r >= 0 and W(r + 8) in m.PLAYER_TYPES and 20 <= W(r + 4) <= 60 and W(r):
                    c = [fe.fields(data, W(r + 12 + 4 * (W(r + 4) + k))) for k in range(W(r))]
                    yield r, {fe.sval(data, f[m.ATTR_NAME]): f[m.ATTR_VALUE] for f in c}
    roger = {}
    for r, c in attrs(b'ChangXX'):
        roger = {k: fe.sval(data, c[k]) for k in SPEED}
    for r, c in attrs(b'Gambill'):
        assert fe.sval(data, c['Style']) == '105', fe.sval(data, c['Style'])
        new = dict({k: str(v) for k, v in ATTR.items()}, Style=STYLE, **roger)
        for k, v in new.items():
            m.set_field(out, c[k], v)
        f = fe.fields(data, r)
        if HEIGHT in f:                                               # height of his profile, cm
            m.set_field(out, f[HEIGHT], '198')
        done += 1
        print('  Db.wad: ficha de Del Potro, velocidad de Federer %s' % roger)
    return bytes(out) if done else None


def moves():
    sys.path.insert(0, os.path.join(HERE, 'src'))
    import golpes as mv
    n, p = fe.by_name(base(PART_WAD))
    art, new = mv.build_art(p.data(n['Player.art']), p.data(n['Player.evx']))
    adb, back = mv.build_adb(p.data(n['Player.adb']), new)
    straight = (423, 439, 848)                                        # runs straight ahead and back: they start more slowly
    kinds = (('reves', back), ('pasos', [new[i] for i in mv.LOW]), ('corridas', [new[i] for i in mv.RUNS if i not in straight]),
             ('corridas_rectas', [new[i] for i in straight]))
    put(MOVES, ''.join('%s = %s\r\n' % (k, ' '.join(map(str, v))) for k, v in kinds).encode())
    put(PART_WAD, fe.rebuild(rd(base(PART_WAD)), {n['Player.art']: art, n['Player.adb']: adb}))


if __name__ == '__main__':
    if sys.argv[1:] not in ([], ['--undo']):
        sys.exit('uso: mod_delpotro.py [--undo]')
    if '--undo' in sys.argv:
        undo()
    else:
        backup()
        wads()
        game_ini()
        db = m.repack(base(DB_WAD), patch_db)
        assert db, 'no encontre su ficha'
        put(DB_WAD, db)
        moves()
        put(RULES, REGLAS)
