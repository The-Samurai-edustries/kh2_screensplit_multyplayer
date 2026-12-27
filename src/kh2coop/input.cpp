// Player-2 input.
//
// Facts (measured in-process, see research/NOTES.md):
//  - The PC input layer polls XInput users through GamePad objects (0x1408bb2a8 + i*0x140, user at +0x10;
//    GamePadRead 0x140134d10 converts XInputGetState into PS2-style port data). InputUpdate (0x140105810)
//    fills one port per GamePad and then moves the first port with input into port 0: whatever
//    controller is touched drives player 1. The engine converts ports 0/1 into pads 0/1.
//  - Steam Input exposes extra virtual XInput users inside the game (one physical controller can appear
//    as users 0 and 1), so XInput user numbers do not identify physical controllers.
//
// Design:
//  - Player 2 joins by holding LB + RB for one second on their controller; every XInput user that held
//    the gesture for most of that second (its virtual duplicates, which can lag a few frames) belongs to
//    player 2.
//    The controller rumbles to confirm (1 s on join, 2 s on leave). The same gesture leaves.
//  - For the game's input layer, player 2's users report a neutral state (XInputGetState hook), so
//    player 2 never drives player 1 and player 1 behaves exactly as in the original game.
//  - After InputUpdate, port 1 is filled from player 2's controller with the layer's own conversion
//    (GamePadRead); the engine turns port 1 into pad 1, which the second Sora reads (pads are swapped
//    around its object update, see party.cpp). Without player 2, port 1 is reported disconnected.
#include "modules.h"
#include "game.h"
#include "MinHook.h"
#include <cstdlib>
#include <climits>

using namespace kc;

namespace input {

struct XGamepad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
struct XState { DWORD packet; XGamepad pad; };
enum : WORD { XA = 0x1000, XB = 0x2000, XX = 0x4000, XY = 0x8000, XStart = 0x0010, XBack = 0x0020, XLB = 0x0100, XRB = 0x0200 };

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XState*);
using XInputSetStateFn = DWORD(WINAPI*)(DWORD, void*);
static XInputGetStateFn o_XInputGetState;   // trampoline: real device state
static XInputSetStateFn o_XInputSetState;   // trampoline

static int  g_p2Mask = 0;                    // XInput users that belong to player 2
static int  g_p2User = -1;                   // the one we read player 2 from
static bool g_rawRead = false;               // our own read through the input layer: no suppression

// What the controllers say: the real ones, or a test's pretend ones (only a game the boss picker started has those).
// The tests' second byte: 0 both players are pretend, 1 player 1 has the real controller, 2 player 2 has it (whatever the game
// itself reads as its first one, so a DualSense too).
static uint8_t g_realPort[0x44];
static bool g_readingReal;
static int RealSeat() { return boss::Pads()[1]; }
static void FromPort(const uint8_t* p, XGamepad* x) {
    static const WORD kMap[16] = { XBack, 0x40, 0x80, XStart, 1, 8, 2, 4, 0, 0, XLB, XRB, XY, XB, XA, XX };   // the port's buttons, PS2 order
    *x = {};
    WORD b = *reinterpret_cast<const WORD*>(p);
    for (int i = 0; i < 16; i++) if (b >> i & 1) x->buttons |= kMap[i];
    if (b >> 8 & 1) x->lt = 255;
    if (b >> 9 & 1) x->rt = 255;
    auto axis = [](int v, int sign) { return (SHORT)max(-32767, min(32767, (v - 0x80) * 256 * sign)); };
    x->rx = axis(p[2], 1); x->ry = axis(p[3], -1); x->lx = axis(p[4], 1); x->ly = axis(p[5], -1);
}
static DWORD Device(DWORD user, XState* st) {
    const uint8_t* fake = boss::Pads();
    if (!fake || !fake[0] || g_readingReal) return o_XInputGetState(user, st);
    if (user > 1) return ERROR_DEVICE_NOT_CONNECTED;
    if (st && user == 1 && RealSeat() == 2) { st->packet = kc::g_frame; FromPort(g_realPort, &st->pad); return 0; }
    if (user == 0 && RealSeat() == 1) return o_XInputGetState(user, st);
    if (st) { st->packet = kc::g_frame; memcpy(&st->pad, fake + 4 + user * sizeof(XGamepad), sizeof(XGamepad)); }
    return 0;
}

