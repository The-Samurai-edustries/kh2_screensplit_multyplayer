// E-Dustries: off-screen marker for player 2. While both players share one screen the camera follows player 1, so
// player 2 can walk out of view. A blue reticle then slides along the screen edge towards player 2's Sora.
//
// It is one of the game's own reticles (dk::LockOn, 0x848 bytes, four sprites: ring +0, second mark +0x218, extras
// +0x430 / +0x650), taken from the game's pool (*0x140abe8a0: 34 objects, free count at +0x11a18). Type 0x19 is
// the bracket pair (blue in game); the player's own lock-on uses 1 / 5 / 0x17 / 0x1b (coloured rings).
//
// The game keeps a world position per sprite (+0x1f8) and projects it every update (0x14016b350) with the HUD
// manager's world -> GS matrix (+0x30). For the marker that step is replaced: player 2 is projected with the same
// matrix, in the same update, and the result is clamped to the screen edge, so it never lags behind the camera.
//
// Hidden = Obj2D flag 0x40 (the game's per-object hide); flag 2 stays the game's (group hide), so whatever hides
// the lock-on reticles also hides this one. It also follows player 1's HP gauge: no gauge, no marker.
#include "modules.h"
#include "game.h"
#include "marker_math.h"

using namespace kc;

namespace marker {

static const uintptr_t kHudManager = 0x140abcd20;
static const uintptr_t kPlayerGauge = 0x140abd248;
static const uintptr_t kPool = 0x140abe8a0;
static const uintptr_t kImage = 0x140abe898;
static const size_t kPoolFree = 0x11a18;
static const size_t kLockOnSize = 0x848;
static const size_t kSecond = 0x218;
static const int kType = 0x19;
static const int kDepth = 500;   // any distance inside the draw step's 1..4000000 (a real lock-on has a few hundred)
static const uint32_t kDead = 1, kGroupHidden = 2, kHidden = 0x40, kFrozen = 0x100;

using SpriteFn = void (*)(uintptr_t spr);
static SpriteFn o_SpriteWorld, o_LockOnFree, o_LockOnDraw;

static uintptr_t g_obj;    // our reticle, 0 = none
static uintptr_t g_pool;   // the pool it came from
static uintptr_t g_mgr;    // the HUD manager it is registered on (the game has two and switches *0x140abcd20)
static bool g_shown;
static float g_x, g_y;

static uint32_t& Flags(uintptr_t o) { return Field<uint32_t>(o, 0x10); }

void Forget() { g_obj = 0; g_shown = false; }

// HUD objects draw in the order of their task priority: lock-ons 0xfa0, command menu 0x14b7, gauges 0x1b58..0x1b62,
// screen-wide things 0x2328 and up. The marker registers just above the gauges, or they cover it.
static bool g_making;
int DrawPriority(int prio) { return g_making ? 0x1b80 : prio; }

static bool HudVisible() {
    uintptr_t gauge = Global<uintptr_t>(kPlayerGauge);
    return gauge && !(Flags(gauge) & (kDead | kGroupHidden | kHidden));
}

// Who player 2 is: the second Sora, or the party member they drive (Riku against Final Xemnas).
static uintptr_t Player2() { return party::P2Sora() ? party::P2Sora() : friendctl::Controlled() ? friendctl::Goofy() : 0; }

static void Hide() {
    if (g_obj) Flags(g_obj) |= kHidden;
    g_shown = false;
}

// The marker's own update: runs where the game would project the reticle's world position.
static void Update(uintptr_t spr) {
    if (Flags(spr) & kFrozen) return;   // as the original (the second mark stays frozen)
    uintptr_t p2 = Player2();
    Edge e = {false, 0, 0};
    if (p2 && !split::Running() && HudVisible()) {
        const float* pos = kh2::Pos(p2);
        float chest[3] = {pos[0], pos[1] - 100.0f, pos[2]};   // engine Y points down
        e = Place(&Field<float>(Global<uintptr_t>(kHudManager), 0x30), chest, g_shown);
    }
    if (!e.off) {
        Hide();
    } else {
        if (!g_shown) {   // appears: play the opening animation again
            GameFn<void (*)(uintptr_t, int)>(0x14016b270)(spr, kType);
            g_x = e.x; g_y = e.y;
            Flags(spr) &= ~kHidden;
            g_shown = true;
            static int n = 0;
            if (n++ < 10) Log("marcador P2: fuera de pantalla, borde (%d, %d)", (int)e.x, (int)e.y);
        }
        g_x += (e.x - g_x) * 0.5f;
        g_y += (e.y - g_y) * 0.5f;
        Field<int32_t>(spr, 0x1c0) = (int)g_x;
        Field<int32_t>(spr, 0x1c4) = (int)g_y;
        Field<int32_t>(spr, 0x208) = kDepth;   // the draw step (0x14016abc0) skips a reticle that is too near or too far
    }
    Field<float>(spr, 0x1d0) = g_cfg.p2MarkerSize / 100.0f;
    GameFn<SpriteFn>(0x14016b3c0)(spr);   // rest of the sprite update (animation, removal)
}

static void h_SpriteWorld(uintptr_t spr) {
    if (g_obj && spr == g_obj) { Update(spr); return; }
    o_SpriteWorld(spr);
}

// The HUD's pictures share one place in texture memory. Each is loaded by a HUD object of its own that draws before the
// sprites using it: the reticles' picture at 0xe74, the command menu's at 0x1450, the gauges' at 0x1770. The marker draws
// after all of them, so it loads the reticles' picture again (the game does the same before some sprites, 0x14017e940)
// and then puts back the picture that was there.
static const uintptr_t kImageVtable = 0x1405b1a40;   // picture object: the picture itself is at +0x20

static void LoadPicture(uintptr_t image) { GameFn<void (*)(uintptr_t)>(0x140191820)(image + 0x20); }

// The last picture drawn before the marker in this frame's draw list (+0x18, next handle at +0xc), 0 = none.
static uintptr_t PictureBefore(uintptr_t mgr, uintptr_t obj) {
    uintptr_t last = 0;
    int n = 0;
    for (uintptr_t o = Field<uintptr_t>(mgr, 0x18); o && n < 4096; o = kh2::HandleToPtr(Field<uint32_t>(o, 0xc)), n++) {
        if (o == obj) return last;
        if (Field<uintptr_t>(o, 0) == VA(kImageVtable) && !(Flags(o) & (kGroupHidden | kHidden))) last = o;
    }
    return 0;
}

// Reticles in the middle of cutscenes (seen by the players, 2026-12-29). A scene hides the HUD groups that are there when it starts, but
// player 2 goes on aiming, and a reticle made after that would be a new, visible one. So no reticle is drawn while an event runs and
// player 1's gauge is hidden or gone. Events that leave the HUD on (in the middle of a fight) keep their reticles.
bool InScene() { return Global<uintptr_t>(0x142a11478) && !HudVisible(); }

static void h_LockOnDraw(uintptr_t spr) {
    if (InScene()) {
        static int n = 0, last = -1000;
        if (g_frame - last > 600 && n++ < 20) Log("mira durante una escena: no se dibuja (%s)", party::P2Sora() ? "P2 en la zona" : "P2 fuera");
        last = g_frame;
        return;
    }
    uintptr_t image = Global<uintptr_t>(kImage);
    if (!g_obj || spr != g_obj || !image) { o_LockOnDraw(spr); return; }
    uintptr_t before = PictureBefore(g_mgr, spr);
    LoadPicture(image);
    o_LockOnDraw(spr);
    if (before && before != image) LoadPicture(before);
}

// A reticle goes back to the pool: from here on that memory can become an enemy lock-on.
static void h_LockOnFree(uintptr_t obj) {
    if (obj == g_obj) Forget();
    o_LockOnFree(obj);
}

// Linked in this manager's object list (+8, next handle at +8). The game's own check looks at the current manager.
static bool InHud(uintptr_t mgr, uintptr_t obj) {
    int n = 0;
    for (uintptr_t o = Field<uintptr_t>(mgr, 8); o && n < 4096; o = kh2::HandleToPtr(Field<uint32_t>(o, 8)), n++)
        if (o == obj) return true;
    return false;
}

void Frame() {
    uintptr_t pool = Global<uintptr_t>(kPool);
    if (g_obj && (pool != g_pool || !InHud(g_mgr, g_obj) || (Flags(g_obj) & kDead))) Forget();
    uintptr_t p2 = g_cfg.p2Marker ? Player2() : 0;
    if (g_obj) {
        if (!p2 || split::Running() || !HudVisible()) Hide();
        return;
    }
    if (!p2 || !pool || !Global<uintptr_t>(kImage) || !HudVisible()) return;
    if (Field<int32_t>(pool, kPoolFree) < 8) return;   // leave plenty for the game (it does not check)
    uintptr_t mgr = Global<uintptr_t>(kHudManager);
    if (!mgr || !InHud(mgr, Global<uintptr_t>(kPlayerGauge))) return;   // the battle HUD's manager is current
    g_making = true;
    g_obj = GameFn<uintptr_t (*)(int)>(0x14017c570)(kType);
    g_making = false;
    g_pool = pool;
    g_mgr = mgr;
    Hide();
    static int n = 0;
    if (n++ < 10) Log("marcador P2: creado en %llx (quedan %d)", (unsigned long long)g_obj, Field<int32_t>(pool, kPoolFree));
}

// Core unload: the game removes the reticle on its next HUD pass.
void Shutdown() {
    uintptr_t o = g_obj;
    if (!o || Global<uintptr_t>(kPool) != g_pool || !InHud(g_mgr, o)) return;
    Hide();
    Flags(o + kSecond) |= kDead;
    Flags(o) |= kDead;
}

bool Install() {
    static_assert(kLockOnSize > kSecond, "sprites live inside the reticle");
    return Hook("SpriteWorldUpdate", 0x14016b350, "40534883ec208b4110488bd9c1e808a8", (void*)h_SpriteWorld, (void**)&o_SpriteWorld)
        && Hook("LockOnDraw", 0x14016abc0, "f30f2c05288044008b91080200003bd0", (void*)h_LockOnDraw, (void**)&o_LockOnDraw)
        && CheckBytes(0x140191820, "40534883ec2080b9f000000000488bd9")    // load a picture into texture memory
        && Hook("LockOnFree", 0x14017bee0, "4c8b05b929940048b8bb073816e11fa7", (void*)h_LockOnFree, (void**)&o_LockOnFree)
        && CheckBytes(0x14017c570, "40534883ec204c8b0523239400496390")    // LockOn create(type)
        && CheckBytes(0x14016b3c0, "40534883ec20488bd98b49108bc1c1e8");   // sprite update
}

}  // namespace marker
