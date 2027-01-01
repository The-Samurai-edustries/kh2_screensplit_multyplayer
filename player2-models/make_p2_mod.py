"""Makes a player 2 version of a Sora model mod for OpenKH: every P_EX100... file becomes P2_EX100..., so only player 2 wears it.
Drag the Sora mod's folder (the one with mod.yml) onto "Drag a Sora mod here.bat", or:  py -3 make_p2_mod.py MODFOLDER [OUTFOLDER]
The new mod lands next to the old one. The old one is only read. By Samurai (E-Dustries), made with Claude."""
import os, re, shutil, struct, sys
SORA = re.compile(r"^((?:remastered/)?obj/)P_((?:EX100(?:_(?:NM|XM|TR|WI))?(?:_(?:BTLF|MAGF|TRIF|ULTF|HTLF|KH1F))?)|LK100)(\.(?:mdlx|a\.\w+))((?:/.*)?)$", re.I)

def plain(v):         # a yaml value without its quotes or the comment behind it
    v = v.strip(); m = re.match(r"""(["'])(.*?)\1\s*(?:#.*)?$""", v)
    return (m[2].replace("''", "'") if m[1] == "'" else m[2]) if m else re.sub(r"\s+#.*$", "", v)

def value(text, key):
    m = re.search(r"^%s:[ \t]*(.*)$" % key, text, re.M)
    return plain(m[1]) if m else ""

def assets(text):      # the part of mod.yml that matters here: [names, method, [sources]] per file; "multi:" adds more names
    out = []; top = None; section = ""
    for line in text.replace("\r\n", "\n").split("\n"):
        m = re.match(r"^(\s*)(-\s+)?(\w+):\s*(.*?)\s*$", line)
        if not m or line.lstrip().startswith("#"): continue
        pad, dash, key, val = len(m[1]), bool(m[2]), m[3], plain(m[4])
        if key == "assets" and not dash: top = -1; continue
        if top is None: continue
        if not dash and pad == 0 and out and key not in ("name", "method", "source"): break      # the next part of the file
        if dash and (top == -1 or pad == top): top = pad; out.append([[], "copy", []])
        if not out: continue
        first = pad == top if dash else pad == top + 2
        if first: section = key       # the asset's own key we are under: "source" or "multi"
        if key == "name":
            out[-1][0 if first or section == "multi" else 2].append(val.replace("\\", "/"))
        elif key == "method" and first: out[-1][1] = val.lower()
    return out

def strips(mdlx):      # a model's own textures (how many) and its face/crown strips: [(texture, frames, width, height)]
    d = open(mdlx, "rb").read(); out = []
    for k in range(struct.unpack_from("<I", d, 4)[0] if d[:4] == b"BAR\1" else 0):
        kind, _, _, off, size = struct.unpack_from("<HH4sII", d, 16 + 16 * k)
        if kind != 7 or not size: continue
        b = d[off:off + size]; p = b.find(b"TEXA")
        while p >= 0:
            out.append(struct.unpack_from("<H", b, p + 10) + struct.unpack_from("<H", b, p + 22) + struct.unpack_from("<HH", b, p + 28)); p = b.find(b"TEXA", p + 4)
        return struct.unpack_from("<I", b, 12)[0], out
    return 0, out

def picture(f):        # width, height of a .dds or .png
    b = open(f, "rb").read(24)
    if b[:4] == b"DDS ": return struct.unpack_from("<II", b, 12)[::-1]
    return struct.unpack_from(">II", b, 16) if b[:4] == b"\x89PNG" else (0, 0)

