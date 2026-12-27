# Several short matches at the same time, one per bot, to gather shot statistics (TOPSPIN_SHOTLOG; see port\src\djokovic.cpp).
# A name that ends in 0 (RT0=RT) plays without Djokovic's rules, to compare.
#   python port\tests\par.py <seconds> <launchdata> [-norules] name=script ...        script: bot syntax of input.cpp for pad 1,
#                                                                       or one button: bot of djokovic.cpp, always in place
# Every copy uses its own folder (hard links of port\bin), so they do not share the emulated hard disk.
import os, re, subprocess, sys, time, shutil, collections
T = os.path.dirname(os.path.abspath(__file__)); PORT = os.path.dirname(T); ROOT = os.path.dirname(PORT); BIN = os.environ.get('TOPSPIN_BIN', os.path.join(PORT, 'bin'))   # TOPSPIN_BIN: a build in another folder
a = sys.argv[1:]; rules = '-norules' not in a; a = [x for x in a if x != '-norules']
secs, ld, jobs = int(a[0]), a[1], [x.split('=', 1) for x in a[2:]]
out = os.path.join(T, 'runs', 'par_' + time.strftime('%Y%m%d_%H%M%S')); procs = []
def link(src, dst):
    for d, ds, fs in os.walk(src):
        ds[:] = [x for x in ds if x != 'xboxhdd']; r = os.path.join(dst, os.path.relpath(d, src)); os.makedirs(r, exist_ok=True)
        for f in fs: os.link(os.path.join(d, f), os.path.join(r, f))
for n, s in jobs:
    b, r = os.path.join(out, n, 'bin'), os.path.join(out, n); os.makedirs(b)
    for f in ('TopSpin.exe', 'TopSpinCore.dll', ld): os.link(os.path.join(BIN, f), os.path.join(b, f))
    for f in ('symbols', 'override'): link(os.path.join(BIN, f), os.path.join(b, f))
    shutil.copytree(os.path.join(BIN, 'shadercache'), os.path.join(b, 'shadercache'))     # copied: the game writes in it
    if not rules or n.endswith('0'): os.remove(os.path.join(b, 'override', 'djokovic_reglas.txt'))
    e = dict(os.environ, TOPSPIN_RUNDIR=r, TOPSPIN_SHOTLOG='1', TOPSPIN_VOLUME='0', TOPSPIN_PADS='1', TOPSPIN_SCALE='1', TOPSPIN_SHOTEVERY=os.environ.get('SHOTS', '900000'), TOPSPIN_INPUT_GAME=s)
    if s in ('A', 'B', 'X', 'Y', 'LT', 'RT'): e.update(TOPSPIN_SHOTBOT='1', TOPSPIN_INPUT_GAME='6000~0/60000+60000:BOT_%s' % s)
    if 'P2' in os.environ: e.update(TOPSPIN_PADS='2', TOPSPIN_INPUT_GAME_P2=os.environ['P2'])
    procs.append(subprocess.Popen([os.path.join(b, 'TopSpin.exe'), '--game', os.path.join(ROOT, 'game'), '--xbe', 'TopSpin(Game).xbe', '--launchdata', os.path.join(b, ld)], cwd=b, env=e))
time.sleep(secs)
for p in procs: p.kill()
time.sleep(1)
C = collections.defaultdict(collections.Counter); print(out)
for n, _ in jobs:
    t = open(os.path.join(out, n, 'log_Game_1.txt'), encoding='utf8', errors='replace').read()
    for x in re.finditer(r'bounce \d+ style (\d+) type (\d) .* (NET|OUT|in|VOLLEY)\n', t): C[(n, {'116': 'Prime', '117': '2026'}.get(x[1], 'otro'), 'safe topspin slice drop lob risk'.split()[int(x[2])])][x[3]] += 1
    if 'exception' in t.lower(): print('  EXCEPCION en', n)
    shutil.rmtree(os.path.join(out, n, 'bin'), ignore_errors=True)
for k in sorted(C): print('  %-10s %-9s %-8s %s' % (*k, dict(C[k])))
