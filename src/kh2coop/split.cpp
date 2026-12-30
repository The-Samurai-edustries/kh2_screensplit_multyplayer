// Split screen built on the engine's camera-crossfade render mode (render queue 5): the scene is drawn
// twice per frame, once per camera index; the first pass is captured and composited as a sprite.
//  - Start a crossfade with a huge duration and freeze its timer -> dual-camera mode stays on.
//  - Composite only the left half of the captured pass (camera 0 = P1); the right half shows camera 1.
//  - Camera 1 = camera 0 translated by (P2 - P1), written at its commit.
//  - Off-centre projection per pass so each player is centred in its half.
//  - E-Dustries: F5 swaps between side by side and top and bottom (the same steps on the other axis).
//  - The GS/VU DMA chain of a pass is interpreted at the start of the next section with the renderer's
//    camera index taken from the CURRENT index; present the index of the pass that built the chain.
#include "modules.h"
#include "game.h"

using namespace kc;

namespace split {

static volatile bool g_wanted = false;   // split screen asked for (player 2 joined, or F8)
static volatile bool g_active = false;   // ...and there is someone for camera 2 to follow (not in cutscenes, where
                                         // the party is not spawned)
static bool g_running = false;
static bool g_inComposite = false;
static int  g_lastPassIdx = 0;
static int  g_startFrame = 0;

bool Running() { return g_running; }
bool Wanted() { return g_wanted; }

static bool g_stacked = false;           // the layout: player 1 on top, player 2 below (changes only in Frame)
bool Stacked() { return g_running && g_stacked; }

// ---------------------------------------------------------------- projection shift
// Projection bank: 0x184 bytes per camera index (row-vector 4x4 float matrices):
//   +0x00 GS-space projection (screen centre 2048), +0x84 / +0xc4 / +0x104 clip-space projections,
//   +0x144 NDC->GS viewport (half width at [0][0]). Off-centre shift: M[i][0] += k * M[i][3].
// The same on column 1 moves the picture down (y points down here; half height at [1][1]). +0xc4 is the wide clip space: 2048 GS units per 1.
static const int kProjMats[] = {0x00, 0x84, 0xc4, 0x104};
struct ShiftMem { float written[2][4][4]; float orig[2][4][4]; bool valid; };
static ShiftMem g_shift[2];

// zoom (1 = the game's own view): both columns shrink around the screen's centre, so nothing is stretched.
static void ShiftProjection(int idx, float ndc, float ndcY, float zoom = 1.0f) {
    uintptr_t proj = VA(kh2::ProjBank) + idx * 0x184;
    float halfW = Field<float>(proj, 0x144);   // GS pixels per NDC unit
    float halfH = Field<float>(proj, 0x158);
    ShiftMem& m = g_shift[idx];
    for (int k = 0; k < 4; k++) {
        float* M = reinterpret_cast<float*>(proj + kProjMats[k]);
        float scale[2] = {kProjMats[k] == 0x00 ? ndc * halfW : ndc,
                          kProjMats[k] == 0x00 ? ndcY * halfH : kProjMats[k] == 0xc4 ? ndcY * halfH / 2048.0f : ndcY};
        for (int a = 0; a < 2; a++) for (int i = 0; i < 4; i++) {
            float cur = M[i * 4 + a];
            // if the engine didn't rebuild this matrix since last frame, start from the unshifted value
            float base = (m.valid && cur == m.written[a][k][i]) ? m.orig[a][k][i] : cur;
            float centre = kProjMats[k] == 0x00 ? 2048.0f * M[i * 4 + 3] : 0.0f;
            float v = (zoom == 1.0f ? base : centre + (base - centre) * zoom) + scale[a] * M[i * 4 + 3];
            m.orig[a][k][i] = base;
            m.written[a][k][i] = v;
            M[i * 4 + a] = v;
        }
    }
    m.valid = true;
}

static void UnshiftProjection(int idx) {
    ShiftMem& m = g_shift[idx];
    if (!m.valid) return;
    uintptr_t proj = VA(kh2::ProjBank) + idx * 0x184;
    for (int k = 0; k < 4; k++) {
        float* M = reinterpret_cast<float*>(proj + kProjMats[k]);
        for (int a = 0; a < 2; a++) for (int i = 0; i < 4; i++)
            if (M[i * 4 + a] == m.written[a][k][i]) M[i * 4 + a] = m.orig[a][k][i];
    }
    m.valid = false;
}

// ---------------------------------------------------------------- camera 1 (player 2)
// An independent orbit camera around player 2. Yaw and elevation are its own, turned by player 2's right
// stick, so player 1 moving the game camera no longer drags camera 2 around. It starts from the game
// camera's framing (distance, elevation, target height) and keeps it: player 1's vertical camera input
// changes both elevation and distance of the game camera.
// Slot layout: +0x48 eye, +0x58 target (vec4); the commit rebuilds the view matrix from them.
static bool  g_cam2Init = false;
static float g_cam2Yaw = 0;            // radians, direction from target to eye in the XZ plane
static float g_cam2Dist = 0;           // eye-target distance
static float g_cam2Height = 0;         // target height relative to the player (engine Y down)
static float g_cam2Elev = 0;           // radians, eye elevation above the target (positive = above)
static float g_cam2Target[3];          // smoothed target position

static void UpdateP2Camera() {
    uintptr_t p1 = kh2::Player();
    uintptr_t p2 = party::P2Sora() ? party::P2Sora() : friendctl::Goofy();
    if (!p1 || !p2) return;
    uint8_t* c0 = reinterpret_cast<uint8_t*>(VA(kh2::CamBank));
    uint8_t* c1 = c0 + 0x80;
    const float* eye0 = reinterpret_cast<const float*>(c0 + 0x48);
    const float* tgt0 = reinterpret_cast<const float*>(c0 + 0x58);
    const float* pos1 = kh2::Pos(p1);
    const float* pos2 = kh2::Pos(p2);

    // framing of the game camera
    float off[3] = {eye0[0] - tgt0[0], eye0[1] - tgt0[1], eye0[2] - tgt0[2]};
    float flat = sqrtf(off[0] * off[0] + off[2] * off[2]);
    float dist = sqrtf(flat * flat + off[1] * off[1]);
    float height = tgt0[1] - pos1[1];   // target height relative to the player (engine Y points down)

    if (!g_cam2Init) {
        g_cam2Dist = dist;
        g_cam2Height = height;
        g_cam2Yaw = atan2f(off[0], off[2]);
        g_cam2Elev = atan2f(-off[1], flat);   // engine Y points down
        g_cam2Target[0] = pos2[0];
        g_cam2Target[1] = pos2[1] + height;
        g_cam2Target[2] = pos2[2];
        g_cam2Init = true;
    }
    float want[3] = {pos2[0], pos2[1] + g_cam2Height, pos2[2]};
    g_cam2Yaw += input::P2().camX * 0.045f;   // ~2.7 rad/s at full deflection
    g_cam2Elev -= input::P2().camY * 0.02f;
    g_cam2Elev = g_cam2Elev < -0.15f ? -0.15f : g_cam2Elev > 1.2f ? 1.2f : g_cam2Elev;
    for (int i = 0; i < 3; i++) g_cam2Target[i] += (want[i] - g_cam2Target[i]) * 0.25f;   // light smoothing

    memcpy(c1, c0, 0x80);   // keep the game camera's other parameters (fov, up vector, roll)
    float* eye = reinterpret_cast<float*>(c1 + 0x48);
    float* tgt = reinterpret_cast<float*>(c1 + 0x58);
    for (int i = 0; i < 3; i++) tgt[i] = g_cam2Target[i];
    float horiz = cosf(g_cam2Elev) * g_cam2Dist;
    eye[0] = tgt[0] + sinf(g_cam2Yaw) * horiz;
    eye[1] = tgt[1] - sinf(g_cam2Elev) * g_cam2Dist;
    eye[2] = tgt[2] + cosf(g_cam2Yaw) * horiz;
}

// Player 2's view during player 2's object update. Game logic runs with camera index 0 (player 1's camera);
// what derives from "the current camera" (GetCamera 0x14019ce40 = bank[index]), such as turning the stick
// into a world direction (0x1403a7fb0) or picking targets, has to use camera 2 for the second Sora. Slot 1
// holds camera 2 as last committed, and camera 2 is current (index 1) only inside the two functions that read the
// camera for the player: StickToWorld (0x1403a7fb0) and the on-screen target pick (0x1403b3f50). The index
// stays 0 for the rest of the update: other systems keep per-camera state by index (e.g. the 2D layout draw
// lists), and switching it for the whole update overflowed them.
static uint8_t g_cam2Slot[0x80];
static bool g_cam2SlotValid = false;
static uint8_t g_slot1Saved[0x80];
static bool g_p2View = false;

void BeginP2View() {
    if (!g_running || !g_cam2SlotValid || g_p2View) return;
    uint8_t* slot1 = reinterpret_cast<uint8_t*>(VA(kh2::CamBank) + 0x80);
    memcpy(g_slot1Saved, slot1, sizeof(g_slot1Saved));
    memcpy(slot1, g_cam2Slot, sizeof(g_cam2Slot));
    g_p2View = true;
}

void EndP2View() {
    if (!g_p2View) return;
    memcpy(reinterpret_cast<void*>(VA(kh2::CamBank) + 0x80), g_slot1Saved, sizeof(g_slot1Saved));
    g_p2View = false;
}

using StickToWorldFn = void* (*)(void* out, void* stick);
using PickTargetFn = uintptr_t (*)(int kind, void* arg);
static StickToWorldFn o_StickToWorld;
static PickTargetFn o_PickTarget;
struct Camera2Current {
    int32_t saved;
    bool on;
    Camera2Current() : saved(Global<int32_t>(kh2::CamIndex)), on(g_p2View) { if (on) Global<int32_t>(kh2::CamIndex) = 1; }
    ~Camera2Current() { if (on) Global<int32_t>(kh2::CamIndex) = saved; }
};
static void* h_StickToWorld(void* out, void* stick) { Camera2Current c; return o_StickToWorld(out, stick); }
static uintptr_t h_PickTarget(int kind, void* arg) { Camera2Current c; return o_PickTarget(kind, arg); }

// Camera 2's view direction straight from its own state: camera slot 1 is only rebuilt during the
// pass-1 commit, so reading it at other points of the frame can return another camera's contents.
bool P2CameraForward(float& fx, float& fz) {
    if (!g_running || !g_cam2Init) return false;
    fx = -sinf(g_cam2Yaw);   // eye -> target
    fz = -cosf(g_cam2Yaw);
    return true;
}

// ---------------------------------------------------------------- hooks
using TaskFn = void (*)(intptr_t task);
using VoidFn = void (*)();
using SpriteFn = void (*)(intptr_t spr);
using FlushDmaFn = uint32_t (*)(char);
static TaskFn o_CrossfadeTick;
static TaskFn o_CrossfadeInit;
static VoidFn o_Composite, o_CamCommit;
static SpriteFn o_SpriteBuild;
static FlushDmaFn o_FlushDma;

// E-Dustries: the crossfade task's life. The init task (0x140163110) deletes a running crossfade, swaps the normal scene
// (task queue 3) for the dual-camera one (queue 5) and starts the tick task, kept in FadeTask. When its time is up the
// tick removes queue 5 and ADDS the normal scene. An engine event (0x1402cc4b0 -> 0x140163020) only forgets the task
// (FadeTask = 0) and, when it ends (0x1402cc0b0), adds the normal scene itself. With a 5-minute timer the forgotten tasks
// stayed alive, one per event; once the split was off their time ran out and each added one more copy of the scene. With
// everything drawn twice King Mickey's light overflowed the vertex buffer (crash of 2026-12-15 00:53, dump: 4 forgotten
// tasks, the scene registered twice). A task of ours that is no longer the current one is now ended at once, and it adds
// the normal scene only if the dual-camera one is still up.
static const float kSplitTotal = 19998.0f;             // the timer StartCrossfade(10000) gives: marks our own tasks
static const uintptr_t kDualFlag = 0x140ac183c;        // byte: dual-camera mode
static const uintptr_t kEventActive = 0x142a11478;     // running engine event, 0 = none

static bool DualCamera() { return Global<uint8_t>(kDualFlag) != 0; }

static void DropTask(intptr_t task) {
    if (Global<uintptr_t>(kh2::FadeTask) != (uintptr_t)task) Field<uintptr_t>(task, 0x68) = 0;   // its cleanup zeroes FadeTask
    GameFn<TaskFn>(0x1401500b0)(task);
}

static void h_CrossfadeTick(intptr_t task) {
    float& remaining = Field<float>(task, 0x18);
    float& total = Field<float>(task, 0x20);
    bool current = Global<uintptr_t>(kh2::FadeTask) == (uintptr_t)task;
    if (current && g_running && g_active && DualCamera()) {   // split on: frozen
        total = remaining = kSplitTotal;                      // (also a crossfade of the game's that took over from ours)
        // how solid player 1's half is laid over the other view: this times the time left, 128 = fully (0x1401631e0 cuts off
        // the fraction and stops at 128). 1.0f here (.33 to .52) left it see-through: only player 2's view was on the screen.
        Field<float>(task, 0x28) = 128.5f / kSplitTotal;
        o_CrossfadeTick(task);
        return;
    }
    if (total != kSplitTotal) { o_CrossfadeTick(task); return; }   // the game's own
    if (current || !Global<uintptr_t>(kh2::FadeTask)) g_running = false;
    bool ended = !DualCamera() || (!current && Global<uintptr_t>(kh2::FadeTask));   // the mode is over, or another task's now
    static int n = 0;
    if (n++ < 50) Log("split terminado%s%s", current ? "" : " (tarea olvidada)", ended ? ", la escena normal ya estaba" : "");
    if (ended) { DropTask(task); return; }
    remaining = 0.0f;   // the game's own ending: dual-camera scene out, normal scene in
    o_CrossfadeTick(task);
}

// A wipe (type 1) deletes the running crossfade and its dual-camera scene without putting the normal one back, because
// the game never starts one during a crossfade: the picture would stay black. The split ends first.
static void h_CrossfadeInit(intptr_t task) {
    uintptr_t fade = Global<uintptr_t>(kh2::FadeTask);
    if (Field<int32_t>(task, 0x30) == 1 && fade && DualCamera() && Field<float>(fade, 0x20) == kSplitTotal) {
        uintptr_t list = Field<uintptr_t>(GameFn<uintptr_t (*)()>(0x140150820)(), 8);
        GameFn<void (*)(uintptr_t, uintptr_t)>(0x1401500c0)(list, fade);   // the task (its cleanup zeroes FadeTask)
        GameFn<VoidFn>(0x1401633b0)();                                     // dual-camera scene out
        GameFn<VoidFn>(0x140162f20)();                                     // normal scene in, mode off
        Global<int32_t>(kh2::CamIndex) = 0;
        g_running = false;
        Log("split terminado (cortinilla del juego)");
    }
    o_CrossfadeInit(task);
}

// Composite draws the captured pass (camera 0) as a full-screen sprite over the camera-1 pass.
static void h_Composite() {
    g_inComposite = g_running && g_active;
    o_Composite();
    g_inComposite = false;
    if (g_running) Global<int32_t>(kh2::CamIndex) = 0;   // game logic keeps writing camera slot 0
}

// Sprite build: +0x08 u16 w, +0x0a u16 h, +0x0c s16 x, +0x0e s16 y, +0xd0 uv0, +0xe0 uv1 (u in low 32 bits, v in high).
// While compositing keep the left half (or the top half) of the captured image on that half of the screen.
static void h_SpriteBuild(intptr_t spr) {
    if (!g_inComposite) { o_SpriteBuild(spr); return; }
    int v = g_stacked ? 1 : 0;   // cut the height instead of the width
    uint16_t& w = Field<uint16_t>(spr, 0x08 + v * 2);
    uint32_t& u0 = Field<uint32_t>(spr, 0xd0 + v * 4);
    uint32_t& u1 = Field<uint32_t>(spr, 0xe0 + v * 4);
    uint16_t ow = w;
    uint32_t ou1 = u1;
    w = ow / 2;
    u1 = (u0 + ou1) / 2;
    o_SpriteBuild(spr);
    w = ow;
    u1 = ou1;
}

// Top and bottom: each half shows half the height of the normal picture. The exact middle cuts the players' feet off, so it shows
// a part this much lower (1 = half a normal screen).
static const float kLowerView = 0.25f;

// Camera commit (runs once per pass with the pass's camera index).
static void h_CamCommit() {
    int idx = Global<int32_t>(kh2::CamIndex);
    if (g_running && idx == 1) UpdateP2Camera();
    o_CamCommit();
    if (g_running && idx == 1) {   // camera 2 as committed: player 2's view for next frame's logic
        memcpy(g_cam2Slot, reinterpret_cast<void*>(VA(kh2::CamBank) + 0x80), sizeof(g_cam2Slot));
        g_cam2SlotValid = true;
    }
    if (idx != 0 && idx != 1) return;
    g_lastPassIdx = idx;
    if (!g_running || !g_active) UnshiftProjection(idx);
    else if (g_stacked) ShiftProjection(idx, 0.0f, (idx == 0 ? -0.5f : 0.5f) - kLowerView * g_cfg.stackedZoom, g_cfg.stackedZoom);   // P1 top, P2 bottom
    else ShiftProjection(idx, idx == 0 ? -0.5f : 0.5f, 0.0f);   // P1 left, P2 right
}

static uint32_t h_FlushDma(char kick) {
    if (!(g_running && kick)) return o_FlushDma(kick);
    int32_t& idx = Global<int32_t>(kh2::CamIndex);
    int32_t saved = idx;
    idx = g_lastPassIdx;
    uint32_t r = o_FlushDma(kick);
    idx = saved;
    return r;
}

bool Install() {
    return Hook("CrossfadeTick", 0x1401631e0, "40534883ec20f30f1051180f57db0f2f", (void*)h_CrossfadeTick, (void**)&o_CrossfadeTick)
        && Hook("CrossfadeInit", 0x140163110, "40534883ec2048833d829b950000488b", (void*)h_CrossfadeInit, (void**)&o_CrossfadeInit)
        && CheckBytes(0x1401500b0, "48c70100000000c3cccccccccccccccc")    // a task ends itself
        && CheckBytes(0x1401500c0, "e9bbf5ffffcccccccccccccccccccccc")    // remove a task
        && CheckBytes(0x1401633b0, "4883ec28e867d4feffba05000000448b")    // remove the dual-camera scene
        && CheckBytes(0x140162f20, "4883ec2833c9c605eb5a5b0001e88eae")    // add the normal scene
        && Hook("CrossfadeComposite", 0x140172120, "40534883ec3065488b0425580000008b", (void*)h_Composite, (void**)&o_Composite)
        && Hook("SpriteBuild", 0x14015f940, "0fb641164c8bd10fb65117440fbf490c", (void*)h_SpriteBuild, (void**)&o_SpriteBuild)
        && Hook("CameraCommit", 0x14019cba0, "48895c240848896c2410488974241848", (void*)h_CamCommit, (void**)&o_CamCommit)
        && Hook("FlushDma", 0x1401a0460, "40534883ec200fb6d9e812caffff8bc8", (void*)h_FlushDma, (void**)&o_FlushDma)
        && Hook("StickToWorld", 0x1403a7fb0, "48895c24084889742410574881ec1001", (void*)h_StickToWorld, (void**)&o_StickToWorld)
        && Hook("PickTarget", 0x1403b3f50, "48895c24104889742418574881ec2001", (void*)h_PickTarget, (void**)&o_PickTarget)
        && CheckBytes(0x140163440, "4883ec380f297424204c8d05c0fcffff");   // StartCrossfade(float), called directly
}

void Frame() {
    static bool joined = false;   // player 2 joining / leaving turns split screen on / off
    if (input::Joined() != joined) {
        joined = !joined;
        // E-Dustries: one shared screen by default; joining only splits with [coop] split_auto=1.
        // Leaving always ends the split. F8 (below) still toggles it by hand.
        g_wanted = joined && g_cfg.splitAuto;
        Log("split %s (jugador 2 %s)", g_wanted ? "ON" : "OFF", joined ? "unido" : "fuera");
    }
    if (KeyPressed(g_cfg.keySplit)) {
        g_wanted = !g_wanted;
        Log("split %s", g_wanted ? "ON" : "OFF");
    }
    static bool layoutRead = false;
    if (!layoutRead) { layoutRead = true; g_stacked = g_cfg.splitLayout == 1; }
    if (KeyPressed(g_cfg.keyLayout) && g_wanted) {   // nothing to swap on a shared screen
        g_stacked = !g_stacked;
        Log("split %s", g_stacked ? "arriba y abajo" : "lado a lado");
    }
    // The engine destroys the crossfade task on area changes / cutscenes: detect it and restart.
    if (g_running && g_frame - g_startFrame > 10 && Global<uintptr_t>(kh2::FadeTask) == 0) {
        g_running = false;
        UnshiftProjection(0);
        UnshiftProjection(1);
        Log("tarea de doble camara perdida%s", g_active ? ", reiniciando" : "");
    }
    bool target = party::P2Sora() || ((!g_cfg.secondSora || friendctl::RikuFight()) && friendctl::Goofy());
    g_active = g_wanted && target;
    // Not during an engine event, and not over a crossfade or a dual-camera scene that is still up (E-Dustries).
    if (g_active && !g_running && !Global<uintptr_t>(kEventActive) && !Global<uintptr_t>(kh2::FadeTask) && !DualCamera()) {
        g_startFrame = g_frame;
        g_cam2Init = false;   // camera 2 starts from the game camera's current yaw
        g_cam2SlotValid = false;
        g_running = true;
        GameFn<void (*)(float)>(0x140163440)(10000.0f);   // very long crossfade = dual camera stays on
    }
}

void Shutdown() {
    g_wanted = false;   // the crossfade tick ends the mode on the game thread
    g_active = false;
    for (int i = 0; i < 100 && g_running; i++) Sleep(10);
}

void ShutdownAfterHooks() {
    UnshiftProjection(0);
    UnshiftProjection(1);
}

}  // namespace split