static DWORD WINAPI h_XInputGetState(DWORD user, XState* st) {
    DWORD r = Device(user, st);
    if (r == 0 && st && !g_rawRead && user < 4 && (g_p2Mask >> user & 1)) memset(&st->pad, 0, sizeof(st->pad));
    return r;
}

// Confirmation rumble. The game keeps setting the vibration of its GamePads every frame (usually to
// zero), so while ours runs it overrides the game's writes for those users. It goes to every XInput user
// of that controller: with Steam Input only one of the duplicates may reach the hardware.
static int g_rumbleMask = 0;

struct XVib { WORD l, r; };

static DWORD WINAPI h_XInputSetState(DWORD user, XVib* v) {
    if (user < 4 && (g_rumbleMask >> user & 1)) return 0;
    return o_XInputSetState(user, v);
}

static void Rumble(int mask, WORD strength) {
    g_rumbleMask = strength ? mask : 0;
    XVib v = {strength, strength};
    for (int u = 0; u < 4; u++)
        if (mask >> u & 1) o_XInputSetState(u, &v);
}

// ---------------------------------------------------------------- join / leave
static int g_rumbleFrames = 0;
static int g_rumbleUsers = 0;

static void UpdateJoin() {
    static int holdFrames[4];
    XState st[4] = {};
    bool ok[4] = {};
    for (int u = 0; u < 4; u++) ok[u] = Device(u, &st[u]) == 0;

    // Steam Input's virtual devices can drop out for a moment: read from another of player 2's users if one
    // still answers, and only treat the controller as gone after 2 s without any.
    static int lostFrames = 0;
    if (g_p2User >= 0 && !ok[g_p2User]) {
        for (int v = 0; v < 4; v++)
            if ((g_p2Mask >> v & 1) && ok[v]) { g_p2User = v; break; }
    }
    if (g_p2User >= 0 && !ok[g_p2User]) {
        if (++lostFrames == 120) {
            Log("jugador 2: mando desconectado");
            g_p2Mask = 0;
            g_p2User = -1;
        }
    } else {
        lostFrames = 0;
    }
    for (int u = 0; u < 4; u++) {
        bool combo = ok[u] && (st[u].pad.buttons & (XLB | XRB)) == (XLB | XRB);
        holdFrames[u] = combo ? holdFrames[u] + 1 : 0;
        if (holdFrames[u] != 60) continue;                        // held for one second
        if (g_p2User >= 0 && !(g_p2Mask >> u & 1)) continue;     // joined: only player 2's controller can leave
        int users = g_p2Mask >> u & 1 ? g_p2Mask : 0;
        if (users) {
            Log("jugador 2 sale (usuario XInput %d)", u);
            g_p2Mask = 0;
            g_p2User = -1;
            g_rumbleFrames = 120;                                 // leave: 2 s
        } else {
            g_p2Mask = 0;
            for (int v = 0; v < 4; v++)
                if (holdFrames[v] >= 30) g_p2Mask |= 1 << v;     // u and its duplicates
            g_p2User = u;
            Log("jugador 2 se une: usuario XInput %d (usuarios %x)", u, g_p2Mask);
            g_rumbleFrames = 60;                                  // join: 1 s
            users = g_p2Mask;
        }
        g_rumbleUsers = users;
        Rumble(users, 65535);                                     // confirmation on that controller
        for (int v = 0; v < 4; v++) holdFrames[v] = INT_MIN / 2;  // next gesture only after releasing
        break;
    }
    if (g_rumbleFrames > 0 && --g_rumbleFrames == 0) Rumble(g_rumbleUsers, 0);
}

