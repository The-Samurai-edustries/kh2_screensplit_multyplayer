// HUD. The battle HUD is built by HudCreate (0x14016c3a0) on the HUD manager (*0x140abcd20: task manager +0,
// object list +8 (next handle at obj+8), allocator +0x28) and torn down by HudDestroy (0x14016c2b0), which
// destroys each piece through its vtable +0x18 (the task manager is reset afterwards).
// Player gauge: dk::GAUGE_PLAYER (vtable 0x1405b2100, 0x45e0 bytes, global 0x140abd248) built by its
// constructor (0x14016b6f0) and Init (0x14017f270(gauge, player)), which binds the player (+0x40) and
// registers the 2D task (id 3) that runs Hud2DTask (0x1401667d0) -> vtable +8 (update + draw) every frame.
//
// Player 2 gets a second GAUGE_PLAYER built the same way, alongside the game's own, for the HUD's lifetime.
// The SORA constructor also re-binds the game's gauge to the Sora it builds: kept on P1.
//
// Notifications: HUD slots 0x140abcfe8[3] (0 = player, 1-2 = friends) each have a flags word (0x140abd000[i]);
// game code raises bits on an object's slot (found by object: HudNotify* 0x140168930 / 0x1401688f0 /
// 0x1401688b0 / 0x140168870 = bits 1..4; HudSetSlot 0x140168850 = bit 0, rebind) and each gauge polls the
// flags of its index (+0x34 + +0x38) in 0x14017ee60 (HudFlagTest 0x1401687f0 / HudFlagClear 0x140168ae0) and
// runs its vtable handlers. Player 2's gauge listens on an index of its own (kP2HudIndex, outside the table):
// notifications for the second Sora are kept in g_p2Flags, and player 1's index-0 flags stay player 1's.
// Bit 0's handler rebinds to slot 0's object, so player 2's rebind is done here and announced with bits 1..4.
//
// Placement: a HUD sprite (dk::Sprite, update 0x14016abf0) is drawn at its layout position + its own
// offset (+0x1c8) + its inherited offset (+0x1c0, rebuilt from the parent +0x1e0 each update; left alone
// when there is no parent). Every gauge piece hangs from the gauge's root sprite (gauge+0x1d40), and the HP
// ring masks (SECTOR_MASK / CIRCLE_MASK) are placed from their anchor sprite's inherited offset only, so the
// whole gauge moves by giving the parentless root an inherited offset. HUD units: 512 wide at 4:3, i.e.
// 683 at 16:9.
// Size (p2_gauge_scale): the game has no scale for a whole gauge (each piece only has its own, around its own middle). Every
// piece ends as flat quads, and four small functions write their corners in screen units: 0x140142320 (upright quad, all
// four), 0x140198380 (sprite corner), 0x14016d180 / 0x14016d220 (corner of a turned mask). While the draw loop (0x140166680) is
// on a piece of player 2's gauge (HUD manager +0x70 = the object being drawn), those corners are pulled towards the gauge's
// bottom right corner, after the game's own rounding. So everything shrinks as one picture, the ring's masks included.
// In split screen P1's gauge moves half a screen left, into P1's half; P2's stays in the right half.
// Split top and bottom (split::Stacked): both gauges and both command menus stay where the game puts them, and the same four
// functions pull their corners towards the bottom right (gauge) or bottom left (menu) corner. Player 1's also go up half a screen.
#include "modules.h"
#include "game.h"

using namespace kc;

