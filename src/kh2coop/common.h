// KH2-Coop — shared infrastructure: logging, address translation, hook installation, keys, config.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <initializer_list>

namespace kc {

// ---------------------------------------------------------------- logging (provided by the loader)
using LogFn = void (*)(const char*, ...);
extern LogFn Log;

// ---------------------------------------------------------------- addresses
// All game addresses in this project are Ghidra VAs of the exe (image base 0x140000000).
extern uintptr_t g_base;
inline uintptr_t VA(uintptr_t ghidra) { return g_base + (ghidra - 0x140000000ull); }
inline unsigned long long Rel(uintptr_t live) { return live ? live - g_base + 0x140000000ull : 0; }
template <class T> inline T& Global(uintptr_t ghidra) { return *reinterpret_cast<T*>(VA(ghidra)); }
template <class T> inline T& Field(uintptr_t obj, size_t off) { return *reinterpret_cast<T*>(obj + off); }
template <class Fn> inline Fn GameFn(uintptr_t ghidra) { return reinterpret_cast<Fn>(VA(ghidra)); }

// Frame counter, advanced once per rendered frame by the core.
extern int g_frame;

// ---------------------------------------------------------------- hooks
// Every hook is declared next to the expected first bytes of the target function, so a game update
// that moves code makes the core refuse to install instead of patching the wrong place.
bool Hook(const char* name, uintptr_t va, const char* sigHex, void* detour, void** original);
bool CheckBytes(uintptr_t va, const char* sigHex);

// E-Dustries: "can I read n bytes here?" without touching the memory (VirtualQuery, no exceptions).
// IsBadReadPtr probes by faulting, and the game's .NET runtime turned one such fault into a stack overflow.
bool Readable(const void* p, size_t n);

// ---------------------------------------------------------------- keys
// Rising-edge detection for keyboard keys (polled once per frame from the game thread).
bool KeyPressed(int vk);
bool KeyDown(int vk);

// ---------------------------------------------------------------- config (kh2coop.ini next to the game exe)
struct Config {
    int  keySplit    = VK_F8;   // toggle split screen
    int  keyLayout   = VK_F5;   // E-Dustries: split screen side by side <-> top and bottom
    bool secondSora  = true;    // player 2 plays a second Sora (false: player 2 controls Goofy)
    bool splitAuto   = false;   // E-Dustries: player 2 joining turns split screen on ([coop] split_auto=1)
    int  splitLayout = 0;       // E-Dustries: the layout the split starts with: 0 side by side, 1 top and bottom
    float stackedZoom = 0.55f;  // E-Dustries: top and bottom: 1 = as near as the normal picture, smaller = further away
    float stackedHud = 0.7f;    // E-Dustries: size of both players' menus and gauges when the split is top and bottom
    int  p2MenuHide  = 1;       // E-Dustries: hide P2's command menu while the screen isn't split (0 off, 1, 2; 3: shown while P2 is choosing)
    int  p2MenuX     = 0;       // E-Dustries: p2_menu_hide=3: P2's menu, from the place of P1's (HUD units; negative y = higher)
    int  p2MenuY     = -162;
    bool effectGuard = true;    // E-Dustries: dead-effect position guard (crash 2026-12-15 00:44)
    bool lowHpBeep   = false;   // E-Dustries: the low-HP danger beep ([coop] low_hp_beep=1 brings it back)
    int  p2GaugeX    = -230;    // E-Dustries: P2's HP gauge X offset (HUD units, 683 = screen width) while the screen is shared
    float p2GaugeScale = 0.6f;  // E-Dustries: P2's HP gauge size while the screen is shared (1 = as big as P1's)
    bool p2Sync      = true;    // E-Dustries: player 2 copies player 1's level, gear and abilities on every join / zone load
    bool p2Revive    = true;    // E-Dustries: player 2 at 0 HP goes down (no game over) and gets back up
    int  p2ReviveSec = 15;      // E-Dustries: seconds until a downed player 2 gets up on its own (0 = only player 1's heal)
    bool shareHeals  = true;    // E-Dustries: an HP gain of one Sora (Cure, ...) also heals the other
    int  p2Look      = 0;       // E-Dustries: player 2's outfit in normal worlds. 0 normal, 1 Halloween Town, 2 Christmas Town, 3 Space Paranoids, 4 Timeless River
    int  p2BookPage  = 0;       // E-Dustries: Zexion's book when it catches player 2: 0 = Sora in player 2's own form, 65..73 = always this page, 74+ = first of 7 extra pages a mod added, one per form (base, Valor, Wisdom, Limit, Master, Final, Anti)
    bool p2Marker    = true;    // E-Dustries: a reticle on the screen edge points at player 2 while out of view (shared screen)
    int  p2MarkerSize = 60;     // E-Dustries: its size in percent (the game's own reticles are drawn at 50)
    char p2Voice[MAX_PATH] = {};   // E-Dustries: folder with player 2's battle voice files (absolute; empty = Sora's voice)
    int  bothForms   = 0;       // E-Dustries: both players in Drive forms at once: 0 off, 1 only measure file memory, 2 measure and load a trial set, 3 on (see forms.cpp)
    bool p2Always    = true;    // E-Dustries: player 2 is there in every area, also where Sora has no party (solo bosses, shops, towers)
    int  healProbe   = 0;       // E-Dustries: diagnostics. 1 = watch P1's HP writes + StatusSlotFor callers, 2 = watch P2's HP writes + death actions
};
extern Config g_cfg;
void LoadConfig();

// ---------------------------------------------------------------- state that outlives core reloads
// One block per game process, zero-filled on first use; its address is kept in the process environment so a
// reloaded core finds the same block (the game holds pointers into it, e.g. player 2's command menu).
struct Persistent {
    void* cmdMenu;               // cmdmenu.cpp: player 2's FIELD_COMMAND + HUD context block
    uintptr_t magicContainers[6];  // magic.cpp: player 2's effect containers (game heap)
    // party.cpp: player 2's own save data, standing in for Sora's in player 2's status slot
    bool p2SaveReady;
    uint8_t p2Form;                        // party.cpp: player 2's current Drive form (0 = none)
    alignas(16) uint8_t p2Record[0x120];   // character record (0x114 bytes, as save + (idx-1) * 0x114)
    alignas(16) uint8_t p2Root[0x1050];    // save root, up to and including the drive block (+0x1038..+0x1043)
    uint32_t soraRoom, soraRoomSet;        // party.cpp: the game's own room for Sora's files, and the value set over it
};
Persistent& Persist();

}  // namespace kc
