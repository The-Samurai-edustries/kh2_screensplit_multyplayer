// Goofy driven by player 2 (used when there is no second Sora).
//
// Movement interface of every BTLOBJ: +0x10 desired move vector (x, 0, z, speed). MoveUpdate
// (0x1403d6870) turns the object toward it; ACTION_IDLE slot 7 (0x140422520) picks walk/run from the speed
// and slot 8 (0x140422350) integrates it. The friend AI (0x1401b15f0) rewrites the vector between those
// calls, so P2 input is applied right before each one. While P2 owns Goofy the AI behaviour routine
// (obj+0xe00) is hidden for the duration of the AI update and the catch-up teleport (0x1401b7750) is off.
#include "modules.h"
#include "game.h"

using namespace kc;

namespace friendctl {

static uintptr_t g_goofy = 0;
static bool g_controlled = false;
static WORD g_pending = 0;   // P2 buttons pressed and not yet acted on

// Final Xemnas (world 18 room 20, story and data): Riku takes part in the fight's scripted moments. With a second Sora in his
// place Xemnas stood still at 1 HP for ever, waiting for him (2026-12-26). So player 2 plays Riku there.
// Room 23, armoured Xemnas on his throne: Riku is there on the game's own account (P_EH000) and player 2 had nobody to play.
bool RikuFight() {
    const uint8_t world = Global<uint8_t>(0x140717008), room = Global<uint8_t>(0x140717009);
    return world == 18 && (room == 20 || room == 23);
}

// Room 23 has no gravity: "jump continuously" is how Sora flies back up after Xemnas throws the two of them out.
static bool Weightless() { return RikuFight() && Global<uint8_t>(0x140717009) == 23; }

// Riku is the only party member in those rooms, so any living one is him.
static bool IsMine(uintptr_t o) {
    return kh2::IsLiveGoofy(o) || (RikuFight() && kh2::IsType(o, kh2::FriendType) && kh2::InObjectList(o) && !(Field<uint32_t>(o, 0x120) & 0x10080000));
}
uintptr_t Goofy() { return IsMine(g_goofy) ? g_goofy : 0; }
bool Controlled() { return g_controlled; }

// Xemnas holds Sora ("Hurry! Without your help, Sora is doomed!"): the game hides Sora (+0x120 bits 3 and 8), keeps him where Riku
// is and steers Riku with player 1's controller. input.cpp gives that part to player 2; ours keeps its hands off him.
bool Rescue() {
    uintptr_t sora = RikuFight() ? kh2::Player() : 0, riku = sora ? Goofy() : 0;
    if (!riku || (Field<uint32_t>(sora, 0x120) & 0x108) != 0x108) return false;
    const float *a = kh2::Pos(sora), *b = kh2::Pos(riku);
    return fabsf(a[0] - b[0]) < 1 && fabsf(a[1] - b[1]) < 1 && fabsf(a[2] - b[2]) < 1;
}

void Refresh() {
    static int lastScan = -1000;
    if (IsMine(g_goofy)) return;
    if (g_frame - lastScan < 30) { g_goofy = 0; return; }   // rescan at most twice a second
    lastScan = g_frame;
    uintptr_t prev = g_goofy;
    uintptr_t f[4];
    int n = kh2::FindPoolObjects(kh2::FriendType, f, 4);
    g_goofy = 0;
    for (int i = 0; i < n; i++)
        if (IsMine(f[i])) { g_goofy = f[i]; break; }
    if (g_goofy != prev) Log("P2 (%s) = %llx (%d amigos)", RikuFight() ? "Riku" : "Goofy", Rel(g_goofy), n);
}

// Knocked out (1 HP): his own routine has to run, it is what gets him up again after a while (in player 2's hands Riku lay there for ever).
static bool IsP2Goofy(intptr_t o) {
    if (!g_controlled || !o || (uintptr_t)o != g_goofy) return false;
    const int32_t* status = Field<const int32_t*>(o, kh2::obj::Status);
    return !status || status[0] > 1;
}

// Stick -> camera-relative move vector, speed scaled to the object's run speed.
static void ApplyMove(uintptr_t o) {
    const input::P2State& p2 = input::P2();
    float fx, fz;
    if (!split::P2CameraForward(fx, fz)) {   // single screen: the game camera
        const uint8_t* cam = reinterpret_cast<const uint8_t*>(VA(kh2::CamBank));
        const float* eye = reinterpret_cast<const float*>(cam + 0x48);
        const float* tgt = reinterpret_cast<const float*>(cam + 0x58);
        fx = tgt[0] - eye[0];
        fz = tgt[2] - eye[2];
        float fl = sqrtf(fx * fx + fz * fz);
        if (fl < 1e-3f) { fx = 0; fz = 1; fl = 1; }
        fx /= fl; fz /= fl;
    }
    float rx = fz, rz = -fx;   // screen right: forward x up, with the engine's Y pointing down
    float mag = sqrtf(p2.stickX * p2.stickX + p2.stickY * p2.stickY);
    float* mv = reinterpret_cast<float*>(o + kh2::obj::MoveVec);
    mv[0] = fx * p2.stickY + rx * p2.stickX;
    mv[1] = 0;
    mv[2] = fz * p2.stickY + rz * p2.stickX;
    mv[3] = mag * Field<float>(o, kh2::obj::RunSpeed);
}

// ---------------------------------------------------------------- Riku's attacks
// A friend attacks in two steps: his AI puts one of his "attack cards" (0x80 bytes: +4 motion, +0x20 height for a jump attack,
// 0 = on the ground) in obj+0xef8, then sends the Attack command with a target. Without a card the game plays motion 151, without
// a target he swings at the air: that was player 2's Riku until .48 ("just a single slash", from a play test).
// His own four cards use motions 151, 152 (ground) and 181, 182 (jump attacks, for enemies 160 or more above him).
struct Card { int32_t id, motion; float a[6]; float jump; int32_t rest[23]; };
static_assert(sizeof(Card) == 0x80, "attack card");
static Card g_card;
static WORD g_want = 0;        // the button waiting for the move in progress to let go
static int g_wantFrames = 0, g_chain = 0, g_chainAge = 0;

// Nearest living enemy or boss (objentry type 3 = boss, 4 = enemy).
static uintptr_t NearestEnemy(uintptr_t me) {
    uintptr_t best = 0;
    float bestD = 1e18f;
    int guard = 0;
    for (uintptr_t o = Global<uintptr_t>(kh2::ObjectListHead); o && guard < 512; o = kh2::HandleToPtr(Field<uint32_t>(o, kh2::obj::ListNext)), guard++) {
        const uintptr_t entry = kh2::HandleToPtr(Field<uint32_t>(o, 8));
        const int32_t* status = Field<const int32_t*>(o, kh2::obj::Status);
        if (!entry || !status || status[0] <= 0 || (Field<uint32_t>(o, 0x120) & 0x108)) continue;
        const uint8_t type = Field<uint8_t>(entry, 4);
        if (type != 3 && type != 4) continue;
        const float *a = kh2::Pos(me), *b = kh2::Pos(o);
        const float x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2], d = x * x + y * y + z * z;
        if (d < bestD) { bestD = d; best = o; }
    }
    return best;
}

