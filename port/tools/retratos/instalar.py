# Puts the PLAYER SELECT pictures made by retratos.py (assets\Vignette1.png, VignetteVisage.png of each player) into GameIni.wad.
#   python port\tools\retratos\instalar.py          port\bin\override
#   python port\tools\retratos\instalar.py --pc     also "Top Spin (PC)"
# mod_djokovic.py calls install() at the end: it rebuilds GameIni.wad from its backup, which has Nadal's first pictures.
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
T = os.path.dirname(HERE)
sys.path[:0] = [os.path.join(T, 'federer'), T]
import mod_player_name as m
import mod_federer as fe
REL = os.path.join('Media', 'Wads', 'GameIni.wad')
WHO = {'TukurXX00': os.path.join(T, 'nadal', 'assets'), 'Robredo00': os.path.join(T, 'djokovic', 'assets'),
       'Houston00': os.path.join(T, 'djokovic', 'assets2026'), 'Gambill00': os.path.join(T, 'delpotro', 'assets')}


def install(folder):
    path = os.path.join(folder, REL)
    repl = {}
    for who, d in WHO.items():
        n, p = fe.by_name(path, who)
        for f, s in (('Vignette1', 256), ('VignetteVisage', 64)):
            repl[n[f + '.dds']] = fe.dxt5_dds(p.data(n[f + '.dds']), os.path.join(d, f + '.png'), (s, s))
        p.f.close()
    with open(path, 'rb') as f:
        new = fe.rebuild(f.read(), repl)
    with open(path + '.tmp', 'wb') as f:        # a new file: the test runs have hard links to the old one
        f.write(new)
    try:
        os.replace(path + '.tmp', path)
        print('retratos ->', path)
    except PermissionError:
        os.remove(path + '.tmp')
        print('  NO INSTALADO: el juego lo tiene abierto, repetir cuando se cierre')


if __name__ == '__main__':
    if '--pc' in sys.argv:
        install(os.path.join(m.ROOT, 'Top Spin (PC)', 'override'))
    install(m.OUT)
