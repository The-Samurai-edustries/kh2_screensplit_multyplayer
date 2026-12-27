"""Build the E-Dustries download: dist/KH2-Co-op-<version>.zip (ready to play, with the Boss Picker and the player 2 model helper).
usage: python src/tools/package_edustries.py   (from the repository root, best from a clean clone)"""
import hashlib, os, re, subprocess, sys, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "src", "kh2coop")
version = re.search(r'#define KH2COOP_VERSION "([^"]+)"', open(os.path.join(SRC, "core.cpp"), encoding="utf-8").read()).group(1)
for target in ("loader", ""):
    if subprocess.run(["cmd", "/c", os.path.join(SRC, "build.bat")] + ([target] if target else []), cwd=SRC).returncode:
        sys.exit("build failed: " + (target or "core"))
TOP, GAME = "KH2-Co-op-" + version, "copy into the game folder/"
files = {"READ ME FIRST.txt": "src/tools/READ ME FIRST.txt", GAME + "dinput8.dll": "src/kh2coop/build/dinput8.dll", GAME + "kh2coop_core.dll": "src/kh2coop/build/kh2coop_core.dll",
         GAME + "kh2coop.ini": "dist-template/kh2coop.ini", "LICENSE.txt": "LICENSE", "THIRD_PARTY_NOTICES.md": "THIRD_PARTY_NOTICES.md", "MINHOOK_LICENSE.txt": "src/third_party/minhook/LICENSE.txt"}
tracked = subprocess.run(["git", "ls-files", "boss-picker", "player2-models"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split("\n")
files.update({f: f for f in tracked if f})          # only what is on GitHub, never a stray file
os.makedirs(os.path.join(ROOT, "dist"), exist_ok=True)
out = os.path.join(ROOT, "dist", TOP + ".zip")
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for name, path in files.items():
        data = open(os.path.join(ROOT, path), "rb").read()
        if name.endswith((".bat", ".ini", ".txt")): data = data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        z.writestr(zipfile.ZipInfo(TOP + "/" + name, (2026, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED)
print(out, hashlib.sha256(open(out, "rb").read()).hexdigest())
