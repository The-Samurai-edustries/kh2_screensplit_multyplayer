"""KH2 Boss Picker, the window. Started by start.py with the game folder; talks to the co-op mod through two small text files there
(see src/kh2coop/boss.cpp). It never touches the save. Boss speed is done by turbo.py, which it starts.  py -3 -I picker.py <game folder>"""
import ctypes, json, os, queue, subprocess, sys, threading, time, tkinter as tk
from tkinter import ttk
GAME = sys.argv[1]; HERE = os.path.dirname(os.path.abspath(__file__))
ORDER, STATUS = os.path.join(GAME, "kh2coop_boss.txt"), os.path.join(GAME, "kh2coop_boss_status.txt")
BOSSES = json.load(open(os.path.join(HERE, "bosses.json"), encoding="utf-8"))
BG, FG, DIM, HOT = "#1b1d2a", "#f2f2f7", "#9a9db5", "#ffcf5c"
KEYS = {1: (0x78, "retry"), 2: (0x79, "next"), 3: (0x7A, "weaken")}   # F9, F10, F11 (F7 and F8 belong to the co-op mod)

root = tk.Tk(); root.title("KH2 Boss Picker"); root.configure(bg=BG); root.geometry("760x600"); root.minsize(640, 480)
st = ttk.Style(); st.theme_use("clam")
st.configure("Treeview", background="#242738", fieldbackground="#242738", foreground=FG, rowheight=26, font=("Segoe UI", 11), borderwidth=0)
st.map("Treeview", background=[("selected", "#4b5bd6")]); st.configure("TButton", font=("Segoe UI", 11), padding=6)
st.configure("TCheckbutton", background=BG, foreground=FG, font=("Segoe UI", 10)); st.map("TCheckbutton", background=[("active", BG)])
st.configure("TRadiobutton", background=BG, foreground=FG, font=("Segoe UI", 10)); st.map("TRadiobutton", background=[("active", BG)])
later, god, speed = tk.BooleanVar(), tk.BooleanVar(), tk.IntVar(); now = {"boss": None}; order = {"n": int(time.time())}

left = tk.Frame(root, bg=BG); left.pack(side="left", fill="both", expand=True, padx=(12, 6), pady=12)
right = tk.Frame(root, bg=BG, width=290); right.pack(side="right", fill="y", padx=(6, 12), pady=12); right.pack_propagate(False)
bar = ttk.Scrollbar(left); bar.pack(side="right", fill="y")
tree = ttk.Treeview(left, show="tree", yscrollcommand=bar.set, selectmode="browse"); tree.pack(fill="both", expand=True); bar.config(command=tree.yview)
def lab(text="", size=11, col=FG, **k):
    l = tk.Label(right, text=text, bg=BG, fg=col, font=("Segoe UI", size), anchor="w", justify="left", wraplength=280); l.pack(fill="x", **k); return l
title = lab("Pick a boss", 15, HOT); state = lab("", 10, DIM, pady=(0, 8)); hp1 = lab(); hp2 = lab(); hpb = lab()
gauge = tk.Canvas(right, height=12, bg="#3a3d52", highlightthickness=0); gauge.pack(fill="x", pady=(2, 10))

def send(boss=None, weaken=0, refill=0, place=None):
    order["n"] = max(order["n"] + 1, int(time.time())); b = boss or now["boss"]
    go = [boss["w"], boss["r"], 0, boss["p"], boss["p"], boss["p"], 1] if boss else place or [255, 0, 0, 0, 0, 0, 0]
    line = " ".join(map(str, [order["n"], *go, int(god.get()), weaken, refill] + (b["ids"] if b else []))) + "\n"
    tmp = ORDER + ".new"
    with open(tmp, "w", newline="\n") as f: f.write(line)
    for _ in range(20):
        try: os.replace(tmp, ORDER); return
        except PermissionError: time.sleep(0.02)   # the game is reading it
def shown(): return [b for b in BOSSES if later.get() or b["when"] == 1]
def fill(*_):
    tree.delete(*tree.get_children()); worlds = {}
    for i, b in enumerate(BOSSES):
        if not later.get() and b["when"] != 1: continue
        if b["world"] not in worlds: worlds[b["world"]] = tree.insert("", "end", text=b["world"], open=True)
        tree.insert(worlds[b["world"]], "end", iid="b%d" % i, text=b["name"])