// The move in progress can be followed up: idle/run/recovery (0x1c), or his combo window (bit 10).
static bool CanAct(uintptr_t o) { return (Field<uint32_t>(o, 0x18c) & 0x41c) != 0; }

static bool Attack(uintptr_t o, int motion, float jump) {
    uint8_t cmd[0x20] = {};
    cmd[0] = 1;
    if (uintptr_t enemy = NearestEnemy(o)) {
        GameFn<void (*)(void*, uintptr_t, int)>(0x1403bee60)(cmd + 8, enemy, 0);
        // what his AI works out for the jump: height to the target (Y points down), direction and distance on the ground
        const float *a = kh2::Pos(o), *b = kh2::Pos(enemy);
        const float x = b[0] - a[0], z = b[2] - a[2], d = sqrtf(x * x + z * z);
        Field<float>(o, 0xe40) = b[1] - a[1];
        if (d > 1) { Field<float>(o, 0xe54) = x / d; Field<float>(o, 0xe58) = 0; Field<float>(o, 0xe5c) = z / d; }
        Field<float>(o, 0xe60) = d;
    }
    g_card = {};
    g_card.id = 1;
    g_card.motion = motion;
    g_card.jump = jump;
    void*& card = Field<void*>(o, 0xef8);
    void* saved = card;
    card = &g_card;
    Field<uint32_t>(o, 0x120) |= 0x02000000;   // lets the combo window count (0x1403d6ca0); the game clears it again itself
    const intptr_t ok = GameFn<intptr_t (*)(uintptr_t, void*)>(0x1403d6fc0)(o, cmd);
    card = saved;
    return ok != 0;
}

static void RikuButtons(uintptr_t o, WORD pr) {
    if (pr & 0x1000) { g_want = 0x1000; g_wantFrames = 45; }   // Square = Dark Aura: still to do, see the .48 notes
    if (g_chainAge > 0 && --g_chainAge == 0) g_chain = 0;
    if (!g_want) return;
    if (--g_wantFrames <= 0) { g_want = 0; return; }
    if (!CanAct(o)) return;
    int motion;
    float jump = 0;
    {
        const uintptr_t enemy = NearestEnemy(o);
        const bool high = enemy && kh2::Pos(enemy)[1] - kh2::Pos(o)[1] < -160;
        motion = (high ? 181 : 151) + (g_chain & 1);
        jump = high ? 1.0f : 0.0f;
    }
    if (!Attack(o, motion, jump)) return;
    g_chain++;
    g_chainAge = 120;
    Log("Riku: motion %d, chain %d", motion, g_chain);
    g_want = 0;
}