def reorder(todo):
    """OpenKH before March 2025 numbered a model's HD pictures: all textures, then all strips. Since then: each strip right after its texture.
    An old mod gets a grey face when Sora blinks. Renumbers a model only if its pictures' shapes fit the old order and not the new one."""
    done = []
    for f, n in sorted({x for x in todo if x[1].startswith("obj/") and x[1].endswith(".mdlx")}):
        pics = {}
        for x in todo:
            m = re.match(re.escape("remastered/" + n) + r"/-(\d+)(\.\w+)$", x[1])
            if m: pics[int(m[1])] = (x, m[2])
        try:
            bases, anim = strips(f)
            if sorted(pics) != list(range(bases + len(anim))) or len({e.lower() for _, e in pics.values()}) != 1: continue
            order = []
            for i in range(bases): order += [i] + [bases + k for k, a in enumerate(anim) if a[0] == i]
            size = {i: picture(x[0]) for i, (x, _) in pics.items()}
        except (struct.error, OSError): continue
        fits = lambda i, a: size[i][0] > 0 and size[i][0] * a[1] * a[3] == size[i][1] * a[2]
        if len(order) != len(pics) or not all(fits(bases + k, a) for k, a in enumerate(anim)): continue
        if all(fits(order.index(bases + k), a) for k, a in enumerate(anim)): continue
        for x, _ in pics.values(): todo.remove(x)
        todo += [(pics[old][0][0], "remastered/%s/-%d%s" % (n, new, pics[old][1])) for new, old in enumerate(order)]
        done.append(os.path.basename(n)[3:-5])
    return done

def make(src, dst=None):
    src = os.path.abspath(src); y = os.path.join(src, "mod.yml")
    if not os.path.isfile(y): return "That folder has no mod.yml. Drag the folder of an OpenKH mod here (openkh/mods/kh2/...)."
    text = open(y, encoding="utf-8-sig").read(); dst = os.path.abspath(dst or src + " (player 2)")
    if os.path.exists(dst): return "There is already a folder %s\nDelete or rename it first." % dst
    todo, odd, gone = [], [], []
    for names, method, source in assets(text):
        for name in names:
            m = SORA.match(name)
            if not m: continue
            if method != "copy" or len(source) != 1: odd.append(name); continue
            f = os.path.normpath(os.path.join(src, source[0]))
            if not f.startswith(src + os.sep): odd.append(name)
            elif not os.path.isfile(f): gone.append(name)
            else: todo.append((f, m[1].lower() + "P2_" + m[2].upper() + m[3].lower() + m[4]))
    todo = sorted(set(todo)); fixed = reorder(todo)
    looks = sorted({os.path.basename(n)[3:-5] for _, n in todo if n.startswith("obj/") and n.endswith(".mdlx")})
    if not looks: return "This mod doesn't replace Sora's model (P_EX100.mdlx and friends) in a way I can copy. Nothing was made."
    for f, n in todo: os.makedirs(os.path.dirname(os.path.join(dst, n)), exist_ok=True); shutil.copyfile(f, os.path.join(dst, n))
    t, a = value(text, "title"), value(text, "originalAuthor"); q = lambda s: '"%s"' % s.replace("\\", "").replace('"', "'")
    with open(os.path.join(dst, "mod.yml"), "w", encoding="utf-8", newline="\n") as o:
        o.write("title: %s\noriginalAuthor: %s\ndescription: \"Player 2 only. Needs the KH2 co-op mod, E-Dustries build .49 or newer.\"\ngame: kh2\nassets:\n" % (q((t or os.path.basename(src)) + " (player 2)"), q(a or "unknown")))
        for _, n in sorted(set(todo), key=lambda x: x[1]): o.write("- name: %s\n  method: copy\n  source:\n  - name: %s\n" % (n, n))
    r = ["Done: %s" % dst, "Looks in it: " + ", ".join(looks)]
    if "EX100" not in looks: r.append("Note: no normal Sora (P_EX100) in this mod, so player 2 only changes in those worlds and forms.")
    if fixed: r.append("Fixed the grey face of older mods (HD pictures in the order from before March 2025): " + ", ".join(fixed))
    if odd: r.append("Left out, not a plain file copy: " + ", ".join(odd))
    if gone: r.append("Left out, the file is missing in the mod: " + ", ".join(gone))
    r.append("\nNow in OpenKH's Mods Manager: tick the new mod, untick the old one (or player 1 wears it too), and press Build.")
    return "\n".join(r)

if __name__ == "__main__":
    print(make(*sys.argv[1:3]) if len(sys.argv) > 1 else __doc__)