def fight(b): now["boss"] = b; title.config(text=b["name"]); send(b)
def go(*_):
    s = tree.selection()
    if s and s[0][0] == "b": fight(BOSSES[int(s[0][1:])])
def retry():
    if now["boss"]: fight(now["boss"])
def step(d=1):
    l = shown(); b = now["boss"]; b = l[(l.index(b) + d) % len(l)] if b in l else l[0]
    i = "b%d" % BOSSES.index(b); tree.selection_set(i); tree.see(i); fight(b)
def weaken(): send(weaken=1)
def garden(): now["boss"] = None; title.config(text="Pick a boss"); send(place=[4, 26, 29, -1, -1, -1, 1])
def but(text, f): ttk.Button(right, text=text, command=f).pack(fill="x", pady=2)
but("Fight this boss", go); but("Again  (F9)", retry); but("Next boss  (F10)", step); but("Boss almost dead  (F11)", weaken)
but("Refill HP, MP and Drive", lambda: send(refill=1)); but("Back to the Garden", garden)
ttk.Checkbutton(right, text="Players can't die", variable=god, command=lambda: send()).pack(fill="x", pady=(8, 0))
ttk.Checkbutton(right, text="Show later bosses (spoilers!)", variable=later, command=fill).pack(fill="x")
def turbo():     # live: the running copy reads the file, a second one ends by itself
    with open(os.path.join(HERE, "turbo.txt"), "w") as f: f.write(str(speed.get()))
    if speed.get(): subprocess.Popen([sys.executable, "-I", os.path.join(HERE, "turbo.py"), GAME], creationflags=0x08000000, stdin=-3, stdout=-3, stderr=-3)
row = tk.Frame(right, bg=BG); row.pack(fill="x", pady=(8, 0)); tk.Label(row, text="Boss speed:", bg=BG, fg=HOT, font=("Segoe UI", 10)).pack(side="left")
for i, t in enumerate(("Normal", "Turbo", "Hyper")): ttk.Radiobutton(row, text=t, value=i, variable=speed, command=turbo).pack(side="left", padx=(6, 0))
turbo(); tree.bind("<Double-1>", go); tree.bind("<Return>", go); fill()

def tick():
    try: d = {l.split()[0]: l.split()[1:] for l in open(STATUS) if l.strip()}
    except (OSError, IndexError): d = {}
    ready = d.get("ready") == ["1"]
    if not d: s = "Waiting for the game. Load a save, any save works."
    elif d["order"][0] == str(order["n"]) or d["order"][0] == "0" or order["n"] == start: s = "Ready." if ready else "The game is loading, or no save is loaded."
    else: s = "Sent. It starts when the game is free (not in a loading screen)."
    state.config(text=s); v = lambda k: [int(x) for x in d.get(k, ["0", "0"])]
    a, b, c = v("p1"), v("p2"), v("boss")
    hp1.config(text="Player 1:  %d / %d" % tuple(a) if a[1] else "Player 1:  -"); hp2.config(text="Player 2:  %d / %d" % tuple(b) if b[1] else "Player 2:  not joined")
    hpb.config(text="Boss:  %d / %d" % tuple(c) if c[1] else "Boss:  -"); gauge.delete("all")
    if c[1]: gauge.create_rectangle(0, 0, gauge.winfo_width() * max(0, c[0]) / c[1], 12, fill="#e2556d", width=0)
    while not q.empty(): {"retry": retry, "next": step, "weaken": weaken}[q.get()]()
    if not os.path.exists(ORDER): root.destroy(); return   # the game closed and start.py cleaned up
    root.after(200, tick)
q = queue.Queue(); start = order["n"]
def hotkeys():
    from ctypes import wintypes; u = ctypes.windll.user32; m = wintypes.MSG()
    for i, (vk, _) in KEYS.items(): u.RegisterHotKey(None, i, 0x4000, vk)
    while u.GetMessageW(ctypes.byref(m), None, 0, 0) > 0:
        if m.message == 0x312: q.put(KEYS[m.wParam][1])
threading.Thread(target=hotkeys, daemon=True).start(); tick(); root.mainloop()