static void ApplyButtons(uintptr_t o) {
    WORD pr = g_pending;
    g_pending = 0;
    if (kh2::IsLiveGoofy(o)) { if (pr & 0x1000) kh2::ExecCommand(o, 1); }   // A: Attack
    else RikuButtons(o, pr);
    if ((pr & 0x2000) && (kh2::InIdleAction(o) || Weightless())) {   // B: jump (only on the ground, except in the throne room)
        ApplyMove(o);                                             // jump in the stick direction
        kh2::GroundJump(o);
    }
}

// ---------------------------------------------------------------- hooks
using ObjFn = void (*)(intptr_t obj);
using IntObjFn = int (*)(intptr_t obj);
using ActUpdFn = void (*)(void* self, intptr_t obj);
using ActVelFn = void* (*)(void* self, void* out, intptr_t obj, float speed);
static ObjFn o_MoveUpdate, o_FriendAI;
static IntObjFn o_FriendWarp;
static ActUpdFn o_IdleUpdate;
static ActVelFn o_IdleVelocity;

static void h_MoveUpdate(intptr_t o) {
    if (IsP2Goofy(o)) { ApplyMove(o); ApplyButtons(o); }
    o_MoveUpdate(o);
}

static void h_FriendAI(intptr_t o) {
    if (!IsP2Goofy(o)) { o_FriendAI(o); return; }
    void*& behaviour = Field<void*>(o, kh2::obj::FriendBehave);
    void* saved = behaviour;
    behaviour = nullptr;
    o_FriendAI(o);
    behaviour = saved;
}

// Player 2 is not dragged along behind Sora, except in the throne room once Riku is really far off: the game's own Riku is
// brought back up that way too, and on foot nobody gets back from down there.
static bool FarBehind(uintptr_t o) {
    uintptr_t sora = Weightless() ? kh2::Player() : 0;
    if (!sora) return false;
    const float *a = kh2::Pos(sora), *b = kh2::Pos(o);
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z > 6000.0f * 6000.0f;
}
static int h_FriendWarp(intptr_t o) { return IsP2Goofy(o) && !FarBehind(o) ? -1 : o_FriendWarp(o); }

static void h_IdleUpdate(void* self, intptr_t o) {
    if (IsP2Goofy(o)) ApplyMove(o);
    o_IdleUpdate(self, o);
}

static void* h_IdleVelocity(void* self, void* out, intptr_t o, float speed) {
    if (IsP2Goofy(o)) ApplyMove(o);
    return o_IdleVelocity(self, out, o, speed);
}

void Frame() {
    const input::P2State& p2 = input::P2();
    if (party::P2Sora()) {   // a second Sora takes player 2
        g_controlled = false;
        g_pending = 0;
        return;
    }
    // Only when player 2 plays Goofy instead of a second Sora (second_sora = 0).
    bool want = input::Joined() && (!g_cfg.secondSora || RikuFight()) && !Rescue();   // player 2 joined (LB + RB) -> Goofy (or Riku) is theirs
#ifdef KH2COOP_DEBUG
    want = want || (!g_cfg.secondSora && (p2.stickActive || g_controlled));   // keyboard stand-ins take Goofy too
#endif
    if (want != g_controlled) {
        g_controlled = want;
        g_pending = 0;
        Log(want ? "P2 toma el control de %s" : "P2 devuelve %s al juego", RikuFight() ? "Riku" : "Goofy");
    }
    if (g_controlled) g_pending |= p2.pressed;
    if (g_controlled || split::Running() || split::Wanted()) Refresh();
}

bool Install() {
    return Hook("MoveUpdate", 0x1403d6870, "40534883ec20488bd98b09e8f0690d00", (void*)h_MoveUpdate, (void**)&o_MoveUpdate)
        && Hook("IdleUpdate", 0x140422520, "48895c2408574883ec30f30f104a1c33", (void*)h_IdleUpdate, (void**)&o_IdleUpdate)
        && Hook("IdleVelocity", 0x140422350, "488bc4488958084889781055488d68a1", (void*)h_IdleVelocity, (void**)&o_IdleVelocity)
        && Hook("FriendAI", 0x1401b15f0, "40574883ec60f781180e000000000020", (void*)h_FriendAI, (void**)&o_FriendAI)
        && Hook("FriendWarpSpot", 0x1401b7750, "4055564157488d6c24b94881ece00000", (void*)h_FriendWarp, (void**)&o_FriendWarp)
        && CheckBytes(0x140422630, "48895c2408574883ec30f30f10053e14");   // IdleJump (ACTION_IDLE slot 9), called directly
}

}  // namespace friendctl
