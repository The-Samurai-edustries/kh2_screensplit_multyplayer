"""Faster bosses for the KH2 Boss Picker: turns the game's own per-character speed dial (object +0x2a8, 1.0 = normal, the boss scripts use it too) up for
every boss body in the room, more as its health drops. Back to normal speed in shared moves (reaction commands, duels), so both stay in sync.
  py -3 turbo.py GAMEFOLDER [LOGFILE]     the level is read live from turbo.txt next to it: 0 off, 1 turbo (1.3 / 1.5 / 1.7), 2 hyper (1.6 / 1.9 / 2.3), or three own numbers
Only one copy runs at a time (two would multiply each other's speeds), never above 4x, and turbo-state.json remembers what was written, so a restarted copy
doesn't take the turbo speed for the boss's own. Only works while the boss picker is switched on in the co-op mod. Ends with the game."""
import ctypes as C, json, os, re, struct, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)) + "/"; G = sys.argv[1].rstrip("/\\") + "/"
LEVEL = {0: (1, 1, 1), 1: (1.3, 1.5, 1.7), 2: (1.6, 1.9, 2.3)}
o = subprocess.run(["tasklist", "/fi", "imagename eq KINGDOM HEARTS II FINAL MIX.exe", "/fo", "csv", "/nh"], capture_output=True, text=True).stdout.split('","')
if len(o) < 2: sys.exit("the game is not running")
L = open(G + "kh2coop.log", encoding="utf-8", errors="replace").read()
if "jefes: selector activado" not in L: sys.exit("the boss picker is off: nothing done")
B = int(re.findall(r"base=(\w+)", L)[-1], 16); V = lambda a: a - 0x140000000 + B
k = C.WinDLL("kernel32", use_last_error=True); k.OpenProcess.restype = C.c_void_p; k.GetExitCodeProcess.argtypes = [C.c_void_p, C.c_void_p]; H = C.c_void_p(k.OpenProcess(0x438, False, int(o[1])))
only = k.CreateMutexW(None, False, "Local\\kh2_turbo")
if C.get_last_error() == 183: sys.exit("already running: just change turbo.txt")
def rd(a, n):
    b = C.create_string_buffer(n); g = C.c_size_t(); return b.raw if k.ReadProcessMemory(H, C.c_void_p(a), b, n, C.byref(g)) else None
def get(f, a):
    d = rd(a, struct.calcsize(f)); return struct.unpack(f, d) if d else (0,) * len(struct.unpack(f, bytes(struct.calcsize(f))))
def wr(a, v): b = struct.pack("<f", v); g = C.c_size_t(); k.WriteProcessMemory(H, C.c_void_p(a), b, 4, C.byref(g))
T = get("<64Q", V(0x142b0d720)); hp = lambda h: T[(h >> 25) & 63] + (h & 0x1ffffff) if h else 0
log = open(sys.argv[2], "a", buffering=1) if len(sys.argv) > 2 else None
def level():
    try: w = open(HERE + "turbo.txt").read().split()
    except OSError: return LEVEL[0]
    try: return tuple(min(3.0, max(.3, float(x))) for x in w) if len(w) == 3 else LEVEL.get(int(w[0]), LEVEL[0])
    except (ValueError, IndexError): return LEVEL[0]
def bosses():
    r = []; o = get("<Q", V(0x142a171c8))[0]; n = 0
    while o and n < 600:
        e = hp(get("<I", o + 8)[0]); nm = (rd(e + 8, 32) or b"").split(b"\0")[0]
        if nm.startswith(b"B_") and get("<Q", o + 0x5c0)[0]: r.append(o)
        o = hp(get("<I", o + 0xa90)[0]); n += 1
    return r
try: W = {int(a): v for a, v in json.load(open(HERE + "turbo-state.json")).get(o[1], {}).items()}    # what an earlier copy left: object -> [written, own]
except (OSError, ValueError): W = {}
base, mine, last, lv, t0, tick, bs = {}, {}, None, level(), time.time(), 0, []; code = C.c_ulong(259)
while code.value == 259:
    if tick % 40 == 0: lv = level(); k.GetExitCodeProcess(H, C.byref(code))
    if tick % 10 == 0: bs = bosses(); mine = {b: v for b, v in mine.items() if b in bs}
    tick += 1; p = get("<Q", V(0x142a105d0))[0]; pa = get("<Iii", p + 0x17c)[1:] if p else (0, 0)
    for b in bs:
        now = get("<f", b + 0x2a8)[0]; ba = get("<ii", b + 0x180); h = get("<ii", get("<Q", b + 0x5c0)[0])
        if b not in mine and b in W and abs(now - W[b][0]) < 1e-4: base[b] = W[b][1]
        elif b not in mine or abs(now - mine[b]) > 1e-4: base[b] = now if .05 <= now <= 4 else 1.0     # the game's own script turned it
        part = h[0] / h[1] if h[1] > 0 else 1; x = lv[0] if part > .66 else lv[1] if part > .33 else lv[2]
        shared = pa[1] < 0 or ba[1] < 0
        if shared or h[0] <= 0: x = 1
        v = struct.unpack("<f", struct.pack("<f", min(4.0, base[b] * x)))[0]
        if abs(v - now) > 1e-4:
            W[b] = (v, base[b]); json.dump({o[1]: W}, open(HERE + "turbo-state.json", "w")); wr(b + 0x2a8, v)
        mine[b] = v; s = (round(v, 2), round(base[b], 2), ba, pa, h[0] if h[0] % 5 == 0 else None)
        if log and s[:4] != last: log.write("%.2f dial %.2f own %.2f boss anim %s sora anim %s hp %d/%d\n" % (time.time() - t0, v, base[b], ba, pa, *h)); last = s[:4]
    time.sleep(.004)
