"""KH2 Boss Picker, the launcher (Boss Picker.bat starts it). By Samurai (E-Dustries), made with Claude.
Finds the game, copies your saves to backups/, switches the co-op mod's boss picker on (a small text file in the game folder), starts the game and
the window, and takes the file away again when the game closes. If your save changed in between, it asks which one to keep.
  py -3 start.py [game folder]"""
import ctypes, glob, hashlib, os, re, shutil, subprocess, sys, time, tkinter as tk
from tkinter import filedialog, messagebox
HERE = os.path.dirname(os.path.abspath(__file__)); EXE = "KINGDOM HEARTS II FINAL MIX.exe"; REMEMBER = os.path.join(HERE, "game-folder.txt"); NAME = "KH2 Boss Picker"
root = tk.Tk(); root.withdraw(); root.attributes("-topmost", True)

def stop(text): messagebox.showinfo(NAME, text, parent=root); sys.exit(1)
def running(): return EXE.lower() in subprocess.run(["tasklist", "/fi", "imagename eq " + EXE, "/fo", "csv", "/nh"], capture_output=True, text=True, creationflags=0x08000000).stdout.lower()
def is_game(p): return bool(p) and os.path.exists(os.path.join(p, EXE))
def find():
    tries = sys.argv[1:2]
    try: tries.append(open(REMEMBER, encoding="utf-8").read().strip())
    except OSError: pass
    try:
        import winreg
        steam = winreg.QueryValueEx(winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"), "SteamPath")[0]
        libs = [steam] + [m.replace("\\\\", "\\") for m in re.findall(r'"path"\s+"([^"]+)"', open(os.path.join(steam, "steamapps", "libraryfolders.vdf"), encoding="utf-8").read())]
        for l in libs: tries += [os.path.dirname(x) for x in glob.glob(os.path.join(glob.escape(l), "steamapps", "common", "KINGDOM HEARTS*", EXE))]
    except OSError: pass
    for p in tries:
        if is_game(p): return os.path.abspath(p)
    messagebox.showinfo(NAME, "I can't find Kingdom Hearts 1.5+2.5 ReMIX by myself.\nPlease show me the game's folder, the one with\n" + EXE, parent=root)
    p = filedialog.askdirectory(parent=root, title="Folder of Kingdom Hearts HD 1.5+2.5 ReMIX")
    if not is_game(p): stop("That folder doesn't have " + EXE + " in it.\nNothing was changed.")
    with open(REMEMBER, "w", encoding="utf-8") as f: f.write(p)
    return os.path.abspath(p)
def saves():
    b = ctypes.create_unicode_buffer(260); ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, b)     # Documents, wherever it is
    return glob.glob(os.path.join(glob.escape(b.value), "My Games", "KINGDOM HEARTS HD 1.5+2.5 ReMIX", "**", "KHIIFM_WW.png"), recursive=True)
def sha(p): return hashlib.sha256(open(p, "rb").read()).hexdigest()

game = find(); order, status = os.path.join(game, "kh2coop_boss.txt"), os.path.join(game, "kh2coop_boss_status.txt")
if running(): stop("Kingdom Hearts II is already running.\nClose it first, then start the Boss Picker again.")
if not all(os.path.exists(os.path.join(game, f)) for f in ("dinput8.dll", "kh2coop_core.dll")): stop("The Boss Picker needs the co-op mod (E-Dustries build) in the game folder:\n%s\n\nInstall that first." % game)
if b"kh2coop_boss.txt" not in open(os.path.join(game, "kh2coop_core.dll"), "rb").read(): stop("This co-op mod is too old for the Boss Picker.\nIt needs the E-Dustries build .46 or newer.")

kept = {}; folder = os.path.join(HERE, "backups", time.strftime("%Y-%m-%d_%H%M%S"))
for i, s in enumerate(saves()):
    os.makedirs(folder, exist_ok=True); c = os.path.join(folder, "%d_KHIIFM_WW.png" % i); shutil.copy2(s, c)
    if sha(c) != sha(s): stop("I couldn't make a safe copy of your save, so I stopped here.\nNothing was changed.")
    kept[s] = c
if kept:
    with open(os.path.join(folder, "where they came from.txt"), "w", encoding="utf-8") as f: f.writelines("%s  <-  %s\n" % (os.path.basename(c), s) for s, c in kept.items())

window = None
try:
    with open(order, "w", newline="\n") as f: f.write("0 255 0 0 0 0 0 0 0 0 0\n")
    try: subprocess.Popen([os.path.join(game, EXE)], cwd=game)
    except OSError as e: stop("The game didn't start:\n%s" % e)
    t = time.time()
    while not running():
        if time.time() - t > 90: stop("The game didn't start. Is Steam running?")
        time.sleep(1)
    window = subprocess.Popen([sys.executable, "-I", os.path.join(HERE, "picker.py"), game])
    while running(): time.sleep(1.5)
finally:
    for f in (order, order + ".new", status):       # the window closes by itself when the first one is gone
        for _ in range(20):
            try: os.remove(f); break
            except FileNotFoundError: break
            except OSError: time.sleep(.2)
time.sleep(1)
changed = [s for s in kept if os.path.exists(s) and sha(s) != sha(kept[s])]
if changed and messagebox.askyesno(NAME, "You saved your game while picking bosses.\n\nPut your save from BEFORE this session back?\n\nYes: the old save comes back, the new one goes into the backup folder.\nNo: your new save stays.", default="no", parent=root):
    for s in changed:
        shutil.copy2(s, kept[s].replace("_KHIIFM", "_from the session_KHIIFM")); shutil.copyfile(kept[s], s)
    ok = all(sha(s) == sha(kept[s]) for s in changed)
    messagebox.showinfo(NAME, "Done, your save from before is back." if ok else "Something went wrong.\nYour save from before is safe in:\n" + folder, parent=root)
