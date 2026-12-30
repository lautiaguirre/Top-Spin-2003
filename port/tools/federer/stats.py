# Federer's attributes (Db.wad, record ChangXX), 0-10; the menu shows value / 2 stars. Only his record is touched; running it twice is harmless.
#   python port\tools\federer\stats.py            port\bin\override   (mod_djokovic.py also calls it, because it rebuilds Db.wad)
#   python port\tools\federer\stats.py --pc       "Top Spin (PC)\override" too
# port\src\federer.cpp recognises him by Backhand = Volley = Serve, all above Forehand: CHANGE BOTH FILES TOGETHER.
import os, re, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.dirname(HERE)]
import mod_player_name as m
import mod_federer as fe

REL = os.path.join('Media', 'Wads', 'Db.wad')
ATTR = {
    'Forehand': 9,                                                             # as it was (4 stars)
    'Serve': 10, 'ServePower': 10, 'ServeAccuracy': 10, 'ServeAngle': 10, 'ServeFx': 9, 'ServeMastery': 10,
    'Backhand': 10, 'BackhandPower': 10, 'BackhandAccuracy': 10, 'BackhandAngle': 10, 'BackhandFx': 9,
    'Volley': 10, 'VolleyPower': 10, 'VolleyAccuracy': 10, 'VolleyAngle': 10, 'VolleyFx': 10, 'VolleyMastery': 10,
}


def patch(data):
    W = lambda o: struct.unpack_from('<I', data, o)[0]
    out, done = bytearray(data), 0
    for x in re.finditer(re.escape(struct.pack('<I', fe.CODENAME) + b'ChangXX\0'), data):
        for p in range(0, len(data) - 4, 4):
            r = p - 28
            if W(p) != x.start() or r < 0 or W(r + 8) not in m.PLAYER_TYPES or not 20 <= W(r + 4) <= 60 or not W(r):
                continue
            left = dict(ATTR)
            for k in range(W(r)):
                c = fe.fields(data, W(r + 12 + 4 * (W(r + 4) + k)))
                name = fe.sval(data, c[m.ATTR_NAME])
                if name in left:
                    m.set_field(out, c[m.ATTR_VALUE], str(left.pop(name)))
            assert not left, left
            done += 1
    if done:
        print('  Db.wad: %d ficha(s) de Federer' % done)
    return bytes(out)


def install(folder):
    path = os.path.join(folder, REL)
    print(path)
    new = m.repack(path, patch)
    if new is None:
        print('  sin cambios')
        return
    with open(path + '.tmp', 'wb') as f:        # a new file: the test runs have hard links to the old one
        f.write(new)
    try:
        os.replace(path + '.tmp', path)
    except PermissionError:
        os.remove(path + '.tmp')
        print('  NO INSTALADO: el juego lo tiene abierto, repetir cuando se cierre')


if __name__ == '__main__':
    if '--pc' in sys.argv:
        install(os.path.join(m.ROOT, 'Top Spin (PC)', 'override'))
    install(m.OUT)