// ---------------------------------------------------------------- port 1 <- player 2
// Port (0x44 bytes): +0 u16 buttons (PS2 order), +2..+5 sticks, +0x1f state (1 connected, 2 none).
static uint8_t* Port(int i) {
    uintptr_t dev = Global<uintptr_t>(0x14079cf00);
    return dev ? reinterpret_cast<uint8_t*>(dev + 0x18 + i * 0x44) : nullptr;
}

static uintptr_t GamePadForUser(int user) {
    for (int i = 0; i < 4; i++) {
        uintptr_t gp = VA(0x1408bb2a8) + i * 0x140;
        if (Field<int32_t>(gp, 0x10) == user) return gp;
    }
    return 0;
}

using InputUpdateFn = void (*)(uintptr_t dev);
using GamePadReadFn = void (*)(uintptr_t gamepad, uint8_t* port);
static InputUpdateFn o_InputUpdate;

// A test's pretend controllers: Windows has no device for them, so the game has no GamePad object either. This stands in for one.
static uintptr_t FakeGamePad(int user) {
    static uint8_t gp[4][0x140];
    *reinterpret_cast<int32_t*>(gp[user] + 0x10) = user;
    memset(gp[user] + 0x50, 0xff, 0x18);   // button and stick map: the game's own defaults
    return reinterpret_cast<uintptr_t>(gp[user]);
}

// Player 2 plays Riku against Final Xemnas. His moves in the green prompt (Dark Shield, Riku's half of the laser barrage) are on
// player 1's Triangle: player 2's works too. While Riku has to save Sora the game steers him with player 1's controller: then it is
// player 2's, and player 1's still works as well (the pause menu, or a player 2 who has put the controller down).
static void RikuButtons(uint8_t* p0, const uint8_t* p1) {
    constexpr uint16_t kTriangle = 0x1000, kStart = 0x0008, kSelect = 0x0001;
    uint16_t &b0 = *reinterpret_cast<uint16_t*>(p0), b1 = *reinterpret_cast<const uint16_t*>(p1);
    static bool last;
    bool rescue = friendctl::Rescue();
    if (rescue != last) Log(rescue ? "Riku salva a Sora: lo lleva el jugador 2" : "Riku: fin del rescate");
    last = rescue;
    if (!rescue) {
        // Only player 1 starts a team Limit (Eternal Session, all of Sora's MP); once it runs, player 2 presses along.
        // The prompt player 1 has now: menu +0xb42. The commands that start a team Limit all have kind 0x51 in the command list.
        uint16_t offered = Global<uint16_t>(0x142a10620 + 0xb42);
        uintptr_t cmd = offered ? GameFn<uintptr_t (*)(int)>(0x1403b68b0)(offered) : 0;
        if (!cmd || Field<uint16_t>(cmd, 2) != 0x51) b0 |= b1 & kTriangle;
        return;
    }
    b0 |= b1 & ~(kStart | kSelect);
    for (int s = 2; s <= 4; s += 2)   // each stick: player 2's when it is pushed
        if (abs(p1[s] - 0x80) > 0x20 || abs(p1[s + 1] - 0x80) > 0x20) { p0[s] = p1[s]; p0[s + 1] = p1[s + 1]; }
}

static void h_InputUpdate(uintptr_t dev) {
    bool fake = boss::Pads() && boss::Pads()[0];
    g_readingReal = fake && RealSeat();
    o_InputUpdate(dev);
    g_readingReal = false;
    if (fake && RealSeat() && Port(0)) memcpy(g_realPort, Port(0), sizeof(g_realPort));
    if (fake && RealSeat() != 1 && Port(0)) GameFn<GamePadReadFn>(0x140134d10)(FakeGamePad(0), Port(0));
    uint8_t* p1 = Port(1);
    if (!p1 || Field<int32_t>(dev, 0x14) < 2) return;
    uintptr_t gp = g_p2User < 0 ? 0 : fake ? FakeGamePad(g_p2User) : GamePadForUser(g_p2User);
    if (gp) {
        g_rawRead = true;
        GameFn<GamePadReadFn>(0x140134d10)(gp, p1);   // the layer's own XInput -> port conversion
        g_rawRead = false;
        uint8_t* p0 = Port(0);
        if (p0 && friendctl::RikuFight()) RikuButtons(p0, p1);
    } else {
        *reinterpret_cast<uint16_t*>(p1) = 0;          // no player 2: port 1 disconnected
        memset(p1 + 2, 0x80, 4);
        p1[0x1f] = 2;
    }
}