namespace hud {

static const uintptr_t kHudManager = 0x140abcd20;
static const uintptr_t kPlayerGauge = 0x140abd248;   // the game's GAUGE_PLAYER
static const uintptr_t kGaugePlayerVt = 0x1405b2100;
static const size_t kGaugeSize = 0x45e0;

static const size_t kRootSprite = 0x1d40;
static const int kHalfScreen = 341;   // HUD units at 16:9

static uintptr_t g_gauge2;   // player 2's GAUGE_PLAYER (0 when the HUD does not exist)
static const int kP2HudIndex = 0x40;
static volatile uint32_t g_p2Flags;

static void UseP2Index(uintptr_t gauge) { Field<int32_t>(gauge, 0x38) = kP2HudIndex - Field<int32_t>(gauge, 0x34); }

static void SetGaugeOffsetX(uintptr_t gauge, int x) { Field<int32_t>(gauge, kRootSprite + 0x1c0) = x; }

// The gauge's bottom right corner in vertex units: the screen's top left is (1792, 1840); the right edge of the ring is at
// 499 + the sprites' own shift for wide screens (+0x1dc, 85) + the gauge's offset, its lowest point (a long HP ring) at 399.
static uintptr_t g_mgr2;   // the HUD manager that draws player 2's gauge (0 = none yet)
static const float kCornerX = 1792.0f + 499.0f, kCornerY = 1840.0f + 399.0f;

static const float kMenuX = 2048.0f - 341.0f + 5.0f, kMenuY = 1840.0f + 414.0f;   // the menus' bottom left corner
static const float kHalfHeight = 208.0f;

struct Fit { float x0, y0, scale, up; };   // pulled towards (x0, y0), then moved up
static bool InGauge(uintptr_t o, uintptr_t gauge) { return gauge && o >= gauge && o < gauge + kGaugeSize; }
static Fit GaugeFit(uintptr_t gauge, float scale, float up) {
    const uintptr_t root = gauge + kRootSprite;
    return {kCornerX + Field<int32_t>(root, 0x1dc) + Field<int32_t>(root, 0x1c0), kCornerY, scale, up};
}
// Does the piece being drawn get another size or place?
static bool Refit(Fit& f) {
    if (split::Stacked()) {
        uintptr_t mgr = Global<uintptr_t>(kHudManager), o = mgr ? Field<uintptr_t>(mgr, 0x70) : 0, g1 = Global<uintptr_t>(kPlayerGauge);
        const float s = g_cfg.stackedHud;
        if (!o) return false;
        if (InGauge(o, g1)) f = GaugeFit(g1, s, kHalfHeight);
        else if (InGauge(o, g_gauge2)) f = GaugeFit(g_gauge2, s, 0.0f);
        else if (cmdmenu::OwnsHudObject(o)) f = {kMenuX, kMenuY, s, 0.0f};
        else if (cmdmenu::IsP1Menu(o)) f = {kMenuX, kMenuY, s, kHalfHeight};
        else return false;
        return true;
    }
    if (!g_mgr2 || !g_gauge2 || g_cfg.p2GaugeScale == 1.0f || split::Running()) return false;
    if (!InGauge(Field<uintptr_t>(g_mgr2, 0x70), g_gauge2)) return false;
    f = GaugeFit(g_gauge2, g_cfg.p2GaugeScale, 0.0f);
    return true;
}
static void MoveCorners(const Fit& f, float* v, int n) {   // a corner = 7 floats, x and y first
    for (; n--; v += 7) {
        v[0] = f.x0 + (v[0] - f.x0) * f.scale;
        v[1] = f.y0 + (v[1] - f.y0) * f.scale - f.up;
    }
}
using QuadFn = float* (*)(float* out, uint32_t color, float* uv0, float* xy0, float* uv1, float* xy1, int strip, int snap);
using CornerFn = void (*)(float* out, void* packed);
static QuadFn o_Quad;
static CornerFn o_Corner[3];
static float* h_Quad(float* out, uint32_t color, float* uv0, float* xy0, float* uv1, float* xy1, int strip, int snap) {
    float* end = o_Quad(out, color, uv0, xy0, uv1, xy1, strip, snap);
    Fit f;
    if (Refit(f)) MoveCorners(f, out, 4);
    return end;
}
template <int I> static void h_Corner(float* out, void* packed) {
    o_Corner[I](out, packed);
    Fit f;
    if (Refit(f)) MoveCorners(f, out, 1);
}

static bool IsPlayerGauge(uintptr_t o) { return o && Field<uintptr_t>(o, 0) == VA(kGaugePlayerVt); }

// Shows the Sora player 2 has now, with its face. The face is a picture inside that Sora's own file (+0x928, <model>.a.us), and the
// pieces point straight into it. The game loads it again on every rebind (bit 0's handler, 0x140180900); player 2's gauge only
// changed the Sora. An area entered in a form, a revert, and the next form's files were loaded over the picture still being
// drawn (crash of 2026-12-23 22:53, 0x1401978a6).
static uintptr_t g_faceFile;
// Drive or Form (status +0x1af: 1 Drive, 2 Form, 3, 4). The gauge changes that part's pictures (+0x3540 the word, +0x3740 the bar;
// a sprite's picture is at +0x1d4) only in its own "player changed" step (0x140180964..0x140180aa7), which player 2's gauge
// never gets: "FORM" stayed after a revert or a rejoin (seen 2026-12-24). The same steps, on player 2's Sora.
static uint8_t g_kind;
static uint8_t KindOf(uintptr_t p2) { uintptr_t st = p2 ? Field<uintptr_t>(p2, kh2::obj::Status) : 0; return st ? Field<uint8_t>(st, 0x1af) : 0; }
static void GaugeKind() {
    auto picture = GameFn<void (*)(uintptr_t, int)>(0x14016b270);
    int now = Field<int32_t>(g_gauge2, 0x3714), want = GameFn<int (*)(uintptr_t)>(0x140180640)(g_gauge2);
    if (g_kind == 0 || g_kind == 4 || now == want || now == (g_kind == 2 ? 0x32 : g_kind == 3 ? 0x8c : 0x15)) return;
    if (g_kind == 2 || g_kind == 3) {
        picture(g_gauge2 + 0x3540, want);
        picture(g_gauge2 + 0x3740, GameFn<int (*)(uintptr_t)>(0x1401806b0)(g_gauge2));
        Field<uint8_t>(g_gauge2, 0x45d7) = 1;   // the number too
    } else GameFn<void (*)(uintptr_t)>(0x140180b00)(g_gauge2);
}
static void BindGauge2(uintptr_t p2) {
    uintptr_t& bound = Field<uintptr_t>(g_gauge2, 0x40);
    uintptr_t file = p2 ? Field<uintptr_t>(p2, 0x928) : 0;
    uint8_t kind = KindOf(p2);
    if (bound == p2 && g_faceFile == file && g_kind == kind) return;
    bound = p2;
    g_faceFile = file;
    g_kind = kind;
    if (!p2) return;                                  // no player: the gauge does not update or draw
    Field<int32_t>(g_gauge2, 0x2c) = Field<int32_t>(g_gauge2, 0x30) = *Field<int32_t*>(p2, kh2::obj::Status);
    Field<uint64_t>(g_gauge2, 0x45d4) = 0xffff;       // cached drive bars / form level (as Init leaves them)
    g_p2Flags |= 0x1e;                                // everything changed
    GameFn<void (*)(uintptr_t)>(0x14017ec50)(g_gauge2);                                                            // normal, hurt, ... (+0x20)
    GameFn<void (*)(uintptr_t, uintptr_t, int)>(0x14017eb30)(g_gauge2 + 0x50, p2, Field<int32_t>(g_gauge2, 0x20));  // the face
    GaugeKind();
}

void Rebind() { if (g_gauge2) BindGauge2(party::P2Sora()); }

uintptr_t PieceIn(uintptr_t lo, uintptr_t hi, uintptr_t& at) {
    uintptr_t mgr = Global<uintptr_t>(kHudManager);
    int n = 0;
    for (uintptr_t o = mgr ? Field<uintptr_t>(mgr, 8) : 0; o && n < 2000; o = kh2::HandleToPtr(Field<uint32_t>(o, 8)), n++) {
        if (!party::P2Sora() && g_gauge2 && o >= g_gauge2 && o < g_gauge2 + kGaugeSize) continue;   // not drawn
        for (int i = 0x10; i < 0x200; i += 8) {      // a piece is 0x1f8 bytes or a little more
            uintptr_t v = Field<uintptr_t>(o, i);
            if (v >= lo && v < hi) { at = i; return o; }
        }
    }
    return 0;
}

static void* HudAlloc(size_t size) {
    uintptr_t alloc = Field<uintptr_t>(Global<uintptr_t>(kHudManager), 0x28);
    auto fn = *reinterpret_cast<void* (**)(uintptr_t, size_t, int)>(Field<uintptr_t>(alloc, 0) + 8);
    return fn(alloc, size, 0);
}

static void CreateGauge2(uintptr_t p2) {
    void* mem = HudAlloc(kGaugeSize);
    if (!mem) { Log("HUD P2: sin memoria"); return; }
    memset(mem, 0, kGaugeSize);
    uintptr_t g = GameFn<uintptr_t (*)(void*)>(0x14016b6f0)(mem);
    GameFn<void (*)(uintptr_t, uintptr_t)>(0x14017f270)(g, p2);
    UseP2Index(g);
    g_p2Flags = 0x1e;
    g_gauge2 = g;
    g_faceFile = Field<uintptr_t>(p2, 0x928);
    g_kind = KindOf(p2);
    Log("HUD P2: indicador creado en %llx", Rel(g));
}

// After a core reload the gauge may already exist: it is the GAUGE_PLAYER in the HUD's object list that is
// not the game's.
static uintptr_t FindGauge2() {
    uintptr_t mgr = Global<uintptr_t>(kHudManager);
    if (!mgr) return 0;
    for (uintptr_t o = Field<uintptr_t>(mgr, 8); o; o = kh2::HandleToPtr(Field<uint32_t>(o, 8)))
        if (IsPlayerGauge(o) && o != Global<uintptr_t>(kPlayerGauge)) return o;
    return 0;
}

// ---------------------------------------------------------------- hooks
using VoidFn = void (*)();
using TaskFn = void (*)(intptr_t task);
using FlagTestFn = uint32_t (*)(int index, uint32_t bit);
using FlagClearFn = void (*)(int index, uint32_t bit);
using NotifyFn = void (*)(uintptr_t obj);
static FlagTestFn o_FlagTest;
static FlagClearFn o_FlagClear;
static NotifyFn o_Notify[4];
static const uintptr_t kNotify[4] = {0x140168930, 0x1401688f0, 0x1401688b0, 0x140168870};   // bits 1..4

static uint32_t h_FlagTest(int index, uint32_t bit) {
    if (index == kP2HudIndex) return (g_p2Flags >> (bit & 31)) & 1;
    return o_FlagTest(index, bit);
}
static void h_FlagClear(int index, uint32_t bit) {
    if (index == kP2HudIndex) { g_p2Flags &= ~(1u << (bit & 31)); return; }
    o_FlagClear(index, bit);
}
template <int I> static void h_Notify(uintptr_t obj) {
    if (obj && obj == party::P2Sora()) { g_p2Flags |= 2u << I; return; }
    o_Notify[I](obj);
}
static VoidFn o_HudCreate, o_HudDestroy;
static TaskFn o_Hud2DTask;

static void h_HudCreate() {
    o_HudCreate();
    g_gauge2 = g_mgr2 = 0;
}

static void h_HudDestroy() {
    g_mgr2 = 0;
    marker::Forget();   // E-Dustries: its reticle goes with the HUD
    if (g_gauge2) {   // destroyed like the game's own pieces, before the HUD's allocator goes away
        auto destroy = *reinterpret_cast<void (**)(uintptr_t, int)>(Field<uintptr_t>(g_gauge2, 0) + 0x18);
        destroy(g_gauge2, 1);
        g_gauge2 = 0;
    }
    o_HudDestroy();
}

static void h_Hud2DTask(intptr_t task) {
    uintptr_t o = Field<uintptr_t>(task, 0x20);
    // E-Dustries: always on (was debug-only). A HUD object freed while its 2D task still runs made the game
    // call a garbage vtable at 0x1401667f6 (crashes 2026-12-15 01:25 and 01:47; the game's .NET handler then
    // reported them as clr.dll stack overflows). Such a task is skipped, and logged once per object.
    uintptr_t vt = 1;
    if (o) vt = Readable(reinterpret_cast<void*>(o), 0x18) ? Field<uintptr_t>(o, 0) : 0;
    if (o && (vt < g_base || vt >= g_base + 0x2c00000)) {   // a real vtable is inside the exe image
        if (!vt) { static int bad = 0; if (bad++ < 5) Log("HUD: tarea %llx con objeto ilegible %llx", (unsigned long long)task, (unsigned long long)o); return; }
        static uintptr_t seen[32];
        static int n;
        bool known = false;
        for (int i = 0; i < n; i++) known |= seen[i] == o;
        if (!known && n < 32) {
            seen[n++] = o;
            Log("HUD: tarea %llx con objeto borrado %llx vt %llx pool %d (grupo %d, flags %x) | amigo1 %llx amigo2 %llx jugador %llx",
                (unsigned long long)task, (unsigned long long)o, (unsigned long long)vt, cmdmenu::PoolOf(o), Field<int32_t>(o, 0x14), Field<uint32_t>(o, 0x10),
                Rel(Global<uintptr_t>(0x140abd250)), Rel(Global<uintptr_t>(0x140abd258)), Rel(Global<uintptr_t>(kPlayerGauge)));
            for (int i = 0; i < 3; i++) Log("  tabla HUD[%d] = %llx", i, Rel(Global<uintptr_t>(0x140abcfe8 + i * 8)));
            Log("  (E-Dustries) indicador P2 %llx, menu P2 %d, split %d", (unsigned long long)g_gauge2,
                (int)cmdmenu::OwnsHudObject(o), (int)split::Running());
        }
        return;
    }
    uintptr_t p1 = kh2::Player(), p2 = party::P2Sora();
    if (o && o == Global<uintptr_t>(kPlayerGauge) && p1 && p2 && Field<uintptr_t>(o, 0x40) == p2)
        Field<uintptr_t>(o, 0x40) = p1;
    if (g_gauge2 && o >= g_gauge2 && o < g_gauge2 + kGaugeSize) {
        g_mgr2 = Field<uintptr_t>(task, 0x18);
        BindGauge2(p2);   // never a stale Sora or face
    }
    // Player 2 left in this area: the gauge stops updating, but its pieces are 2D objects of their own that went on being
    // drawn as they last were (seen in .33). Skipped here, they are not put in the frame's draw chain.
    // The same while a scene hides player 1's gauge: a scene only hides what is there when it starts, and player 2's was made later
    // or shown again by Frame, so it stayed on the screen over the bosses' entrances (seen in .54).
    if ((!p2 || marker::InScene()) && g_gauge2 && o > g_gauge2 && o < g_gauge2 + kGaugeSize) return;
    if (cmdmenu::OwnsHudObject(o)) {   // P2's command menu pieces run in P2's HUD context
        // E-Dustries: one shared screen = one command menu on screen (P1's).
        //  p2_menu_hide=1: the piece updates as usual, then is taken back out of the manager's per-frame
        //                  chain (task+0x18 = manager; +0x18 head, +0x20 tail, links = handle at obj+0xc),
        //                  which Hud2DTask appends it to after its update (0x140166801..0x14016684c).
        //  p2_menu_hide=2: the piece's task is skipped entirely (no update, no draw).
        //  p2_menu_hide=3: like 1, but drawn above player 1's while player 2 is in a submenu (Magic, Items, Drive, ...) or
        //                  the shortcuts.
        if (g_cfg.p2MenuHide && !split::Running() && !(g_cfg.p2MenuHide == 3 && cmdmenu::Choosing())) {
            if (g_cfg.p2MenuHide == 2) return;
            uintptr_t mgr = Field<uintptr_t>(task, 0x18);
            uintptr_t prevTail = Field<uintptr_t>(mgr, 0x20);
            uint32_t prevLink = prevTail ? Field<uint32_t>(prevTail, 0xc) : 0;
            uintptr_t prevHead = Field<uintptr_t>(mgr, 0x18);
            cmdmenu::Enter();
            o_Hud2DTask(task);
            cmdmenu::Leave();
            if (Field<uintptr_t>(mgr, 0x20) == o) {   // appended as the new tail: undo exactly that
                Field<uintptr_t>(mgr, 0x20) = prevTail;
                if (prevTail) Field<uint32_t>(prevTail, 0xc) = prevLink;
                else Field<uintptr_t>(mgr, 0x18) = prevHead;
            }
            return;
        }
        cmdmenu::Enter();
        cmdmenu::PlaceRoot(o);
        o_Hud2DTask(task);
        cmdmenu::Leave();
        return;
    }
    o_Hud2DTask(task);
}

void Frame() {
    uintptr_t gauge1 = Global<uintptr_t>(kPlayerGauge);
    if (!gauge1) { g_gauge2 = g_mgr2 = 0; return; }   // no battle HUD
    SetGaugeOffsetX(gauge1, split::Running() && !split::Stacked() ? -kHalfScreen : 0);
    static bool searched = false;
    if (!g_gauge2 && !searched) {
        searched = true;
        if ((g_gauge2 = FindGauge2())) UseP2Index(g_gauge2);
    }
    uintptr_t p2 = party::P2Sora();
    if (!g_gauge2) {
        if (p2) CreateGauge2(p2);
        return;
    }
    SetGaugeOffsetX(g_gauge2, split::Running() ? 0 : g_cfg.p2GaugeX);   // E-Dustries: beside P1's when shared
    // without a second Sora the gauge is hidden (Obj2D flag 2, as a group hide does), shown again on bind
    if (p2) Field<uint32_t>(g_gauge2, 0x10) &= ~2u;
    else Field<uint32_t>(g_gauge2, 0x10) |= 2u;
    BindGauge2(p2);
}

// E-Dustries: low-HP danger beep. Every gauge (both Soras' too) starts it through DangerBeepStart (0x1401dcc60:
// flag 0x140ad8040 = 1, then looping SE 9 of bank 2 via 0x1401df790) and stops it through 0x1401dcc30 (flag = 0,
// stop SE 9); 0x1401dcb30 reads the flag. With low_hp_beep=0 the flag is still set, so the gauges' state machine
// (and the red HP bar) works as usual, but no sound starts; the stop call then stops a sound that isn't playing.
static const uintptr_t kDangerBeepFlag = 0x140ad8040;
using VoidFn0 = void (*)();
static VoidFn0 o_DangerBeepStart;

static void h_DangerBeepStart() {
    if (g_cfg.lowHpBeep) { o_DangerBeepStart(); return; }
    Global<uint8_t>(kDangerBeepFlag) = 1;
}

// Core unload: the game's gauge goes back to its own place.
void Shutdown() {
    if (uintptr_t gauge1 = Global<uintptr_t>(kPlayerGauge)) SetGaugeOffsetX(gauge1, 0);
}

bool Install() {
    return Hook("Hud2DTask", 0x1401667d0, "48895c2408574883ec20488b5920488b", (void*)h_Hud2DTask, (void**)&o_Hud2DTask)
        && Hook("HudFlagTest", 0x1401687f0, "4863c1448bca448bc24183e11f49c1e8", (void*)h_FlagTest, (void**)&o_FlagTest)
        && Hook("HudFlagClear", 0x140168ae0, "4863c14c8d0d16459500448bc283e21f", (void*)h_FlagClear, (void**)&o_FlagClear)
        && Hook("HudNotify1", kNotify[0], "4c8d0db146950033d2498bc14c8d05bd", (void*)h_Notify<0>, (void**)&o_Notify[0])
        && Hook("HudNotify2", kNotify[1], "4c8d0df146950033d2498bc14c8d05fd", (void*)h_Notify<1>, (void**)&o_Notify[1])
        && Hook("HudNotify3", kNotify[2], "4c8d0d3147950033d2498bc14c8d053d", (void*)h_Notify<2>, (void**)&o_Notify[2])
        && Hook("HudNotify4", kNotify[3], "4c8d0d7147950033d2498bc14c8d057d", (void*)h_Notify<3>, (void**)&o_Notify[3])
        && Hook("HudCreate", 0x14016c3a0, "48895c241848897c242041564883ec20", (void*)h_HudCreate, (void**)&o_HudCreate)
        && Hook("HudDestroy", 0x14016c2b0, "40534883ec20488b0da30f950033db48", (void*)h_HudDestroy, (void**)&o_HudDestroy)
        && Hook("DangerBeepStart", 0x1401dcc60, "4883ec384533c0c605d2b38f000141b9", (void*)h_DangerBeepStart,
                (void**)&o_DangerBeepStart)
        && Hook("Quad2D", 0x140142320, "488bc448895820555657415641574881", (void*)h_Quad, (void**)&o_Quad)
        && Hook("Corner2D", 0x140198380, "48895c2408574883ec408b4208488bd9", (void*)h_Corner<0>, (void**)&o_Corner[0])
        && Hook("MaskCorner1", 0x14016d180, "48895c2408574883ec20488bf9488bda", (void*)h_Corner<1>, (void**)&o_Corner[1])
        && Hook("MaskCorner2", 0x14016d220, "48895c2408574883ec20488bf9488bda", (void*)h_Corner<2>, (void**)&o_Corner[2])
        && CheckBytes(0x14016669b, "48895f70f643104275db488b03488bcb")    // the draw loop: manager +0x70 = the object being drawn
        && CheckBytes(0x14016b270, "40534883ec20488bd98991d401000048")    // sprite picture
        && CheckBytes(0x140180640, "4883ec28488b41404885c0744e488b88") && CheckBytes(0x1401806b0, "488b41404885c07424488b80c0050000")
        && CheckBytes(0x140180b00, "48895c240848896c2410488974241848")    // gauge back to Drive
        && CheckBytes(0x14016b6f0, "48895c240848896c2410488974241848")    // GAUGE_PLAYER constructor
        && CheckBytes(0x14017f270, "48895c24105556574154415541564157")   // GAUGE_PLAYER Init
        && CheckBytes(0x14017ec50, "40534883ec208b4120488bd989412448") && CheckBytes(0x14017eb30, "48895c24084889742410574883ec2041");
}

}  // namespace hud
