// Player 2's magic effects.
//
// Each loaded spell (table 0x142a23a80, 6 entries of 0x50: +0x18 effect container, +0x48 spell data) has one
// effect container, set up on zone load by MagicZoneSetup (0x1403c5a90 -> ContainerInit 0x1402c6320, which
// also links it into the global container list 0x140b63608) and torn down by MagicZoneCleanup (0x1403c5750:
// ContainerClear 0x1402c6490 kills its effects, ContainerUnlink 0x1402c5730). CastMagic (0x1403c5170) starts
// the spell's script (ScriptStart 0x1403e1790(script, entry 0x14, args, count)) with {caster, container, level, ...}, and the
// script spawns / kills its effects by id in that container. With a single container per spell, one Sora's
// cast killed the other's effects of the same spell (e.g. Reflect's barrier), and the first Sora's script
// then asked for the position of an effect that no longer existed (crash in 0x14041e2c0).
//
// Player 2 gets a container of its own per loaded spell, built and torn down with the zone's, and the
// second Sora's casts start their script with it.
#include "modules.h"
#include "game.h"

using namespace kc;

namespace magic {

static const uintptr_t kMagicTable = 0x142a23a80;
static const size_t kEntrySize = 0x50;
static const size_t kContainerOffset = 0x18;
static const size_t kContainerSize = 0x30;
static const int kSpells = 6;

static uintptr_t* Containers() { return Persist().magicContainers; }
static uintptr_t Entry(int i) { return VA(kMagicTable) + i * kEntrySize; }

static void BuildContainers() {
    for (int i = 0; i < kSpells; i++) {
        uintptr_t data = Field<uintptr_t>(Entry(i), kContainerOffset);   // the spell's effect data
        if (!Field<uintptr_t>(Entry(i), 0) || !data || Containers()[i]) continue;
        void* c = GameFn<void* (*)(size_t)>(0x140152430)(kContainerSize);   // game heap (handle-encodable)
        if (!c) continue;
        memset(c, 0, kContainerSize);
        GameFn<void (*)(void*, uintptr_t, int)>(0x1402c6320)(c, data, 0);
        Containers()[i] = reinterpret_cast<uintptr_t>(c);
    }
}

static void DestroyContainers() {
    for (int i = 0; i < kSpells; i++) {
        uintptr_t c = Containers()[i];
        if (!c) continue;
        GameFn<void (*)(uintptr_t)>(0x1402c6490)(c);                      // kill its effects
        if (Field<uintptr_t>(c, 0)) GameFn<void (*)(uintptr_t)>(0x1402c5730)(c);   // unlink from the global list
        GameFn<void (*)(uintptr_t)>(0x140152570)(c);
        Containers()[i] = 0;
    }
}

// ---------------------------------------------------------------- hooks
using VoidFn = void (*)();
using CastMagicFn = void* (*)(uintptr_t caster, uint32_t magic, char flag);
using ScriptStartFn = void (*)(uintptr_t script, uintptr_t entry, uint32_t* args, int count);
static VoidFn o_ZoneSetup, o_ZoneCleanup;
static CastMagicFn o_CastMagic;
static ScriptStartFn o_ScriptStart;
static bool g_p2Cast = false;

// E-Dustries: player 2's Cure heals player 2. The heal part of the spell's script (entry 0x15, MAGIC_SHOT, started
// by the caster's motion through 0x1403c6150) goes over "party members" 0..3 (0x1403d5c50: 0 = g_Player, 1..2 = the
// friend table) and heals the ones near the spell's target. Player 2 is neither, so that player's own Cure only reached them
// through player 1 (share_heals), i.e. not at all with player 1 out of range, as in most boss fights. While that
// script runs (0x142a250b0 = the running script), member 0 is player 2 (cmdmenu.cpp, h_PartyMember).
static const uintptr_t kRunningScript = 0x142a250b0;
static const uint8_t kCureKind = 3;        // first byte of the spell's data (00battle 'magc')
static const ULONGLONG kCureMs = 3000;     // the heal runs on the script's next update; never trust it for longer
static bool g_p2CastCure = false;
static uintptr_t g_cureScript = 0;         // player 2's last Cure script
static ULONGLONG g_cureShot = 0;           // when its heal part started; 0 = not running

static bool IsCure(uint32_t spell) {
    for (int i = 0; i < kSpells; i++) {
        uintptr_t data = Field<uintptr_t>(Entry(i), 0x48);
        if (data && Field<uint16_t>(data, 0x26) == spell) return Field<uint8_t>(data, 0) == kCureKind;
    }
    return false;
}

bool P2CureRecent() { return g_cureShot && GetTickCount64() - g_cureShot < kCureMs; }
bool P2CureRunning() { return g_cureScript && P2CureRecent() && Global<uintptr_t>(kRunningScript) == g_cureScript; }

// E-Dustries: EffectPos 0x1402be970 = `mov rcx,[rcx+0x30]; jmp 0x1402c2fe0` (position of an effect instance).
// A killed instance has +0x30 = 0, and the script syscall 0x14041e2c0 still asks for its position: the
// returned pointer is garbage and the copy at 0x1401a8e65 faults (crash 2026-12-15 00:44, same as the
// author's "Piro with Sora P2" note). A dead instance now reports a harmless zero position instead.
// The script can go on asking after the instance's memory was given back too: then +0x30 holds the engine's filler for free
// memory (0xEFACCAFE, crash 2026-12-30 23:53, the second question about one instance; the first one was caught here).
using EffectPosFn = uintptr_t (*)(uintptr_t inst);
static EffectPosFn o_EffectPos;
alignas(16) static float g_zeroPos[4] = {0.f, 0.f, 0.f, 1.f};

static const uintptr_t kFreedMemory = 0xefaccafeefaccafeull;

static uintptr_t h_EffectPos(uintptr_t inst) {
    uintptr_t place = inst ? Field<uintptr_t>(inst, 0x30) : 0;   // the game's own code reads +0x30 unchecked too
    if (!place || place == kFreedMemory) {
        static int n = 0;
        if (n++ < 20) Log("efecto muerto consultado (%llx): posicion 0 en lugar de cierre", (unsigned long long)inst);
        return reinterpret_cast<uintptr_t>(g_zeroPos);
    }
    return o_EffectPos(inst);
}

// E-Dustries: ribbon effects (trails, King Mickey's light). Each asks for 256 vertices per draw (0x140111970) and writes to
// them without checking the answer, which is NULL once the frame's vertex buffer is full (crash of 2026-12-15 00:53).
// Mickey's light grows to 210 ribbons, half the buffer; the split screen draws everything twice. Ribbons past a limit are
// skipped, so the rest of the frame (HUD included) still fits. One picture alone never gets there.
using RibbonDrawFn = void (*)(uintptr_t inst, uintptr_t params, uintptr_t node);
static RibbonDrawFn o_RibbonDraw;
static void h_RibbonDraw(uintptr_t inst, uintptr_t params, uintptr_t node) {
    uintptr_t ctx = GameFn<uintptr_t (*)()>(0x14011c150)();
    if (ctx) {
        uintptr_t other = Field<uintptr_t>(ctx, 0x59b8);   // same two places as the allocator 0x140121ff0
        uintptr_t buf = other ? other + 0x68 + (intptr_t)Field<int32_t>(other, 0x58) * 0x58
                              : ctx + 0xc90 + 0x4b08 + (uintptr_t)Field<uint32_t>(ctx, 0xc90 + 0x4afc) * 0x58;
        uint64_t size = Field<uint64_t>(buf, 0x28);
        uint32_t used = Field<uint32_t>(buf, 0x30);
        bool firstOfTwo = split::Running() && Global<int32_t>(kh2::CamIndex) == 0;
        uint64_t limit = firstOfTwo ? size / 8 * 3 : size / 4 * 3;
        if (size && used > limit) {
            static int n = 0;
            if (n++ < 10) Log("estela omitida: memoria de vertices %u de %llu KB", used >> 10, (unsigned long long)(size >> 10));
            return;
        }
    }
    o_RibbonDraw(inst, params, node);
}

static void h_ZoneSetup() {
    o_ZoneSetup();
    for (int i = 0; i < kSpells; i++) Containers()[i] = 0;   // previous zone's were destroyed with it
    BuildContainers();
}

static void h_ZoneCleanup() {
    DestroyContainers();   // before the spells' data goes away
    o_ZoneCleanup();
}

static void* h_CastMagic(uintptr_t caster, uint32_t spell, char flag) {
#ifdef KH2COOP_DEBUG
    Log("CastMagic: lanzador %llx (%s) magia %x", Rel(caster),
        caster == kh2::Player() ? "P1" : caster == party::P2Sora() ? "P2" : "otro", spell);
#endif
    bool p2 = caster && caster == party::P2Sora();
    if (p2) BuildContainers();   // e.g. first cast after a core reload in the middle of a zone
    g_p2Cast = p2;
    g_p2CastCure = p2 && IsCure(spell);
    void* r = o_CastMagic(caster, spell, flag);
    g_p2Cast = g_p2CastCure = false;
    return r;
}

// Args: `count` {u32 handle/value, u32 tag} pairs: caster, container, level, ...
static void h_ScriptStart(uintptr_t script, uintptr_t entry, uint32_t* args, int count) {
    if ((uint32_t)entry == 0x14) {
        if (g_p2CastCure) { g_cureScript = script; g_cureShot = 0; }
        else if (script == g_cureScript) { g_cureScript = 0; g_cureShot = 0; }   // the address is another spell's now
    } else if ((uint32_t)entry == 0x15 && script && script == g_cureScript) {
        g_cureShot = GetTickCount64();
        static int n = 0;
        if (n++ < 40) Log("Cura de Sora P2: se cura a si mismo");
    }
    if (g_p2Cast && (uint32_t)entry == 0x14 && args && count >= 2) {
        uintptr_t container = kh2::HandleToPtr(args[2]);
        for (int i = 0; i < kSpells; i++)
            if (container == Entry(i) + kContainerOffset && Containers()[i]) {
                args[2] = kh2::PtrToHandle(reinterpret_cast<void*>(Containers()[i]));
                break;
            }
    }
    o_ScriptStart(script, entry, args, count);
}

bool Install() {
    return Hook("MagicZoneSetup", 0x1403c5a90, "48895c240848896c2410488974241857", (void*)h_ZoneSetup, (void**)&o_ZoneSetup)
        && Hook("MagicZoneCleanup", 0x1403c5750, "48895c241848896c2420574883ec4048", (void*)h_ZoneCleanup, (void**)&o_ZoneCleanup)
        && Hook("CastMagic", 0x1403c5170, "48895c241048896c2418565741544156", (void*)h_CastMagic, (void**)&o_CastMagic)
        && Hook("ScriptStart", 0x1403e1790, "48895c24084889742410574883ec2041", (void*)h_ScriptStart, (void**)&o_ScriptStart)
        && CheckBytes(0x1402c6320, "40534883ec20488911488d4210488941")    // ContainerInit
        && CheckBytes(0x1402c6490, "48895c2418564883ec20488b5918488b")    // ContainerClear
        && CheckBytes(0x1402c5730, "4889742418574883ec20488b3dc7de89")    // ContainerUnlink
        && CheckBytes(0x140152430, "488bd14533c0488b0de3848600488b01")    // game heap alloc
        && CheckBytes(0x140152570, "488bd1488b0da6838600488b0148ff60")    // game heap free
        && (!g_cfg.effectGuard ||
            Hook("RibbonDraw", 0x1404b9260, "4c8bdc55574156498dab58ffffff4881", (void*)h_RibbonDraw, (void**)&o_RibbonDraw))
        && (!g_cfg.effectGuard ||
            Hook("EffectPos", 0x1402be970, "488b4930e967460000", (void*)h_EffectPos, (void**)&o_EffectPos));
}

}  // namespace magic