// ---------------------------------------------------------------- player-2 state for the mod
static P2State g_p2;
static WORD g_prevButtons;

const P2State& P2() { return g_p2; }

bool Joined() { return g_p2User >= 0; }

WORD TakePressed() {
    WORD p = g_p2.pressedAccum;
    g_p2.pressedAccum = 0;
    return p;
}

static float Axis(SHORT v) {
    float f = v / 32767.0f;
    return fabsf(f) < 0.24f ? 0.0f : (f < -1 ? -1.0f : f > 1 ? 1.0f : f);
}

void Frame() {
    UpdateJoin();
    float x = 0, y = 0, cx = 0, cy = 0;
    WORD buttons = 0;
    XState st{};
    if (g_p2User >= 0 && Device(g_p2User, &st) == 0) {
        x = Axis(st.pad.lx);
        y = Axis(st.pad.ly);
        cx = Axis(st.pad.rx);
        cy = Axis(st.pad.ry);
        buttons = st.pad.buttons;
    }
#ifdef KH2COOP_DEBUG
    // keyboard stand-ins for player 2 (debug builds): IJKL stick, N/M camera, U = A, O = B
    if (KeyDown('N')) cx -= 1;
    if (KeyDown('M')) cx += 1;
    if (KeyDown('U')) buttons |= XA;
    if (KeyDown('O')) buttons |= XB;
    if (KeyDown('J')) x -= 1;
    if (KeyDown('L')) x += 1;
    if (KeyDown('I')) y += 1;
    if (KeyDown('K')) y -= 1;
#endif
    float m = sqrtf(x * x + y * y);
    if (m > 1) { x /= m; y /= m; }
    g_p2.camX = cx < -1 ? -1 : cx > 1 ? 1 : cx;
    g_p2.camY = cy < -1 ? -1 : cy > 1 ? 1 : cy;
    g_p2.stickX = x;
    g_p2.stickY = y;
    g_p2.stickActive = m > 0.01f;
    g_p2.buttons = buttons;
    g_p2.pressed = buttons & ~g_prevButtons;
    g_p2.pressedAccum |= g_p2.pressed;
    g_prevButtons = buttons;
}

void SwapPads() {
    uint8_t* pad0 = reinterpret_cast<uint8_t*>(VA(kh2::Pad0));
    uint8_t tmp[kh2::PadSize];
    memcpy(tmp, pad0, kh2::PadSize);
    memcpy(pad0, pad0 + kh2::PadSize, kh2::PadSize);
    memcpy(pad0 + kh2::PadSize, tmp, kh2::PadSize);
}

bool Install() {
    HMODULE xi = GetModuleHandleA("xinput1_4.dll");
    if (!xi) xi = LoadLibraryA("xinput1_4.dll");
    void* get = xi ? reinterpret_cast<void*>(GetProcAddress(xi, "XInputGetState")) : nullptr;
    void* set = xi ? reinterpret_cast<void*>(GetProcAddress(xi, "XInputSetState")) : nullptr;
    if (!get || !set || MH_CreateHook(get, (void*)h_XInputGetState, (void**)&o_XInputGetState) != MH_OK ||
        MH_CreateHook(set, (void*)h_XInputSetState, (void**)&o_XInputSetState) != MH_OK) {
        Log("hook XInputGetState/SetState: fallo");
        return false;
    }
    return Hook("InputUpdate", 0x140105810, "4c8bdc564881ecf0000000488b05d639", (void*)h_InputUpdate, (void**)&o_InputUpdate)
        && CheckBytes(0x140134d10, "4c8bdc5355574883ec70488b05d74462");   // GamePadRead, called directly
}

void Shutdown() { Rumble(g_rumbleUsers, 0); }

}  // namespace input
