// Second Sora (player 2), spawned by the engine itself in Goofy's party slot.
//
// While player 2 is joined (and second_sora is on) Goofy's slot resolves to Sora: on area loads the
// spawn lists create the second Sora directly, and joining / leaving in the middle of an area swaps
// Goofy <-> second Sora live (see the swap section).
//
// Spawn lists use pseudo ids 0x237/0x238 = party slot 1/2, resolved by PartySlotObjId(slot) (0x1403c32e0)
// to the world's Goofy/Donald objentry. In coop mode Goofy's slot resolves to Sora's objentry
// (SoraObjId(0) = 0x140405190), so a second YS::SORA is created through the normal spawn path.
//
// The SORA constructor (0x140405030) assumes a single player:
//  - it overwrites g_Player / g_Sora and other "the player" globals -> restored to P1;
//  - StatusSlotFor(charId) (0x1403c04e0) reuses the slot already holding Sora -> P2 gets its own slot.
//
// NOTE (roadmap step 3): the status slot still uses an unused-id trick; to be replaced by the pool API.
#include "modules.h"
#include "game.h"
#include <intrin.h>
#include <utility>

using namespace kc;

namespace party {

static bool g_coopMode = false;          // Goofy's party slot resolves to Sora
static const int kGoofySlot = 1;          // player 2's party slot on a zone load. The save sets the order: Goofy or Donald
static bool g_pendingP2 = false;
static bool g_inP2Ctor = false;
static uintptr_t g_p2Sora = 0;

uintptr_t P2Sora() {
    return (kh2::IsLiveSora(g_p2Sora) && g_p2Sora != kh2::Player()) ? g_p2Sora : 0;
}

// E-Dustries: player 1's Sora. When player 1 falls and King Mickey steps in, the game makes Mickey the player (g_Player)
// and keeps the fallen Sora in g_Sora: alive, standing idle, out of the player's place.
static uintptr_t P1Sora() {
    uintptr_t p = kh2::Player();
    if (kh2::IsLiveSora(p) && p != g_p2Sora) return p;
    uintptr_t s = Global<uintptr_t>(kh2::SoraPtr);
    return s != g_p2Sora && kh2::IsLiveSora(s) ? s : 0;
}
static uint32_t* P1Status() {
    uintptr_t p1 = P1Sora();
    if (!p1) p1 = kh2::Player();
    return p1 ? Field<uint32_t*>(p1, kh2::obj::Status) : nullptr;
}

// ---------------------------------------------------------------- current form, per player
// The current Drive form is one save byte (0x1409acdd4): FormChangeRequest 0x14040ce60 compares against it
// and sets it, and a zone load builds the player in it (SoraObjId(form)). It is player 1's; player 2's is kept
// in the persistent block and is the current form only while player 2's code runs (its object update and its
// constructors), so player 2 drives / reverts / reloads in its own form and player 1 never inherits it.
static const uintptr_t kCurrentForm = 0x1409acdd4;
static int g_p2FormDepth = 0;

static void SwapForm() { std::swap(Global<uint8_t>(kCurrentForm), Persist().p2Form); }
struct P2FormScope {
    P2FormScope() { if (g_p2FormDepth++ == 0) SwapForm(); }
    ~P2FormScope() { if (--g_p2FormDepth == 0) SwapForm(); }
};

// ---------------------------------------------------------------- P1 globals
// The SORA constructor binds "the player" globals to whatever Sora it builds. Measured list (v0.36):
//   0x142a105d0 g_Player, 0x142ae9a28 g_Sora, 0x140718cb0 camera target, 0x140abcfe8 HUD party table [0],
//   0x142a10420 player-control pointer, and fields of the single player controller 0x142a10620:
//   +0xae0 (0x142a11100), +0xc20 (0x142a11240), +0xc38 (0x142a11258, its owner).
//   (The HUD's GAUGE_PLAYER +0x40 is kept on P1 by hud.cpp.)
// Each one that points at P2 goes back to P1. (Lists such as the active-object list head 0x142a171c8 are
// left alone: they legitimately point at the new object.)
static const uintptr_t kP1Globals[] = {kh2::PlayerPtr, kh2::SoraPtr, kh2::CameraTarget, 0x140abcfe8,
                                       0x142a10420, kh2::PlayerControl, 0x142a11240, 0x142a11258};
static int g_repairFrames;
static uintptr_t g_repairP1;

static void RepairP1Pointers(uintptr_t p1, uintptr_t p2) {
    if (!p1 || !p2) return;
    for (uintptr_t g : kP1Globals)
        if (Global<uintptr_t>(g) == p2) {
            Global<uintptr_t>(g) = p1;
            Log("  puntero P1 restaurado en %llx", (unsigned long long)g);
        }
}

// ---------------------------------------------------------------- hooks
using SlotIdFn = uint32_t (*)(int slot);
using SoraCtorFn = void* (*)(void* self, void* objentry, int form, uint64_t p4, void* pos, uint32_t yaw);
using StatusSlotFn = uint32_t* (*)(int charId);
using ObjFn = void (*)(intptr_t obj);
static SlotIdFn o_PartySlotObjId;
static SoraCtorFn o_SoraCtor;
static StatusSlotFn o_StatusSlotFor;
static ObjFn o_ObjUpdate;

// ---------------------------------------------------------------- E-Dustries: player 2's outfit (p2_look)
// Sora's world outfits are their own object entries (read from the game's 00objentry.bin, 2026-12-21): same
// character id (1), type 0 (player), and Sora's own animation files, so an outfit is only a model swap.
// Columns: base, Valor, Wisdom, Master, Final, Anti, Limit. The base look is loaded by the zone load
// (h_PartySlotObjId), a form's look by the form change itself (h_FormLoad). Player 2 is only re-dressed where the
// world itself gives normal Sora (the first row): world outfits with their own moves (Atlantica, the light cycle,
// ...) stay untouched.
static const uint16_t kSoraLooks[5][7] = {
    {0x054, 0x055, 0x056, 0x057, 0x058, 0x059, 0x95d},   // normal
    {0x2b5, 0x3e6, 0x3e7, 0x3e8, 0x3e9, 0x3ea, 0x95e},   // Halloween Town
    {0x955, 0x956, 0x957, 0x958, 0x959, 0x95a, 0x95f},   // Christmas Town
    {0x656, 0x669, 0x66b, 0x66d, 0x66f, 0x671, 0x960},   // Space Paranoids
    {0x657, 0x66a, 0x66c, 0x66e, 0x670, 0x672, 0x961},   // Timeless River
};

// Sora's normal (not a Drive form) object id in this world.
static uint32_t BaseId() { return GameFn<uint32_t (*)(int)>(0x140405190)(0) & 0xFFFF; }

static uint32_t P2LookId(uint32_t soraId) {
    if (looks::Any()) {             // player 2's own models, for every world (looks.cpp); p2_look is for borrowing one of Sora's
        uint32_t own = looks::For(soraId);
        return own ? own : soraId;
    }
    int look = g_cfg.p2Look;
    if (look <= 0 || look > 4) return soraId;
    for (int form = 0; form < 7; form++)
        if (kSoraLooks[0][form] == soraId) return kSoraLooks[look][form];
    return soraId;
}

// Resource entries (list 0x1429f33c8; ResFind 0x14039e1e0(name, -1)): +1 state (0 queued / settled, 1..2 loading,
// 3 ready), +2 references, +0x48 priority, +0x50 size, +0x58 address. An entry exists as soon as it is queued and gets
// its address before the file is read, so only state 3 with an address counts as loaded.
// The loader keeps the files packed in priority order and re-packs them in its GC pass (0x14039d460 -> 0x14039d590).
// A new entry at Sora's priority (2300) therefore moves the weapons, Donald and Goofy; doing that in the middle of a
// zone, with those objects alive, crashed the game (edustries.18 and .19, dumps of 2026-12-21). The outfit is only
// ever requested by a zone load, before the zone's objects exist.
static bool ResLoaded(const char* name) {
    uintptr_t e = GameFn<uintptr_t (*)(const char*, int)>(0x14039e1e0)(name, -1);
    // Priority 10000 and up: left over from the last area, the game may load something over it at any time.
    return e && Field<uint8_t>(e, 1) == 3 && Field<uintptr_t>(e, 0x58) != 0 && Field<int32_t>(e, 0x48) < 10000;
}

// Loaded, also right after the game asked for it again (0x14039e000 puts a loaded file's state back to 0 until the next
// packing pass): a loaded file's current address (+0x58) is the one it was read to (+0x60).
static bool ResInMemory(const char* name) {
    uintptr_t e = GameFn<uintptr_t (*)(const char*, int)>(0x14039e1e0)(name, -1);
    if (!e || !Field<uintptr_t>(e, 0x58)) return false;
    uint8_t state = Field<uint8_t>(e, 1);
    return state == 3 || (state == 0 && Field<uintptr_t>(e, 0x58) == Field<uintptr_t>(e, 0x60));
}

static bool ObjModelResident(uint32_t id) {
    uintptr_t objentry = GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(id);
    if (!objentry) return false;
    char name[96] = {};
    const char* model = GameFn<const char* (*)(uintptr_t, char*)>(0x1403e0b50)(objentry, name);
    if (!model || !ResLoaded(model)) return false;
    char moves[96];
    if (looks::OwnMoves(objentry, moves) && !ResLoaded(moves)) return false;
    // The model's companion archive (<model>.a.<language>, queued with it) has to be in memory too.
    char other[96] = {};
    strncpy_s(other, model, _TRUNCATE);
    char* dot = strrchr(other, '.');
    if (!dot || _stricmp(dot, ".mdlx") != 0) return true;
    static const char* kLangs[] = {".a.us", ".a.fm", ".a.uk", ".a.jp", ".a.fr", ".a.gr", ".a.it", ".a.sp"};
    for (const char* lang : kLangs) {
        strcpy_s(dot, sizeof(other) - (dot - other), lang);
        if (GameFn<uintptr_t (*)(const char*, int)>(0x14039e1e0)(other, -1)) return ResLoaded(other);
    }
    // Nobody asked for one. Fine only for a model that has none (object entry +0x48 bit 0: _RTN, _NPC, _MEMO ...). Every other one is
    // looked up by the constructor 0x1403e6120, and a missing file is a null read there (crash 2026-12-31 00:14).
    return (Field<uint8_t>(objentry, 0x48) & 1) != 0;
}

// The outfit's own right-hand Keyblade (WeaponObjId 0x1403e0cc0(objentry, hand): an outfit has its own weapon models,
// and the Keyblade can be changed after the zone load). Building a Sora whose weapon is not in memory crashes.
static bool OutfitResident(uint32_t id) {
    if (!ObjModelResident(id)) return false;
    uintptr_t objentry = GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(id);
    uint32_t weapon = GameFn<uint32_t (*)(uintptr_t, int)>(0x1403e0cc0)(objentry, 0);
    if (weapon && !ObjModelResident(weapon)) return false;
    // The normal look: its Keyblade can also be in memory only for a form (player 1 changed the Keyblade while player 2 was out).
    // That copy goes with the next form, and a Keyblade of the normal look isn't found there at all (crash in 0x14039cc40).
    if (!weapon || id != P2LookId(BaseId())) return true;
    uintptr_t w = GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(weapon);
    char name[96] = {};
    const char* model = w ? GameFn<const char* (*)(uintptr_t, char*)>(0x1403e0b50)(w, name) : nullptr;
    return model && forms::InBaseOutfit(model);
}

static bool g_inObjPreload = false;   // resolving a party slot for a preload (the outfit is requested, not spawned)

// E-Dustries: player 2 without a party slot (p2_always). Player 2 used to exist only in the place of a party member, so in the areas
// where Sora is alone (solo bosses, shops, towers) there was no player 2. Two kinds of those: the party is "nobody" (this function
// returns 0) or it has names but the area never places them. There, player 2 is made right after player 1, in the same step
// (h_SpawnFromEntry), which is when and in which order every normal area makes them. Idea of a second player that comes with player
// 1's own spawn, not with a partner's: TCM-Murray's online co-op mod; the way it is done here is our own.
static bool g_forceSlot;     // player 2 is being loaded or made for an area without a place for them
static bool g_withoutSlot;   // the living player 2 stands in nobody's place: the slot is its member's again
static bool g_shuttingDownNow();
static bool AlwaysHere() {
    // Not in Atlantica (world 11): swimming and the songs, with their own controls and screens.
    return g_cfg.p2Always && g_cfg.secondSora && Global<uint8_t>(0x140717008) != 11 && !friendctl::RikuFight() && !g_shuttingDownNow();
}

static uint32_t h_PartySlotObjId(int slot) {
    uint32_t id = o_PartySlotObjId(slot);
    if (!g_coopMode || slot != kGoofySlot) return id;
    if (!g_forceSlot && (!id || g_withoutSlot && P2Sora() && kh2::IsLiveSora(kh2::Player()))) return id;
    uint32_t soraId = GameFn<uint32_t (*)(int)>(0x140405190)(Persist().p2Form) & 0xFFFF;   // in player 2's form
    // E-Dustries: player 2's outfit. A zone load's preload (no live player 1 yet) requests it; a spawn only gets it once
    // it is in memory. Anything else stays normal Sora (always resident: player 1 is Sora).
    uint32_t lookId = P2LookId(soraId);
    if (lookId != soraId) {
        bool resident = OutfitResident(lookId), zoneLoad = g_inObjPreload && !kh2::IsLiveSora(kh2::Player());
        Log("p2_look: %s, modelo %x %s", g_inObjPreload ? (zoneLoad ? "precarga de zona" : "precarga a media zona") : "aparicion",
            lookId, resident ? "en memoria" : zoneLoad ? "pedido" : "no esta: aspecto normal");
        if (resident || zoneLoad) soraId = lookId;
    }
    Log("hueco %d: objentry %x -> Sora %x", slot, id, soraId);
    g_pendingP2 = true;
    return soraId;
}

// ---------------------------------------------------------------- player 2's save data
// A status slot is loaded from (0x1403c1d90) and written back to (0x1403c2120) the character's save record
// (slot +0x250: save 0x1409abda0 + (idx-1)*0x114 via 0x1403a14e0) and, for Sora, the save root (slot +0x26c:
// drive / form gauges at +0x1038..+0x1043). Both are Sora's own: a slot for player 2 bound to them would mix
// HP / MP / Drive with player 1's on every load and write-back. Player 2's slot is bound to player 2's own
// copies instead, made from Sora's the first time (they live in the process-persistent block; the engine's
// handle codec registers that memory region by itself).
static const uintptr_t kSaveRoot = 0x1409abda0;

static void BindP2SaveData(uint32_t* slot, int charId) {
    Persistent& ps = Persist();
    if (!ps.p2SaveReady) {
        void* record = GameFn<void* (*)(void*, int)>(0x1403a14e0)(reinterpret_cast<void*>(VA(kSaveRoot)), charId);
        if (record) memcpy(ps.p2Record, record, 0x114);
        memcpy(ps.p2Root, reinterpret_cast<void*>(VA(kSaveRoot)), sizeof(ps.p2Root));
        ps.p2SaveReady = true;
        Log("datos de partida propios del jugador 2 creados");
    }
    // E-Dustries: player 2 keeps up with player 1. The record (OpenKH SaveCharacter.cs, CharacterFinalMix: +0
    // weapon, +4/+5 HP cur/max, +6/+7 MP cur/max, +8..+0xb AP/Str/Mag/Def boosts, +0xf level, +0x14 armor,
    // +0x24 accessories, +0x34 items, +0x54 abilities) was copied once, at player 2's first join, so player 2
    // drifted behind player 1's levels, gear and abilities. Every new slot for player 2 (join, zone load) now
    // takes player 1's record again, keeping only player 2's current HP and MP (capped at the new maximums) and MP Charge
    // (+0xc what is left of it, +0xd its length, 0 = not recharging; the slot's write-back 0x1403c2120 stores them with HP
    // and MP). Without it, player 2 changing area while recharging got player 1's "not recharging" and stayed at 0 MP
    // (edustries.32, 04:06 to 04:24; dump of 2026-12-23 03:21: 0 of 100 MP, not recharging), or, the other way round, had MP
    // and could not cast.
    if (g_cfg.p2Sync && charId == 1) {
        auto* rec = static_cast<uint8_t*>(GameFn<void* (*)(void*, int)>(0x1403a14e0)(reinterpret_cast<void*>(VA(kSaveRoot)), charId));
        if (rec && rec != ps.p2Record) {
            uint8_t hp = ps.p2Record[4], mp = ps.p2Record[6], oldLevel = ps.p2Record[0xf];
            uint8_t chargeLeft = ps.p2Record[0xc], charge = ps.p2Record[0xd];
            memcpy(ps.p2Record, rec, 0x114);
            ps.p2Record[4] = hp < rec[5] ? hp : rec[5];
            ps.p2Record[6] = mp < rec[7] ? mp : rec[7];
            ps.p2Record[0xc] = chargeLeft;
            ps.p2Record[0xd] = charge;
            if (!ps.p2Record[6] && !charge) ps.p2Record[6] = rec[7];   // 0 MP always recharges: never leave it stuck
            ps.p2Root[0x103a] = Global<uint8_t>(kSaveRoot + 0x103a);       // Drive gauge maximum
            Log("Sora P2 sincronizado con P1: nivel %u -> %u, HP %u/%u, PM %u/%u (recarga %u/%u), arma %04x", oldLevel, rec[0xf],
                ps.p2Record[4], rec[5], ps.p2Record[6], rec[7], chargeLeft, charge, *reinterpret_cast<uint16_t*>(rec));
        }
    }
    // Knocked out when its last slot was written back: like the party members, player 2 is back on its feet in
    // the next zone (record +4 HP, +5 max HP).
    if (ps.p2Record[4] == 0) ps.p2Record[4] = ps.p2Record[5];
    slot[0x94] = kh2::PtrToHandle(ps.p2Record);   // +0x250
    slot[0x9b] = kh2::PtrToHandle(ps.p2Root);     // +0x26c
}

static bool IsP2Slot(const uint8_t* slot) {
    Persistent& ps = Persist();
    return ps.p2SaveReady && kh2::HandleToPtr(*reinterpret_cast<const uint32_t*>(slot + 0x26c)) ==
                                 reinterpret_cast<uintptr_t>(ps.p2Root);
}

// SlotWriteBack (0x1403c2120) also copies the slot's +8 into a per-zone global (0x142a23960, reset on zone load
// by 0x1403c0840, read back into new slots): player 1's. Player 2's write-backs leave it alone.
using SlotWriteBackFn = void (*)(uint8_t* slot);
static SlotWriteBackFn o_SlotWriteBack;
static void h_SlotWriteBack(uint8_t* slot) {
    if (!slot || !IsP2Slot(slot)) { o_SlotWriteBack(slot); return; }
    uint32_t saved = Global<uint32_t>(0x142a23960);
    o_SlotWriteBack(slot);
    Global<uint32_t>(0x142a23960) = saved;
}

// ObjPreload (0x1403e0460(id, priority, x)) of Goofy's party slot (0x237) in coop mode resolves to the second
// Sora, so the slot's real member would never be loaded — and events, or player 2 leaving, spawn it by other
// paths. Both are preloaded: the member (resolved with coop mode off) and the second Sora.
static const uint32_t kPlayerId = 0x236, kPartySlot1Id = 0x237;   // the area's placeholders: player 1, party slot 1
static const uint32_t kNoCompanion = 0x20000000;   // in an object id: "without its .a.<language>"
// A scene's own name for party slot 1: ObjPreload turns it into 0x237 without the companion archive, but only inside the game,
// after our hook has seen the id (crash 2027-01-02 00:29, Hollow Bastion, player 2 in Wisdom Form).
static const uint32_t kSceneSlot1Id = 0x319;
using ObjPreloadFn = void (*)(uint32_t id, uint32_t priority, int x);
static ObjPreloadFn o_ObjPreload;

// E-Dustries: room for Sora's files. The packer (0x14039d590) keeps a fixed room for priorities 2300..2399 (Sora and the
// Keyblades; size at 0x1429fb430), so a Keyblade of another size doesn't move what is packed behind it: party members,
// NPCs, enemies, all alive and holding plain pointers. Player 2's outfit (model, companion archive and its own Keyblade)
// overflows that room, and then a Keyblade swap moved an NPC's files under it (edustries.31, dump of 2026-12-23 03:21).
// The outfit's share (1.2 MB with the largest Keyblade) is added on a zone load, before anything of the zone is alive.
static const uintptr_t kSoraRoom = 0x1429fb430;
static const uint32_t kOutfitRoom = 0x150000;

// With a moves file of player 2's own (looks.cpp) that one is in there as well.
static uint32_t OutfitRoom() {
    char moves[96];
    if (!looks::OwnMoves(GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(P2LookId(BaseId())), moves)) return kOutfitRoom;
    int64_t size = GameFn<int64_t (*)(const char*)>(0x1403a09b0)(moves);
    return kOutfitRoom + (uint32_t)((size + 0x7fff) & ~0x7fffll);
}

static const uint32_t kSecondKeyblade = 0xA0000;    // largest: 60 + 170 KB, its form's animations 122 + 102 KB
static void SetSoraRoom(bool outfit) {
    Persistent& ps = Persist();
    uint32_t now = Global<uint32_t>(kSoraRoom);
    if (!now) return;   // the game has not set it yet
    if (now != ps.soraRoomSet) ps.soraRoom = now;   // the game's own value
    const uint32_t outfitRoom = outfit ? OutfitRoom() : 0;
    uint32_t want = ps.soraRoom + outfitRoom;
    // Without the outfit's room player 2 can still join in this area and take a form: a Keyblade swap then loads player 2's too,
    // and it ended up on the form's files behind it. Room for that one, and only if it fits along with the form's.
    uint32_t own = forms::ZoneRoom(outfit ? outfitRoom : kSecondKeyblade, g_coopMode);
    if (own && !outfit) own += kSecondKeyblade;
    want += own;
    ps.soraRoomSet = want;
    if (want == now) return;
    Global<uint32_t>(kSoraRoom) = want;
    Log("sitio para los archivos de Sora: %u KB -> %u KB", now >> 10, want >> 10);
}

// Bytes asked for in that room so far (file entries: +0x48 priority, +0x50 size, next handle at +0x70).
static uint32_t SoraRoomUse() {
    uint64_t sum = 0;
    int n = 0;
    for (uintptr_t e = Global<uintptr_t>(0x1429f33c8); e && n < 4000; e = kh2::HandleToPtr(Field<uint32_t>(e, 0x70)), n++)
        if (Field<int32_t>(e, 0x48) >= 2300 && Field<int32_t>(e, 0x48) < 2400) sum += (Field<uint64_t>(e, 0x50) + 0x7f) & ~0x7full;
    return (uint32_t)sum;
}

// A zone load with player 2 already in a Drive form: that form's files go into the same room (only player 1's have a place
// of their own) and it overflows, so a Keyblade swap in that zone would move files in use again. The room gets what they
// take, plus some for a larger Keyblade.
static void GrowSoraRoom(uint32_t bytes) {
    if (!bytes || !Global<uint32_t>(kSoraRoom)) return;
    bytes = (bytes + 0x40000 + 0x7fff) & ~0x7fffu;
    Global<uint32_t>(kSoraRoom) += bytes;
    Persist().soraRoomSet = Global<uint32_t>(kSoraRoom);
    Log("P2 entra en forma %d: sitio para los archivos de Sora +%u KB", Persist().p2Form, bytes >> 10);
}

// An area loaded without player 2 (not joined yet, just left, or playing Riku in the area before) had no outfit for them: joining
// there made a second plain Sora until the next door. Nothing can be loaded in the middle of an area, so an outfit that is set up
// comes along with every area that has a place for player 2, unless the area is known to be short of file memory.
static bool OutfitForLater() {
    uint32_t baseId = BaseId();
    return !g_coopMode && g_cfg.secondSora && P2LookId(baseId) != baseId && (g_forceSlot || o_PartySlotObjId(kGoofySlot)) && !friendctl::RikuFight() &&
           forms::Fits(OutfitRoom());
}

// Player 2's normal outfit, when the zone is loaded with player 2 in a form, or without player 2.
static void LoadBaseOutfit(uint32_t priority, bool later = false) {
    if (!Persist().p2Form && !later) return;
    uint32_t baseId = BaseId(), lookId = P2LookId(baseId);
    if (lookId == baseId) return;
    GameFn<void (*)(uint32_t, uint32_t, int, int)>(0x1403e0660)(lookId, priority, 5, -1);
    if (later) Log("p2_look: aspecto %x pedido por si P2 se une aqui", lookId);
    else Log("p2_look: P2 en forma %d, aspecto base %x pedido para revertir", Persist().p2Form, lookId);
}

// A Drive form stays on from area to area, but not into another world: the game reverts player 1 on the way. Player 2 kept it, and
// stood in the Pride Lands as a human (seen 2026-12-26). The new Sora and its gauge are built from this byte.
static int g_formWorld = -1;   // where player 2 was last seen playing
static void WatchFormWorld() { if (kh2::Player()) g_formWorld = Global<uint8_t>(0x140717008); }
static void EndFormInNewWorld() {
    int world = Global<uint8_t>(0x140717008);
    if (!Persist().p2Form || g_formWorld < 0 || world == g_formWorld) return;
    Log("P2: otro mundo (%d -> %d), la forma %d termina", g_formWorld, world, Persist().p2Form);
    Persist().p2Form = 0;
}

static bool g_aloneLoaded;            // player 2's files were asked for in this load, without a party slot ...
static uint8_t g_aloneArea[10];       // ... for this area (world, room, door, its three programs): a scene without a player can come before the next one
static void h_ObjPreload(uint32_t id, uint32_t priority, int x) {
    if (!kh2::Player()) EndFormInNewWorld();
    if (kh2::Player()) g_aloneLoaded = false;
    const uint32_t what = id & 0xfffffff;
    const bool slot1 = what == kPartySlot1Id || what == kSceneSlot1Id;
    const bool noCompanion = (id & kNoCompanion) || what == kSceneSlot1Id;
    if ((what == kPlayerId || slot1) && !g_forceSlot && !o_PartySlotObjId(kGoofySlot) &&
        !kh2::IsLiveSora(kh2::Player()) && AlwaysHere()) {
        // An area without a party: nobody asks for player 2's files, so they come along with player 1's. Once per load: an area names
        // player 1 in several lists, and the room for the files is counted from the first time.
        o_ObjPreload(id, priority, x);
        const void* area = &Global<uint8_t>(0x140717008);
        if ((id & 0xfffffff) != kPlayerId || g_aloneLoaded && !memcmp(g_aloneArea, area, sizeof(g_aloneArea))) return;
        g_aloneLoaded = true;
        memcpy(g_aloneArea, area, sizeof(g_aloneArea));
        g_forceSlot = true;
        h_ObjPreload(kPartySlot1Id, priority, x);
        g_forceSlot = false;
        return;
    }
    bool later = false;
    if (slot1 && !kh2::IsLiveSora(kh2::Player())) {
        later = OutfitForLater();
        SetSoraRoom(later || g_coopMode && P2LookId(BaseId()) != BaseId());
    }
    if (slot1 && g_coopMode && !g_forceSlot) {
        g_coopMode = false;
        o_ObjPreload(id, priority, x);
        g_coopMode = true;
    }
    bool outer = g_inObjPreload;
    g_inObjPreload = true;
    // The normal outfit has to be asked for before a form with a room of its own: its Keyblade would otherwise be loaded
    // into that room as well, the normal Sora would use that copy after the revert, and the next form's files land on it.
    const bool zoneSora = slot1 && g_coopMode && !kh2::IsLiveSora(kh2::Player());
    const bool early = zoneSora && forms::OwnRoom();
    if (early) LoadBaseOutfit(priority);
    bool ownRoom = zoneSora && forms::ZoneForm();
    bool zoneForm = !ownRoom && zoneSora && Persist().p2Form;
    uint32_t use = zoneForm ? SoraRoomUse() : 0;
    if (!ownRoom) o_ObjPreload(id, priority, x);
    // A scene can ask for its actors without their companion archive (<model>.a.<language>): bit 29 of the id, tested in ObjLoad
    // 0x1403e0660 and in the constructor 0x1403e6120, or id 0x319 (kSceneSlot1Id). Player 2 is always made whole, also in an area that only a scene asked for
    // (Space Paranoids, crash 2026-12-31 00:14: the model was there, its archive was not), so the rest is asked for as well.
    if (!ownRoom && zoneSora && noCompanion) {
        o_ObjPreload(kPartySlot1Id, priority, x);
        Log("p2_look: escena sin archivo companero, pedido entero para P2");
    }
    if (zoneForm) GrowSoraRoom(SoraRoomUse() - use);
    g_inObjPreload = outer;
    // E-Dustries: a zone load with player 2 in a Drive form also needs the base outfit, for the revert (same call as
    // the party slot's own branch: ObjLoad 0x1403e0660(id, priority, 5, -1)).
    if (zoneSora && !early) LoadBaseOutfit(priority);
    if (later) LoadBaseOutfit(priority, true);
    if (slot1 && g_coopMode && !kh2::IsLiveSora(kh2::Player())) forms::ZoneRequested();
}

// Status slot pool: 80 x 0x278 at 0x142a17290. Slot fields: +0x250 handle of the character's save data,
// +0x260 character id, +0x264 refcount, +0x268 owner handle.
// Outside the constructor, StatusSlotFor(charId) returns the first slot in pool order with that character id,
// which with two Soras can be player 2's. Player 2's own code (its object update) gets player 2's slot;
// everything else gets player 1's (player 2's slot is hidden from the lookup). E.g. a Drive spends the gauge
// and binds the new form Sora to the slot found here.

static bool g_inP2FormCtor = false;   // constructing player 2's form Sora (Drive / Revert)
static bool g_inP2Weapon;      // a Keyblade of player 2 is being built on its own (swap, form room): its files, not player 1's
bool P2Scope() { return g_inP2FormCtor || g_inP2Ctor || g_inP2Weapon || InP2Update(); }
bool IsP2Object(uintptr_t o) { return g_inP2Ctor || (o && o == g_p2Sora && o != kh2::Player()); }
uint32_t P2FormId(int form) {
    uint32_t id = GameFn<uint32_t (*)(int)>(0x140405190)(form) & 0xFFFF, look = P2LookId(id);
    auto entry = GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0);
    return look != id && entry(look) ? look : entry(id) ? id : 0;
}
static uint32_t* g_formP1;            // player 1's status slot while that runs (the constructor sets g_Player to itself early)

static uint32_t* StatusSlotForImpl(int charId);
static uint32_t* h_StatusSlotFor(int charId) {
    uint32_t* r = StatusSlotForImpl(charId);
    // E-Dustries heal probe: potions don't heal player 2. Log each new caller chain (with both HPs) that
    // looks Sora up while player 2 exists, so the potion's caller shows up at the time it's used.
    if (g_cfg.healProbe == 1 && charId == 1 && P2Sora()) {
        static uintptr_t seen[96]; static int n;
        if (n < 96) {
            void* frames[6];
            USHORT c = RtlCaptureStackBackTrace(1, 6, frames, nullptr);
            uintptr_t st[3] = {};
            for (USHORT i = 0, j = 0; i < c && j < 3; i++) {
                uintptr_t f = (uintptr_t)frames[i];
                if (f >= g_base && f < g_base + 0x2c00000) st[j++] = f;
            }
            uintptr_t key = st[0] ^ (st[1] << 1) ^ (st[2] << 2) ^ (InP2Update() ? 1 : 0);
            bool known = false;
            for (int i = 0; i < n; i++) known |= seen[i] == key;
            if (!known) {
                seen[n++] = key;
                uintptr_t p1 = kh2::Player(), p2 = P2Sora();
                uint32_t* s1 = p1 ? Field<uint32_t*>(p1, kh2::obj::Status) : nullptr;
                uint32_t* s2 = Field<uint32_t*>(p2, kh2::obj::Status);
                Log("curacion? StatusSlotFor(1) -> %s%s <- %llx <- %llx <- %llx (HP P1 %u/%u, P2 %u/%u)",
                    r == s1 ? "ficha P1" : r == s2 ? "ficha P2" : "otra", InP2Update() ? " [update P2]" : "",
                    Rel(st[0]), Rel(st[1]), Rel(st[2]), s1 ? s1[0] : 0, s1 ? s1[1] : 0, s2 ? s2[0] : 0, s2 ? s2[1] : 0);
            }
        }
    }
#ifdef KH2COOP_DEBUG
    if (charId == 1 && P2Sora()) {
        void* frames[8];
        USHORT c = RtlCaptureStackBackTrace(1, 8, frames, nullptr);
        uintptr_t st[3] = {};
        for (USHORT i = 0, j = 0; i < c && j < 3; i++) {
            uintptr_t f = (uintptr_t)frames[i];
            if (f >= g_base && f < g_base + 0x2c00000) st[j++] = f;
        }
        static uintptr_t seen[64]; static int n;
        uintptr_t key = st[0] ^ (st[1] << 1) ^ (uintptr_t)r;
        bool known = false;
        for (int i = 0; i < n; i++) known |= seen[i] == key;
        if (!known && n < 64) {
            seen[n++] = key;
            Log("StatusSlotFor(1) -> %llx [%s%s] <- %llx <- %llx <- %llx", Rel((uintptr_t)r), InP2Update() ? "update P2" : "",
                g_inP2FormCtor ? "ctor forma P2" : "", Rel(st[0]), Rel(st[1]), Rel(st[2]));
        }
    }
#endif
    return r;
}

// The game's lookup also keeps the slot's reference count, so it always runs; the other player's slot is
// hidden from it (relabelled to a non-character id for the call).
static uint32_t* LookupHiding(uint32_t* hidden, int charId) {
    if (!hidden || (int)hidden[0x98] != charId) return o_StatusSlotFor(charId);
    hidden[0x98] = 0xff;
    uint32_t* r = o_StatusSlotFor(charId);
    hidden[0x98] = charId;
    return r;
}

// E-Dustries: item heals (Potion etc.). Items heal one character through ItemHealOne 0x1403c4b80(item data,
// character id, ...) -> StatusSlotFor(character); the shared item request (ItemApply 0x1403f6d00, rec+0x14 =
// target) doesn't record who used it, and with two Soras "Sora" meant player 1, so player 2's Potion healed
// player 1 (2026-12-15). Samurai's call: a heal for Sora heals both Soras.
static bool g_itemForP2 = false;
// E-Dustries downed state (see h_SoraDeath): the downed player-2 Sora, when it went down, and a revive request.
static uintptr_t g_downP2;
static ULONGLONG g_downAt;
static bool g_reviveReq;
static uintptr_t g_safeP2;   // player 2's Sora that has just got up (see kSafeMs)
using ItemHealOneFn = uint64_t (*)(uintptr_t item, int charId, int a, int b);
static ItemHealOneFn o_ItemHealOne;
static uint64_t h_ItemHealOne(uintptr_t item, int charId, int a, int b) {
    uint64_t r = o_ItemHealOne(item, charId, a, b);
    if (charId == 1 && g_downP2 && g_downP2 == P2Sora() && !g_itemForP2) {
        g_reviveReq = true;   // player 1's heal gets the downed player 2 back up (ReviveFrame)
        Log("objeto de P1: levanta al Sora P2 derribado");
        return r;
    }
    if (charId == 1 && P2Sora() && !g_itemForP2) {
        static int n = 0;
        uintptr_t p2 = P2Sora();
        uint32_t* s2 = Field<uint32_t*>(p2, kh2::obj::Status);
        uint32_t before = s2 ? s2[0] : 0;
        g_itemForP2 = true;
        o_ItemHealOne(item, charId, a, b);
        g_itemForP2 = false;
        if (n++ < 20) Log("objeto: tambien para Sora P2 (HP %u -> %u)", before, s2 ? s2[0] : 0);
    }
    return r;
}

static uint32_t* StatusSlotForImpl(int charId) {
    if (g_itemForP2 && charId == 1) {   // E-Dustries: player 2's item heals player 2
        return LookupHiding(P1Status(), charId);
    }
    if (g_inP2FormCtor)   // the new form Sora takes player 2's slot (its drive / form gauges live there)
        return LookupHiding(g_formP1, charId);
    if (!g_inP2Ctor) {
        uintptr_t p2 = (kh2::IsLiveSora(g_p2Sora) && g_p2Sora != kh2::Player()) ? g_p2Sora : 0;
        if (!p2) return o_StatusSlotFor(charId);
        if (InP2Update()) {
            return LookupHiding(P1Status(), charId);
        }
        return LookupHiding(Field<uint32_t*>(p2, kh2::obj::Status), charId);
    }
    uint32_t* slot = o_StatusSlotFor(15);   // id 15: valid range, unused -> forces a fresh slot
    if (slot && slot[0x98] == 15) {
        slot[0x98] = charId;
        BindP2SaveData(slot, charId);
        Log("ficha de batalla propia para Sora P2: %llx", Rel((uintptr_t)slot));
    }
    return slot;
}

// Player 2's spawn data, kept from its last destroyed Sora (a form Sora is not spawned from an entry).
static uintptr_t g_p2SpawnGroup, g_p2SpawnEntry;

// Form change task 0x14040d000 builds the new form Sora here; the current form-change context
// (0x142ae9fa8) holds the Sora being replaced in its first field.
static const uintptr_t kFormCtorReturn = 0x14040d2b1;
static const uintptr_t kFormContext = 0x142ae9fa8;

// E-Dustries: player 2's outfit in a Drive form. The form change task (0x14040d000) waits for pending loads, drops the
// old form files (priority 5000; nothing alive uses them, because the game's own lock, bit 0 of 0x142a10508, allows one
// form or summon at a time, whoever's it is), loads the new form here and then
// builds the Sora from the object entry in its context (+0xc). Loading the outfit's form and putting its id in the
// context is all it takes: ObjLoad 0x1403e0660 also brings the entry's animations and both Keyblades.
using FormLoadFn = void (*)(int form);
static FormLoadFn o_FormLoad;
static void h_FormLoad(int form) {
    uintptr_t ctx = Global<uintptr_t>(kFormContext);
    if (ctx && g_p2Sora && Field<uintptr_t>(ctx, 0) == g_p2Sora && form > 0 && form < 7) {
        uint32_t soraId = Field<uint32_t>(ctx, 0xc), lookId = P2LookId(soraId);
        if (lookId != soraId && !GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(lookId)) lookId = soraId;
        if (forms::LoadForm(lookId)) {   // both_forms: into player 2's own room
            Field<uint32_t>(ctx, 0xc) = lookId;
            return;
        }
        if (lookId != soraId) {
            Field<uint32_t>(ctx, 0xc) = lookId;
            GameFn<void (*)(uint32_t, uint32_t, int, int)>(0x1403e0660)(lookId, 5000, 4, 7);
            Log("p2_look: forma %d con el modelo %x (en vez de %x)", form, lookId, soraId);
            return;
        }
    }
    o_FormLoad(form);
}

// E-Dustries: the right-hand Keyblade of a form Sora is always looked up at priority 2301 (0x1403d7c70: the base Sora's
// weapon, which the game knows is loaded), not at the form's own 5001. When player 2 joins in the middle of a zone the
// base outfit is not loaded, so its Keyblade only comes with the form, at 5001; the lookup found nothing and the game
// crashed (edustries.23, dump of 2026-12-22 17:32). While player 2's form Sora is built, a file missing at 2301 is
// taken at whatever priority it has.
using ResAcquireFn = uintptr_t (*)(const char* name, int priority);
static ResAcquireFn o_ResAcquire;
static uintptr_t h_ResAcquire(const char* name, int priority) {
    uintptr_t address;
    if ((g_inP2FormCtor || g_inP2Ctor || g_inP2Weapon) && priority > 2300 && priority < 5100 && name) {     // nothing at that priority = a crash
        auto find = GameFn<uintptr_t (*)(const char*, int)>(0x14039e1e0);
        if (!find(name, priority)) {
            uintptr_t e = find(name, -1);
            Log("p2_look: %s no esta en %d, %s (%d)", name, priority, e ? "se usa el de la forma" : "NO ESTA CARGADO", e ? Field<int32_t>(e, 0x48) : 0);
            if (e) priority = -1;
        }
    }
    if (forms::Acquire(name, priority, P2Scope(), address)) return address;
    return o_ResAcquire(name, priority);
}

// E-Dustries: changing the Keyblade in the menu. WeaponSwap 0x1403d59c0(wait, character id, hand, item) takes away the
// old Keyblade object, frees EVERY file at its priority, loads the new one, re-packs and builds the new object. It
// only knows player 1: player 2's Keyblade was left alive on freed files. So player 2's is taken away first, its new one
// is loaded together with player 1's (before the re-pack) and it is built again at the end, the way a new Sora gets
// his (WeaponCreate 0x1403d7c70). Weapon object: +8 object entry handle, +0xc0c priority; a Sora holds them at +0xd60.
using WeaponSwapFn = void (*)(void* wait, int charId, int hand, int item);
using WeaponLoadFn = void (*)(int kind, int hand, uint32_t objId, int priority, int x);
static WeaponSwapFn o_WeaponSwap;
static WeaponLoadFn o_WeaponLoad;
static struct { bool active, load; uint32_t id[2]; int kind; } g_swap;   // object ids to load for player 2, per hand

static uintptr_t& WeaponOf(uintptr_t sora, int hand) { return Field<uintptr_t>(sora, 0xd60 + hand * 8); }
static uint32_t ObjIdOf(uintptr_t obj) {
    uintptr_t entry = kh2::HandleToPtr(Field<uint32_t>(obj, 8));
    return entry ? Field<uint32_t>(entry, 0) & 0xFFFF : 0;
}

static void h_WeaponLoad(int kind, int hand, uint32_t objId, int priority, int x) {
    o_WeaponLoad(kind, hand, objId, priority, x);
    if (!g_swap.active || !g_swap.load) return;
    for (int h = 0; h < 2; h++)
        if (g_swap.id[h] && g_swap.id[h] != (objId & 0xFFFF)) o_WeaponLoad(g_swap.kind, h, g_swap.id[h], priority, x);
}

// The swap waits for files over several frames with the old Keyblade's files gone: nobody joins or leaves meanwhile.
static int g_swapDepth;
static void WeaponSwapImpl(void* wait, int charId, int hand, int item);
static void h_WeaponSwap(void* wait, int charId, int hand, int item) {
    g_swapDepth++;
    WeaponSwapImpl(wait, charId, hand, item);
    if (g_swapDepth > 0) g_swapDepth--;
}

static void BuildP2Weapon(uintptr_t p2, uint32_t id, int hand) {
    g_inP2Weapon = true;
    GameFn<void (*)(uintptr_t, uint32_t, int)>(0x1403d7c70)(p2, id, hand);
    g_inP2Weapon = false;
}

static void WeaponSwapImpl(void* wait, int charId, int hand, int item) {
    uintptr_t p1 = kh2::Player(), p2 = P2Sora();
    uintptr_t entry = p2 ? kh2::HandleToPtr(Field<uint32_t>(p2, 8)) : 0;
    if (!p2 && charId == 1 && hand == 0 && kh2::IsLiveSora(p1) && !g_swap.active && P2LookId(BaseId()) != BaseId() && ObjModelResident(P2LookId(BaseId()))) {
        // Player 2 is out, but their outfit is here for when they join: it needs the new Keyblade too (an outfit can have another
        // model of it than player 1's Sora, and is not used without).
        g_swap = {};
        g_swap.kind = Field<uint16_t>(GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(P2LookId(BaseId())), 0x4e);
        g_swap.id[0] = GameFn<uint32_t (*)(int, int)>(0x1403ef8b0)(g_swap.kind, item) & 0xFFFF;
        g_swap.active = g_swap.load = true;
        o_WeaponSwap(wait, charId, hand, item);
        g_swap.active = false;
        return;
    }
    if (charId != 1 || hand < 0 || hand > 1 || !entry || !kh2::IsLiveSora(p1) || g_swap.active) {
        o_WeaponSwap(wait, charId, hand, item);
        return;
    }
    uintptr_t old1 = WeaponOf(p1, hand);
    int priority = old1 ? Field<int32_t>(old1, 0xc0c) : 2301 + hand;
    g_swap = {};
    g_swap.kind = Field<uint16_t>(entry, 0x4e);
    if (Field<int32_t>(p2, 0xde0) > 0 && forms::OwnRoom()) {      // without a room of its own the form's animations are at 2301 too and go now
        // In a form the game loads the Keyblade as for the normal look (0x1403d5ab6). With the form's kind, its animations came
        // along at player 1's priority, player 1's next form used them, and they went with the next swap.
        uintptr_t base = GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(P2LookId(BaseId()));
        if (base) g_swap.kind = Field<uint16_t>(base, 0x4e);
    }
    // An area loaded without player 2 has no room for a second Keyblade, unless there is a form room: then player 1's model.
    g_swap.load = forms::OwnRoom() || P2LookId(BaseId()) == BaseId() || ObjModelResident(P2LookId(BaseId()));   // the body: its Keyblade is the new one already
    bool hidden[2] = {};
    for (int h = 0; h < 2; h++) {
        uintptr_t w = WeaponOf(p2, h);
        // A form's left Keyblade of the same model as the right one has files of its own, but the game reuses the model it built
        // from the first copy (+0x7e0, +0x80): it stands on the files that go now.
        if (!w || Field<int32_t>(w, 0xc0c) != priority && forms::PrioAt(Field<uintptr_t>(w, 0x7e0)) != priority
               && forms::PrioAt(Field<uintptr_t>(w, 0x80)) != priority) continue;   // its files stay
        // The right hand holds the Keyblade just picked, in the outfit's version; another hand keeps its own.
        uint32_t id = h == 0 && hand == 0 ? GameFn<uint32_t (*)(int, int)>(0x1403ef8b0)(g_swap.kind, item) & 0xFFFF : 0;
        g_swap.id[h] = id ? id : ObjIdOf(w);
        hidden[h] = GameFn<bool (*)(uintptr_t)>(0x1403ba840)(w);
        GameFn<void (*)(uintptr_t)>(0x1403eff20)(w);
        WeaponOf(p2, h) = 0;
    }
    Log("cambio de Llave Espada: objeto %x, prioridad %d; P2 recibe %x / %x", item, priority, g_swap.id[0], g_swap.id[1]);
    g_swap.active = true;
    o_WeaponSwap(wait, charId, hand, item);   // may wait for the files, a few frames
    g_swap.active = false;
    if (P2Sora() != p2) { Log("cambio de Llave Espada: P2 ya no esta"); return; }
    for (int h = 0; h < 2; h++) {
        if (!g_swap.id[h] || WeaponOf(p2, h)) continue;
        uint32_t id = g_swap.id[h];
        if (!ObjModelResident(id)) {   // not in memory: the one player 1 has just been given
            uintptr_t w1 = WeaponOf(p1, hand);
            Log("cambio de Llave Espada: %x no esta en memoria, P2 usa la de P1", id);
            id = w1 ? ObjIdOf(w1) : 0;
            if (!id) continue;
        }
        BuildP2Weapon(p2, id, h);
        uintptr_t w = WeaponOf(p2, h);
        uintptr_t type = w ? kh2::HandleToPtr(Field<uint32_t>(w, 0)) : 0;
        // As the game does for player 1: a Keyblade that was out is shown again (type vtable +0x88).
        if (type && !hidden[h]) reinterpret_cast<void (*)(uintptr_t, uintptr_t)>(Field<uintptr_t>(Field<uintptr_t>(type, 0), 0x88))(type, w);
    }
    Log("cambio de Llave Espada: P2 lista");
}

// E-Dustries: Zexion's book. Its page is a flat picture on the book's own model (object 0x97e, B_EX410), one per Sora
// form plus Donald and Goofy. The book's script takes the captured character's party part (trap_obj_part) and, for a
// Sora, player 1's form (trap_player_get_form reads g_Player+0xde0), then starts texture animation 65..73. So a
// captured player 2 was shown in player 1's form. Here the page follows player 2's own form. p2_book_page: a fixed
// original page, or (74+) the first of seven pages a mod added behind the originals, one per form. No original page is
// free in co-op: player 2 stands in Donald's or Goofy's place depending on the area. A page the book doesn't have is
// ignored by the engine (range check in 0x1401c06b0).
using TrapFn = void (*)(uintptr_t args);
static TrapFn o_TrapObjPart, o_TrapTexAnim;
static uintptr_t g_lastPartObj;

static uintptr_t TrapObj(uintptr_t args) {
    uintptr_t ref = kh2::HandleToPtr(Field<uint32_t>(args, 0));
    return ref ? kh2::HandleToPtr(Field<uint32_t>(ref, 4)) : 0;
}
static void h_TrapObjPart(uintptr_t args) {
    g_lastPartObj = TrapObj(args);
    o_TrapObjPart(args);
}
static void h_TrapTexAnim(uintptr_t args) {
    int page = Field<int32_t>(args, 8);
    if (page >= 65 && page <= 73 && page != 66 && page != 67 && g_lastPartObj && g_lastPartObj == P2Sora()) {
        uintptr_t book = TrapObj(args), entry = book ? kh2::HandleToPtr(Field<uint32_t>(book, 8)) : 0;
        if (entry && Field<uint32_t>(entry, 0) == 0x97e) {
            static const int kPages[7] = {65, 68, 69, 72, 70, 71, 73};   // base, Valor, Wisdom, Limit, Master, Final, Anti
            int form = Field<int32_t>(g_lastPartObj, 0xde0);
            bool known = form >= 0 && form < 7;
            int want = g_cfg.p2BookPage >= 74 && known ? g_cfg.p2BookPage + form
                     : g_cfg.p2BookPage >= 65 && g_cfg.p2BookPage <= 73 ? g_cfg.p2BookPage
                     : known ? kPages[form] : page;
            Log("libro: P2 atrapado (forma %d), pagina %d en vez de %d", form, want, page);
            Field<int32_t>(args, 8) = want;
        }
    }
    o_TrapTexAnim(args);
}

// ---- Safety check before player 2's form files are loaded. The form room is used again and again in one area, and three crashes
// (2026-12-23 22:00, 22:53 and in the test kit) were something still alive on the files of the form before. What is known to
// happen is put right here; anything else is logged, and player 2 doesn't get the form.
#define KH2COOP_ROOM_CHECK
static int g_roomLeft;      // times something was found that should not be there, put right or not (for the tests)
static uint32_t WordIn(uintptr_t o, size_t size, uintptr_t lo, uintptr_t hi) {
    for (size_t i = 0x20; i < size; i += 8) { uintptr_t v = Field<uintptr_t>(o, i); if (v >= lo && v < hi) return (uint32_t)i; }
    return 0;
}

bool ClearFormRoom(const char* when) {
    uintptr_t lo, hi, p2 = P2Sora();
    if (!p2 || !forms::RoomRange(lo, hi)) return true;
    uintptr_t at = 0;
    if (uintptr_t piece = hud::PieceIn(lo, hi, at)) {      // the gauge follows player 2 on every frame, so this is not expected
        g_roomLeft++;
        Log("sitio de formas (%s): AVISO, pieza 2D %llx +%x usaba un archivo de la forma anterior", when, Rel(piece), (uint32_t)at);
        hud::Rebind();
    }
    // Two Keyblades of one model share what was built from the first copy, so the normal one can stand on a form's file.
    for (int h = 0; h < 2; h++) {
        uintptr_t w = WeaponOf(p2, h);
        uint32_t off = w ? WordIn(w, 0xc10, lo, hi) : 0;
        if (!off) continue;
        if (WordIn(w + 0x900, 0x40, lo, hi)) g_roomLeft++;      // its own files are a form's: not that case, and not expected
        uint32_t id = ObjIdOf(w);
        bool hidden = GameFn<bool (*)(uintptr_t)>(0x1403ba840)(w);
        GameFn<void (*)(uintptr_t)>(0x1403eff20)(w);
        WeaponOf(p2, h) = 0;
        if (Field<int32_t>(p2, 0xde0) == 0 && OutfitResident(Field<uint32_t>(kh2::HandleToPtr(Field<uint32_t>(p2, 8)), 0) & 0xffff)) {
            BuildP2Weapon(p2, id, h);
            w = WeaponOf(p2, h);
            uintptr_t type = w ? kh2::HandleToPtr(Field<uint32_t>(w, 0)) : 0;
            if (type && !hidden) reinterpret_cast<void (*)(uintptr_t, uintptr_t)>(Field<uintptr_t>(Field<uintptr_t>(type, 0), 0x88))(type, w);
            if (w && WordIn(w, 0xc10, lo, hi)) { GameFn<void (*)(uintptr_t)>(0x1403eff20)(w); WeaponOf(p2, h) = 0; }   // still: none at all
        }
        if (!WeaponOf(p2, h)) g_roomLeft++;
        Log("sitio de formas (%s): Llave Espada %d de P2 (%x) usaba +%x de la forma anterior, %s", when, h, id, off, WeaponOf(p2, h) ? "hecha de nuevo" : "quitada");
    }
    int left = 0, n = 0;
    auto say = [&](const char* what, uintptr_t o, uint32_t off, uintptr_t v) {
        if (left++ < 6) Log("sitio de formas (%s): AVISO, %s %llx +%x todavia usa %llx (prioridad %d, accion P2 %d)", when, what, Rel(o), off, Rel(v), forms::PrioAt(v), Field<int32_t>(p2, 0x180));
    };
    for (uintptr_t o = Global<uintptr_t>(kh2::ObjectListHead); o && n < 1000; o = kh2::HandleToPtr(Field<uint32_t>(o, 0xa90)), n++) {
        if (Field<uint32_t>(o, 0x120) & 0x10080000) continue;       // on its way out
        if (uint32_t off = WordIn(o, o == p2 ? 0xe00 : 0xac0, lo, hi)) say("objeto", o, off, Field<uintptr_t>(o, off));
    }
    if (uintptr_t piece = hud::PieceIn(lo, hi, at)) say("pieza 2D", piece, (uint32_t)at, Field<uintptr_t>(piece, at));
    if (left) { g_roomLeft++; Log("sitio de formas (%s): %d cosas vivas, P2 sin forma por ahora", when, left); }
    return !left;
}

static void* P2FormCtor(void* self, void* objentry, int form, uint64_t p4, void* pos, uint32_t yaw) {
    P2FormScope formScope;
    uintptr_t player = kh2::Player(), sora = Global<uintptr_t>(kh2::SoraPtr);
    g_formP1 = P1Status();
    g_inP2FormCtor = true;
    // E-Dustries: reverting to the base form puts player 2's outfit back on, if its model is still resident
    // (a form change frees unreferenced models; otherwise player 2 reverts in the normal look until the next zone).
    if (objentry && (Field<uint32_t>((uintptr_t)objentry, 0) & 0xffff) == BaseId()) {
        uint32_t lookId = P2LookId(BaseId());
        if (lookId != BaseId() && OutfitResident(lookId)) {
            uintptr_t e = GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(lookId);
            if (e) objentry = (void*)e;
        }
    }
    void* r = o_SoraCtor(self, objentry, form, p4, pos, yaw);
    g_inP2FormCtor = false;
    Global<uintptr_t>(kh2::PlayerPtr) = player;
    Global<uintptr_t>(kh2::SoraPtr) = sora;
    RepairP1Pointers(player, (uintptr_t)self);
    uintptr_t p2 = (uintptr_t)self;
    Field<uintptr_t>(p2, 0x9e8) = g_p2SpawnGroup;   // so leaving can turn it back into Goofy
    Field<uintptr_t>(p2, 0x9f0) = g_p2SpawnEntry;
    g_p2Sora = p2;
    cmdmenu::BindP2(p2);
    forms::FormBuilt(p2, form);
    Log("Sora P2 en forma %d: %llx", form, Rel(p2));
    return r;
}

static void* h_SoraCtor(void* self, void* objentry, int form, uint64_t p4, void* pos, uint32_t yaw) {
    uintptr_t formCtx = Global<uintptr_t>(kFormContext);
    if ((uintptr_t)_ReturnAddress() == VA(kFormCtorReturn) && formCtx && g_p2Sora &&
        Field<uintptr_t>(formCtx, 0) == g_p2Sora)
        return P2FormCtor(self, objentry, form, p4, pos, yaw);
    uintptr_t player = kh2::Player();
    uintptr_t sora = Global<uintptr_t>(kh2::SoraPtr);
    // P2 only if a different, live Sora already exists (the real P1 is built first on area load)
    // A form change always rebuilds the Sora it replaces, never a joining player 2 (E-Dustries).
    if (!g_pendingP2 || !kh2::IsLiveSora(sora) || sora == (uintptr_t)self || (uintptr_t)_ReturnAddress() == VA(kFormCtorReturn))
        return o_SoraCtor(self, objentry, form, p4, pos, yaw);
    g_pendingP2 = false;
    g_withoutSlot = g_forceSlot;
    g_inP2Ctor = true;
    void* r;
    {
        P2FormScope formScope;
        r = o_SoraCtor(self, objentry, form, p4, pos, yaw);
    }
    g_inP2Ctor = false;
    g_p2Sora = (uintptr_t)self;
    g_downP2 = 0;   // a new Sora can get the address of one that was down (E-Dustries)
    g_safeP2 = 0;
    g_reviveReq = false;
    g_repairP1 = sora;
    g_repairFrames = 120;   // some globals are bound right after construction
    RepairP1Pointers(sora, (uintptr_t)self);
    cmdmenu::BindP2((uintptr_t)self);   // its own command menu instead of P1's
    Log("Sora P2 creado en %llx (P1 %llx)", Rel(g_p2Sora), Rel(player));
    return r;
}

// Per-object update. The P2 Sora runs with pad 0 and pad 1 swapped, so all its pad reads (its own command
// menu included) see player 2, and with camera 2 as the current camera, so its movement and targeting are
// relative to player 2's view. (Its command menu switches to P2's HUD context by itself, see cmdmenu.cpp.)
static bool g_inP2Update = false;
bool InP2Update() { return g_inP2Update; }
static uintptr_t g_updating;
uintptr_t Updating() { return g_updating; }

static void ObjUpdateImpl(intptr_t o);
static void h_ObjUpdate(intptr_t o) {
    uintptr_t prev = g_updating;
    g_updating = (uintptr_t)o;
    ObjUpdateImpl(o);
    g_updating = prev;
}

static void ObjUpdateImpl(intptr_t o) {
    uintptr_t p2 = P2Sora();
    if (p2 && (uintptr_t)o == p2) {
        g_inP2Update = true;
        P2FormScope formScope;
        input::SwapPads();
        split::BeginP2View();
        o_ObjUpdate(o);
        split::EndP2View();
        input::SwapPads();
        g_inP2Update = false;
        return;
    }
    bool p1 = (uintptr_t)o == kh2::Player();
    if (p1) cmdmenu::SetInP1Update(true);
    o_ObjUpdate(o);
    if (p1) cmdmenu::SetInP1Update(false);
}

// SORA's destroy (type vtable +0x38 = 0x140404bb0) assumes it is the player: it clears g_Sora and, when
// g_Player is set, 0x1403a8f30 tears down the player (g_Player, camera target, player control, the single
// player command menu). For player 2's Sora: its own menu is unbound, its +0xdf8 effect killed (as
// 0x1403a8f30 does) and the generic object destroy (0x1403d6770) runs; nothing of player 1's is touched.
using SoraDestroyFn = void (*)(uintptr_t type, uintptr_t obj);
static SoraDestroyFn o_SoraDestroy;
static void h_SoraDestroy(uintptr_t type, uintptr_t obj) {
    if (!obj || obj != g_p2Sora) { o_SoraDestroy(type, obj); return; }
    g_p2SpawnGroup = Field<uintptr_t>(obj, 0x9e8);
    g_p2SpawnEntry = Field<uintptr_t>(obj, 0x9f0);
    cmdmenu::UnbindP2(obj);
    if (uintptr_t fx = Field<uintptr_t>(obj, 0xdf8)) {
        GameFn<void (*)(uintptr_t)>(0x1402be8a0)(fx);
        Field<uintptr_t>(obj, 0xdf8) = 0;
    }
    GameFn<void (*)(uintptr_t)>(0x1403d6770)(obj);
}

// The SORA constructor binds every Sora it builds as the player (PlayerBind 0x1403aa850: camera target,
// player-control pointer, the single command menu + HUD slot 0). Not for player 2's Soras: their own menu
// is bound by cmdmenu::BindP2.
using PlayerBindFn = void (*)(uintptr_t obj);
static PlayerBindFn o_PlayerBind;
static void h_PlayerBind(uintptr_t obj) {
    if (g_inP2Ctor || g_inP2FormCtor) return;
    o_PlayerBind(obj);
}

// Reaction commands offered by a motion (2026-12-23, "Soar" stuck on player 1's screen). Motions carry timed events; number
// 0x14 (0x14040d9b4) offers a reaction command, e.g. "Soar" while Sora floats in a whirlwind. The game always gives it to
// g_Player: player 2's own motion filled player 1's menu every frame (+0x9d4), marked player 1 (+0x18c, +0x638) and left
// player 2 without the command. So for player 2's motions that one event sees player 2 as the player. Events of anything
// else (enemies, objects) still go to player 1.
using MotionEventFn = void (*)(const uint8_t* event, uintptr_t ctx);
// The second Sora, with a command menu of its own (+0xdd0): without one it would still write into player 1's.
static bool HasOwnMenu(uintptr_t o) {
    uintptr_t p1 = kh2::Player();
    return o && o == P2Sora() && p1 && Field<uintptr_t>(o, 0xdd0) && Field<uintptr_t>(o, 0xdd0) != Field<uintptr_t>(p1, 0xdd0);
}
static MotionEventFn o_MotionEvent;
static void h_MotionEvent(const uint8_t* event, uintptr_t ctx) {
    if (event[4] != 0x14 || !HasOwnMenu(Field<uintptr_t>(ctx, 0x10))) { o_MotionEvent(event, ctx); return; }
    uintptr_t& player = Global<uintptr_t>(kh2::PlayerPtr);
    uintptr_t p1 = std::exchange(player, Field<uintptr_t>(ctx, 0x10));
    o_MotionEvent(event, ctx);
    player = p1;
    static bool said;
    if (!std::exchange(said, true)) Log("reaccion: orden %x ofrecida al propio jugador 2 (movimiento)", *(const uint16_t*)(event + 6));
}

// The same from a script: function 0x140430010 (menu slot, command, object, n) puts a command into g_Player's menu. Enemies
// and objects use it, and so does Limit Form's own script (in P_EX100_KH1F.mdlx) for the repeated presses of Sonic Rave and
// Strike Raid ("Rave", "Finish", "Raid", "Judgment"). Player 2's own move offers them to player 2.
// The team Limits (limit_goofy, limit_donald, limit_trinity ...) offer every press this way, for whoever did not start it too: during
// player 2's Goofy Limit Triangle was on player 1's menu (2026-12-27). Their programs all have names that begin with "limit_".
static bool InP2sTeamLimit() {
    uintptr_t limit = Global<uintptr_t>(0x142a24cc0), bdx = Global<uintptr_t>(0x142a250b0), p2 = P2Sora();   // the running Limit, the running program
    if (!limit || !bdx || !HasOwnMenu(p2) || kh2::HandleToPtr(Field<uint32_t>(limit, 0xc)) != p2) return false;
    uintptr_t name = Field<uintptr_t>(bdx, 0);
    return name && !strncmp(reinterpret_cast<const char*>(name), "limit_", 6);
}
using ScriptOfferFn = void (*)(uintptr_t args);
static ScriptOfferFn o_ScriptOffer;
static bool OfferIsP2s(uintptr_t args) {
    uintptr_t p2 = P2Sora();
    if (!HasOwnMenu(p2)) return false;
    if (InP2Update() || InP2sTeamLimit()) return true;
    uintptr_t from = kh2::HandleToPtr(Field<uint32_t>(args, 0x10));
    if (from && kh2::HandleToPtr(Field<uint32_t>(from, 4)) == p2) return true;
    // Limit Form's commands (group 0x2c3) while the running Limit is player 2's, whatever object the prompt points at.
    uintptr_t limit = Global<uintptr_t>(0x142a24cc0), cmd = GameFn<uintptr_t (*)(int)>(0x1403b68b0)(Field<int32_t>(args, 8));
    return limit && cmd && Field<uint16_t>(cmd, 2) == 0x2c3 && kh2::HandleToPtr(Field<uint32_t>(limit, 0xc)) == p2;
}
static void h_ScriptOffer(uintptr_t args) {
    if (!OfferIsP2s(args)) { o_ScriptOffer(args); return; }
    static bool said;
    if (!std::exchange(said, true)) Log("reaccion: orden %x ofrecida al propio jugador 2 (programa)", Field<uint32_t>(args, 8));
    uintptr_t& player = Global<uintptr_t>(kh2::PlayerPtr);
    uintptr_t p1 = std::exchange(player, P2Sora());
    o_ScriptOffer(args);
    player = p1;
}

// Enemies' own programs ask for "the player" (script call 0x14042b230) and compare who they hit with him (0x14042b5d0). Both only knew
// player 1: Cerberus' bite on player 2 never became the grab with Evade, Jump and Dog Paddle (2026-12-27). So for an enemy the
// second Sora is "the player" as well, and after a hit it means the one it hit: g_with keeps that per enemy, for a few seconds or as
// long as it holds that player (player +0x2b0 = who holds him while +0x18c bit 14 is set).
struct With { uintptr_t enemy; int until; };
static With g_with[8];
static uintptr_t HeldBy(uintptr_t o) { return o && Field<uint32_t>(o, 0x18c) >> 14 & 1 ? Field<uintptr_t>(o, 0x2b0) : 0; }
static uintptr_t ScriptOwner() {   // whose program is running
    uintptr_t bdx = Global<uintptr_t>(0x142a25048);
    return bdx ? Field<uintptr_t>(bdx, 0x60) : 0;
}
static bool MeansP2(uintptr_t enemy) {
    if (HeldBy(P2Sora()) == enemy) return true;
    if (HeldBy(kh2::Player()) == enemy) return false;
    for (const With& w : g_with) if (w.enemy == enemy) return w.until > g_frame;
    return false;
}
static void SetWith(uintptr_t enemy, bool p2) {
    With* free = &g_with[0];
    for (With& w : g_with) { if (w.enemy == enemy) { free = &w; break; } if (w.until < free->until) free = &w; }
    *free = { enemy, p2 ? g_frame + 8 * 60 : 0 };
}
static bool AsksAboutPlayers(uintptr_t owner) {
    uintptr_t p2 = P2Sora();
    return owner && HasOwnMenu(p2) && owner != p2 && owner != kh2::Player() && !kh2::IsType(owner, kh2::FriendType);
}
using ScriptCallFn = void (*)(uint32_t* args);
static ScriptCallFn o_ScriptPlayer, o_ScriptSame;
static void h_ScriptPlayer(uint32_t* out) {
    uintptr_t owner = ScriptOwner();
    if (!InP2sTeamLimit() && (!AsksAboutPlayers(owner) || !MeansP2(owner))) { o_ScriptPlayer(out); return; }
    out[0] = kh2::PtrToHandle(reinterpret_cast<const void*>(P2Sora()));
    out[1] = 0x52444140;   // "@ADR"
}
static uintptr_t CharacterOf(uint32_t ref) {
    uintptr_t r = kh2::HandleToPtr(ref);
    return r ? kh2::HandleToPtr(Field<uint32_t>(r, 4)) : 0;
}
static void h_ScriptSame(uint32_t* args) {   // 0 = the same character
    uintptr_t owner = ScriptOwner(), p1 = kh2::Player(), p2 = P2Sora();
    if (AsksAboutPlayers(owner) && !InP2sTeamLimit()) {
        uintptr_t a = CharacterOf(args[0]), b = CharacterOf(args[2]);
        if ((a == p1 && b == p2) || (a == p2 && b == p1)) {
            bool was = MeansP2(owner);
            SetWith(owner, !was);   // one of the two is "the player" as this enemy knows him, so the other one is who it asks about
            static int lines;
            if (lines++ < 60) Log("enemigo %llx: \"el jugador\" es ahora el jugador %d", Rel(owner), was ? 1 : 2);
            args[0] = 0;
            args[1] = 0x544e4940;   // "@INT"
            return;
        }
    }
    o_ScriptSame(args);
}

// Attacks turn and glide to the player's lock-on target: two motion events (0x1403d4aa0, 0x1403d4b10: object, amount) take it from
// g_Player's lock-on block (+0xdc8) whoever is attacking, so player 2 went for what player 1 was locked on to. The same steps
// with player 2's own block. Everyone else as before.
using AimFn = bool (*)(uintptr_t obj, float amount);
static AimFn o_AimTurn, o_AimGlide;
template <AimFn* O, uintptr_t kStep> static bool h_Aim(uintptr_t obj, float amount) {
    if (!HasOwnMenu(obj)) return (*O)(obj, amount);
    uintptr_t lock = Field<uintptr_t>(obj, 0xdc8);
    if (!GameFn<char (*)(uintptr_t)>(0x1403ba720)(obj) || !lock) return false;
    GameFn<void (*)(uintptr_t)>(0x1403dccd0)(lock);
    return GameFn<bool (*)(uintptr_t, float, uintptr_t)>(kStep)(obj, amount, lock + 4);
}

// Script call "where is this character" (0x14042b7b0; argument: the address of {word, character handle}, result: the address of a position).
// Goofy's shield throw (limit_goofy2) asks it about the shield on every follow-up press, also after the shield is gone and its memory
// was given back: the handle is then rubbish and the game crashed (2026-12-26, player 2's Duo Raid). Then: whoever does the Limit.
using WhereIsFn = void (*)(uint32_t*);
static WhereIsFn o_WhereIs;
static bool IsCharacter(uintptr_t o) {   // every character keeps its own handle at +4
    return o >= 0x10000 && Readable((void*)o, 0x10) && kh2::HandleToPtr(Field<uint32_t>(o, 4)) == o;
}
static void h_WhereIs(uint32_t* arg) {
    uintptr_t who = kh2::HandleToPtr(arg[0]);
    if (who && Readable((void*)who, 8) && IsCharacter(kh2::HandleToPtr(Field<uint32_t>(who, 4)))) { o_WhereIs(arg); return; }
    auto handle = GameFn<uint32_t (*)(uintptr_t)>(0x1404ad240);
    uintptr_t limit = Global<uintptr_t>(0x142a24cc0);
    bool owner = limit && IsCharacter(kh2::HandleToPtr(Field<uint32_t>(limit, 0xc)));
    static int logged;
    if (logged++ < 20) Log("guion: pregunta por un personaje que ya no existe (%x); se usa %s", arg[0], owner ? "quien hace el limite" : "la ultima posicion");
    if (owner) { arg[0] = handle(limit + 8); o_WhereIs(arg); return; }
    arg[0] = handle(VA(0x140756b48)); arg[1] = 0x52444140;   // "@ADR"
}

// "Can a Limit be used now" (0x1403e75d0) asks whether g_Player is alive and not recharging MP. For player 2's menu that is player 2.
using LimitReadyFn = bool (*)();
static LimitReadyFn o_LimitReady;
static bool h_LimitReady() {
    uintptr_t p2 = P2Sora();
    if (!cmdmenu::InP2Code() || !HasOwnMenu(p2)) return o_LimitReady();
    uintptr_t& player = Global<uintptr_t>(kh2::PlayerPtr);
    uintptr_t p1 = std::exchange(player, p2);
    bool ready = o_LimitReady();
    player = p1;
    return ready;
}

// Diagnostics (2026-12-23): Sonic Rave and Ars Arcanum's repeated presses don't get through for player 2, Ragnarok's do.
// Logs each step of player 2's Limit Form attacks (motions 211 to 247): the prompt on both menus (+0xb42), the command the
// menu gave out (+8), the marks the follow-ups are checked against (+0x638, +0x18c) and whether a Limit runs.
static void LimitLog() {
    static int lines;
    static uint32_t last[5];
    uintptr_t p2 = P2Sora();
    if (lines >= 400 || !HasOwnMenu(p2) || Field<int32_t>(p2, 0xde0) != 3) return;
    int motion = Field<int32_t>(p2, 0x180);
    if (motion < 211 || motion > 247) { last[0] = 0; return; }
    uintptr_t m1 = Field<uintptr_t>(kh2::Player(), 0xdd0), m2 = Field<uintptr_t>(p2, 0xdd0);
    uint32_t now[5] = { (uint32_t)motion, Field<uint16_t>(m2, 0xb42), Field<uint16_t>(m1, 0xb42), Field<uint16_t>(m2, 8), Field<uint32_t>(p2, 0x638) };
    if (!memcmp(now, last, sizeof(now))) return;
    memcpy(last, now, sizeof(now));
    lines++;
    Log("limite P2: movimiento %u, aviso P2 %x, aviso P1 %x, orden %x, marca %x (%x), limite activo %d", now[0], now[1], now[2], now[3],
        now[4], Field<uint32_t>(p2, 0x18c), Global<uintptr_t>(0x142a24cc0) != 0);
}

// Player 2's forms take no party members: Donald and Goofy are player 1's. DriveRequirement 0x1404005e0
// (cmd; 0 = available, 1 = member unable, 2 = member missing) and AbsorbParty 0x140400b20(form) run from the
// commanding Sora's update.
// Player 1's forms: the requirement is that the members a form takes are in the party (Valor: Goofy, charId 3;
// Wisdom: Donald, 2; Limit: none; Master / Final / Anti: both). The second Sora stands in Goofy's party slot,
// so with it present the slot it fills counts as there; the members actually present are checked as the game
// does (alive 0x1403ba720, able 0x1403c38f0). Absorbing then takes whoever is really there, never player 2.
using DriveReqFn = int (*)(uintptr_t cmd);
using AbsorbFn = void (*)(int form);
static DriveReqFn o_DriveRequirement;
static AbsorbFn o_AbsorbParty;
static int SlotMemberCharId(int slot);
static bool MemberIsHere(int charId);
// Player 2 stands in for Donald: he belongs to this area's party and is the one missing (a zone load with Donald in slot 1).
static bool P2IsInForDonald() {
    bool belongs = SlotMemberCharId(1) == 2 || SlotMemberCharId(2) == 2;
    return belongs && !MemberIsHere(2) && MemberIsHere(3);
}
static int h_DriveRequirement(uintptr_t cmd) {
    bool drive = cmd && Field<uint16_t>(cmd, 2) == 4;
    if (drive && InP2Update()) return 0;
    int r = o_DriveRequirement(cmd);
    if (r != 2 || !drive || !P2Sora()) return r;
    int form = Field<int16_t>(cmd, 4);
    if (form == 3 || form < 1 || form > 6) return r;
    int result = 0, empty = 0;
    for (int i = 0; i < 2; i++) {
        uintptr_t m = GameFn<uintptr_t (*)(int)>(0x1403c3270)(i);
        bool alive = m && GameFn<char (*)(uintptr_t)>(0x1403ba720)(m);
        int id = alive ? GameFn<uint16_t (*)(uintptr_t)>(0x1403b5b20)(m) : 0;
        if (form == 1 || form == 2) {
            if (id != (form == 1 ? 3 : 2)) continue;   // not the member this form takes
        } else if (!id) {
            if (++empty > 1) return 2;                 // only one slot can be player 2's
            continue;                                  // the slot player 2 fills
        }
        if (!GameFn<char (*)(uintptr_t)>(0x1403c38f0)(m)) result = 1;
    }
    if (form == 2 && !P2IsInForDonald()) return r;   // Wisdom needs Donald himself, or player 2 in his place
    return result;
}
static void h_AbsorbParty(int form) {
    if (InP2Update()) return;
    o_AbsorbParty(form);
}

// ---------------------------------------------------------------- live swap Goofy <-> P2 Sora
// The same steps as the Drive-form change (0x14040d000): the object's own destroy (type vtable +0x38),
// a new object from the old one's spawn entry through its spawn group, then every engine reference moves
// old -> new. Objects keep their group at +0x9e8 and their entry at +0x9f0 (entry: id +0, position +4,
// rotation +0x10). SpawnFromEntryAt (0x1403fe650) is the area loader's spawn with an explicit position;
// the new object keeps pointing at the area's own entry, as any spawned object does.
static void DestroyObject(uintptr_t o) {
    uintptr_t type = kh2::HandleToPtr(Field<uint32_t>(o, 0));
    auto destroy = *reinterpret_cast<void (**)(uintptr_t, uintptr_t)>(Field<uintptr_t>(type, 0) + 0x38);
    destroy(type, o);
}

// A destroyed object stays in the object list for a while: +0x120 bit 28 = destroyed, waiting until its Keyblades and
// effects are done too, bit 19 = deleted, taken out of the list by the next sweep (0x1403bf300). The game's own "is it
// there" (0x1403ba720) tests both.
static bool OnItsWayOut(uintptr_t o) { return (Field<uint32_t>(o, 0x120) & 0x10080000) != 0; }

static void MoveReferences(uintptr_t from, uintptr_t to) {
    for (uintptr_t f : {0x1403bd2e0, 0x1403ab070, 0x1402c4480, 0x1403d06e0, 0x1403ac320, 0x1403e49b0, 0x14053dae0})
        GameFn<void (*)(uintptr_t, uintptr_t)>(f)(from, to);
    GameFn<void (*)()>(0x1401b7f70)();   // re-bind the party table (player, friends) and the friend brains
}

// Objects not spawned from an entry (e.g. a member brought back by RestoreParty when a form ends) get the
// party slot's member through the generic spawn the entry path uses (SpawnObject 0x1403df930(id, pos, yaw)),
// with the party slot's pseudo id (0x237 = slot 1, resolved by PartySlotObjId).
static uintptr_t SpawnPartySlotAt(const float* where, float yaw, uint32_t slotId) {
    float pos[4] = {where[0], where[1], where[2], 0};
    return GameFn<uintptr_t (*)(uint32_t, float*, float)>(0x1403df930)(slotId, pos, yaw);
}

// The replacement always comes through Goofy's party slot (pseudo id 0x237), which resolves to the second Sora
// or to the slot's member: some areas list the member under its own id, and respawning that entry would just
// bring the member back. The area's entry is used when it is the slot's (it keeps the object tied to it).
static uintptr_t SpawnLike(uintptr_t old, uint32_t slotId = kPartySlot1Id) {
    uintptr_t group = Field<uintptr_t>(old, 0x9e8);
    void* entry = Field<void*>(old, 0x9f0);
    if (!group || !entry || (*static_cast<uint32_t*>(entry) & 0xfffffff) != slotId)
        return SpawnPartySlotAt(kh2::Pos(old), Field<float>(old, kh2::obj::Yaw), slotId);
    float pos[4] = {kh2::Pos(old)[0], kh2::Pos(old)[1], kh2::Pos(old)[2], 0};   // where the old one stands
    return GameFn<uintptr_t (*)(void*, uintptr_t, float*)>(0x1403fe650)(entry, group, pos);
}

// Goofy -> second Sora. A friend's destroy does not clear its party-table entry (0x142a239b0[obj+0xdd0];
// the table is only reset on area load), so it is cleared here; the friend constructor takes the first
// free entry, so a returning Goofy gets the same one.
static void GoofyToSora(uintptr_t goofy) {
    int idx = Field<int32_t>(goofy, 0xdd0);
    g_coopMode = true;
    DestroyObject(goofy);
    if (idx >= 0 && idx < 2 && Global<uintptr_t>(0x142a239b0 + idx * 8) == goofy) Global<uintptr_t>(0x142a239b0 + idx * 8) = 0;
    uintptr_t sora = SpawnLike(goofy);
    if (!sora) { Log("cambio Goofy -> Sora: fallo al crear"); return; }
    MoveReferences(goofy, sora);
    Log("Goofy -> Sora P2 (%llx)", Rel(sora));
}

// Second Sora -> the member it stands in for (its destroy goes through h_SoraDestroy). If player 1 is in a form that takes the
// member of that slot (IsAbsorbedByForm 0x140400410(form, charId)), that member is not spawned now (the game
// refuses to): it is added to the form's absorbed list (0x142ae9788 / count 0x142ae9790, as AbsorbOne
// 0x140400990 does with 0x1403e31c0(charId)) and comes back when player 1 reverts (RestoreParty 0x140400440).
// Character id of the area's member for a party slot, or 0 if the area has none.
static int SlotMemberCharId(int slot) {
    uint32_t id = o_PartySlotObjId(slot);
    uintptr_t objentry = id ? GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(id) : 0;
    return objentry ? Field<uint16_t>(objentry, 0x4c) : 0;
}

static bool Player1FormTakes(int charId) {
    return charId && GameFn<bool (*)(int, int)>(0x140400410)(Global<uint8_t>(kCurrentForm), charId);
}

// Bringing the slot's member back needs its files. Every zone load brings them (h_ObjPreload loads the member next to
// player 2) and they stay, unused, in the party's own room (in every dump so far). E-Dustries: they used to be asked for
// here, every frame, and "asked for" counted as loaded: nothing reads a file until the next packing pass, so a member whose
// files had gone would have been built on a null model. Nothing is loaded in the middle of a zone any more: without its
// files the member stays away until the next zone.
static bool SlotMemberInMemory(int slot) {
    uint32_t id = o_PartySlotObjId(slot);
    uintptr_t objentry = id ? GameFn<uintptr_t (*)(uint32_t)>(0x1403dfeb0)(id) : 0;
    if (!objentry) return false;
    char name[96] = {};
    const char* model = GameFn<const char* (*)(uintptr_t, char*)>(0x1403e0b50)(objentry, name);
    return model && ResInMemory(model);
}

// E-Dustries: the party slot whose member is missing, 0 if none is. Not always slot 1: a zone load puts player 2 in slot 1's
// place, but a join in the middle of an area takes Goofy's, and in a save with Donald in slot 1 he is in slot 2. Leaving then
// brought back slot 1's member, who was still there: two Donalds and no Goofy (edustries.37, 2026-12-23 15:52).
static bool MemberIsHere(int charId) {
    int n = 0;
    for (uintptr_t o = Global<uintptr_t>(kh2::ObjectListHead); o && n < 4096; o = kh2::HandleToPtr(Field<uint32_t>(o, 0xa90)), n++)
        if (kh2::HandleToPtr(Field<uint32_t>(o, 0)) == VA(kh2::FriendType) && !OnItsWayOut(o) &&
            GameFn<uint16_t (*)(uintptr_t)>(0x1403b5b20)(o) == charId) return true;
    uint32_t member = GameFn<uint32_t (*)(int)>(0x1403e31c0)(charId);
    int waiting = Global<int32_t>(0x142ae9790);   // taken by player 1's form: comes back with the revert
    for (int i = 0; i < waiting && i < 2; i++)
        if (Global<uint32_t>(0x142ae9788 + i * 4) == member) return true;
    return false;
}

static int MissingSlot() {
    for (int slot = 1; slot <= 2; slot++) {
        int charId = SlotMemberCharId(slot);
        if (charId && !MemberIsHere(charId)) return slot;
    }
    return 0;
}

static bool AbsorbedByPlayer1Form(int slot) {
    int charId = SlotMemberCharId(slot);
    if (!Player1FormTakes(charId)) return false;
    int& count = Global<int32_t>(0x142ae9790);
    if (count < 2) {
        Global<uint32_t>(0x142ae9788 + count * 4) = GameFn<uint32_t (*)(int)>(0x1403e31c0)(charId);
        count++;
    }
    Log("Sora P2 -> compañero absorbido por la forma del jugador 1 (vuelve al revertir)");
    return true;
}

static void SoraToGoofy(uintptr_t sora) {
    g_coopMode = false;
    DestroyObject(sora);   // player 2's destroy path (h_SoraDestroy)
    g_p2Sora = 0;
    Persist().p2Form = 0;  // player 2 comes back in base form
    if (std::exchange(g_withoutSlot, false)) { Log("Sora P2 se va; no estaba en el lugar de nadie"); return; }
    int slot = MissingSlot();
    if (!slot) { Log("Sora P2 se va; no falta nadie del grupo"); return; }
    if (AbsorbedByPlayer1Form(slot)) return;
    if (!SlotMemberInMemory(slot)) { Log("Sora P2 se va; su companero vuelve en la proxima zona"); return; }
    int charId = SlotMemberCharId(slot);
    const char* name = charId == 2 ? "Donald" : charId == 3 ? "Goofy" : "companero";
    uintptr_t member = SpawnLike(sora, kPartySlot1Id + slot - 1);
    if (!member) { Log("cambio Sora P2 -> %s: fallo al crear", name); return; }
    MoveReferences(sora, member);
    Log("Sora P2 -> %s (%llx, hueco %d)", name, Rel(member), slot);
}

static volatile bool g_shuttingDown = false;
static volatile int g_shutdownFrame;   // E-Dustries: frame the unload started
static bool g_shuttingDownNow() { return g_shuttingDown; }

// E-Dustries: player 2 next to player 1 (p2_always, see h_PartySlotObjId). slotless = in nobody's place.
static uintptr_t SpawnBeside(const float* where, float yaw, bool slotless) {
    float pos[3] = {where[0] + 60.0f * cosf(yaw), where[1], where[2] - 60.0f * sinf(yaw)};   // a step to the side: on one spot the two push each other away
    g_forceSlot = slotless;
    uintptr_t o = SpawnPartySlotAt(pos, yaw, kPartySlot1Id);
    g_forceSlot = false;
    if (!o) g_pendingP2 = false;
    return o;
}

// Will this group of the area place party slot 1 itself? (group +8: its list, count at +4, entries of 0x40 bytes from +0x2c)
static bool GroupBringsSlot1(uintptr_t group) {
    uintptr_t list = group ? Field<uintptr_t>(group, 8) : 0;
    if (!list || !o_PartySlotObjId(kGoofySlot)) return false;
    for (int i = 0; i < Field<uint16_t>(list, 4); i++)
        if ((Field<uint32_t>(list, 0x2c + i * 0x40) & 0xfffffff) == kPartySlot1Id) return true;
    return false;
}

using SpawnFromEntryFn = uintptr_t (*)(uint32_t* entry, uintptr_t group);
static SpawnFromEntryFn o_SpawnFromEntry;
static uintptr_t h_SpawnFromEntry(uint32_t* entry, uintptr_t group) {
    const bool player = (*entry & 0xfffffff) == kPlayerId;
    uintptr_t o = o_SpawnFromEntry(entry, group);
    if (!player || !g_coopMode || !AlwaysHere() || !kh2::IsLiveSora(o) || o != kh2::Player()) return o;
    uintptr_t p2 = P2Sora();
    if (p2 && !OnItsWayOut(p2) || GroupBringsSlot1(group)) return o;
    const float* e = reinterpret_cast<const float*>(entry);
    float yaw = GameFn<float (*)(float)>(0x1403b6f20)(3.14159274f - e[5]);   // as the game turns an entry's rotation around
    p2 = SpawnBeside(e + 1, yaw, true);
    Log("zona %d/%d sin sitio para P2: %s", Global<uint8_t>(0x140717008), Global<uint8_t>(0x140717009), p2 ? "aparece con el jugador 1" : "no se ha podido crear");
    return o;
}

// Player 1 as the normal Sora of this world (not a carpet, a Light Cycle, the last ship ...).
static bool IsPlainSora(uintptr_t o) {
    return ObjIdOf(o) == (GameFn<uint32_t (*)(int)>(0x140405190)(Field<int32_t>(o, 0xde0)) & 0xffff);
}

// Joined in the middle of an area that has nobody whose place player 2 could take: player 2 appears next to player 1, once player 1
// has been standing around for a second and nothing is running. A partner waiting inside player 1's Drive form gives up its
// place as Goofy does: leaving brings it back the usual way.
static void JoinBesideP1() {
    static uintptr_t last;
    static int settled;
    uintptr_t p1 = kh2::Player();
    const int32_t* status = Field<const int32_t*>(p1, kh2::obj::Status);
    if (p1 != last || Global<uintptr_t>(0x142a11478)) { last = p1; settled = 0; }   // another Sora, or an event is running
    if (settled < 60) { settled++; return; }
    if (!AlwaysHere() || !IsPlainSora(p1) || !status || status[0] <= 0 || OnItsWayOut(p1) || !kh2::InIdleAction(p1)) return;
    settled = 0;   // not again on the next frame if it can't be
    int& waiting = Global<int32_t>(0x142ae9790);
    uint32_t* list = &Global<uint32_t>(0x142ae9788);
    bool slotless = true;
    if (waiting > 0) {
        uint32_t goofy = GameFn<uint32_t (*)(int)>(0x1403e31c0)(3);
        int i = waiting > 1 && list[1] == goofy ? 1 : 0;
        if (i == 0 && waiting > 1) list[0] = list[1];
        waiting--;
        slotless = false;
    }
    uintptr_t p2 = SpawnBeside(kh2::Pos(p1), Field<float>(p1, kh2::obj::Yaw), slotless);
    Log("P2 se une junto al jugador 1 (%s): %llx", slotless ? "sin hueco" : "en el lugar del absorbido", p2 ? Rel(p2) : 0);
}

static void FollowJoin() {
    bool want = input::Joined() && g_cfg.secondSora && !g_shuttingDown && !friendctl::RikuFight();
    uintptr_t sora = P2Sora();
    if (!kh2::Player()) {   // no area loaded: applies when one loads
        g_coopMode = want;
        g_swapDepth = 0;
        if (!want) Persist().p2Form = 0;   // gone during the load: its form too, or a later join would come in in it
        return;
    }
    // E-Dustries: no swap while player 1 is not a Sora (King Mickey has stepped in and the game has put the party away),
    // while a form change runs (it holds the Sora it replaces) or while a Keyblade is being changed.
    if (!g_shuttingDown && want != (sora != 0) &&
        (!kh2::IsLiveSora(kh2::Player()) || Global<uintptr_t>(kFormContext) || g_swapDepth)) return;
    // Like the Drive-form change, a swap waits until the character is standing idle: an object destroyed in
    // the middle of an action leaves that action's pending command / references behind.
    if (!want) {
        if (sora) {   // also a second Sora left over without player 2 (e.g. found after a core reload)
            // E-Dustries: during an unload, still wait up to ~3 s (180 frames) for an idle moment: destroying player 2
            // mid-Cure crashed the game on 2026-12-20.
            bool forced = g_shuttingDown && g_frame - g_shutdownFrame > 180;
            if ((!kh2::InIdleAction(sora) && !forced) || OnItsWayOut(sora)) return;
            // Knocked out in a Drive form: that is the game over, and it still counts as idle. Player 2 is gone after the retry.
            uint32_t* status = Field<uint32_t*>(sora, kh2::obj::Status);
            if (status && (int)status[0] <= 0 && !forced) return;
            SoraToGoofy(sora);
        } else {
            g_coopMode = false;
            Persist().p2Form = 0;
        }
        return;
    }
    if (sora) { g_coopMode = true; return; }
    friendctl::Refresh();
    uintptr_t goofy = friendctl::Goofy();
    if (goofy) {
        if (!g_coopMode && kh2::InIdleAction(goofy) && !OnItsWayOut(goofy)) GoofyToSora(goofy);
        return;
    }
    g_coopMode = true;   // spawns in Goofy's slot from now on (zone loads)
    // No member in Goofy's slot here: the area has no party (e.g. towns, Yen Sid's tower, cutscene areas) or the
    // member is absorbed by player 1's form. Without p2_always player 2's Sora appears where the game brings the party in.
    if (g_cfg.p2Always) JoinBesideP1();
}

// ---------------------------------------------------------------- frame
// A P2 Sora may already exist when this core is (re)loaded: find it in the pool.
static void FindP2Sora() {
    static int last = -1000;
    if (P2Sora()) return;
    g_p2Sora = 0;
    // E-Dustries: not while unloading. On 2026-12-20 a core swap turned player 2 back into Goofy, this search then
    // found the Sora just destroyed (still in the object list) and turned it into Goofy again -> stack overflow.
    if (g_shuttingDown) return;
    // E-Dustries: nor while King Mickey plays for player 1. Player 1's own Sora then waits outside g_Player, alive and idle:
    // with player 2 away this search took it for a leftover second Sora, and FollowJoin turned it into Goofy.
    if (!kh2::IsLiveSora(kh2::Player()) || Global<uintptr_t>(kFormContext)) return;
    if (g_frame - last < 60) return;
    last = g_frame;
    uintptr_t found[4];
    int n = kh2::FindPoolObjects(kh2::SoraType, found, 4, kh2::Player());
    for (int i = 0; i < n; i++) {
        if (!kh2::InObjectList(found[i]) || found[i] == Global<uintptr_t>(kh2::SoraPtr)) continue;
        // The Sora player 2 just left with: turned into Goofy a second time, there were three friends, and the third has no
        // place in the party table (crash 2026-12-23 15:23, leaving in Master Form).
        if (OnItsWayOut(found[i])) continue;
        g_p2Sora = found[i];
        Log("Sora P2 encontrado en %llx", Rel(g_p2Sora));
        cmdmenu::Adopt(g_p2Sora);
        break;
    }
}

// E-Dustries heal probe 2: player 2's Potion heals player 1. While player 2 exists, a hardware write
// watchpoint (DR0, game thread) sits on player 1's HP (status slot +0); every new writer chain is logged
// once with the HP change, so the item heal's code shows up. Off with heal_probe=0; cleared on unload.
static DWORD g_hpThread;
static volatile uintptr_t g_hpAddr;   // armed address (0 = off)
static volatile int32_t g_hpLast;
static PVOID g_hpVeh;

static LONG CALLBACK HpWatchHandler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = e->ContextRecord;
    if (!(c->Dr6 & 1) || !g_hpAddr) return EXCEPTION_CONTINUE_SEARCH;
    c->Dr6 = 0;
    int32_t now = *reinterpret_cast<int32_t*>(g_hpAddr), was = g_hpLast;
    g_hpLast = now;
    uintptr_t rip = (uintptr_t)c->Rip;
    void* frames[16];
    USHORT nf = RtlCaptureStackBackTrace(0, 16, frames, nullptr);
    uintptr_t st[4] = {};
    for (USHORT i = 0, j = 0; i < nf && j < 4; i++) {
        uintptr_t f = (uintptr_t)frames[i];
        if (f >= g_base && f < g_base + 0x2c00000 && f != rip) st[j++] = f;
    }
    static uintptr_t seen[48]; static int n;
    uintptr_t key = rip ^ (st[0] << 1) ^ (st[1] << 2);
    bool known = false;
    for (int i = 0; i < n; i++) known |= seen[i] == key;
    if (!known && n < 48) {
        seen[n++] = key;
        uintptr_t p2 = P2Sora();
        uint32_t* s2 = p2 ? Field<uint32_t*>(p2, kh2::obj::Status) : nullptr;
        static const char* kWhat[] = {"?", "HP P1", "HP P2", "Drive P1", "Drive P2"};
        Log("sonda: %s %08x -> %08x escrito desde %llx <- %llx <- %llx <- %llx <- %llx (HP P2 %u)%s", kWhat[(g_cfg.healProbe >= 1 && g_cfg.healProbe <= 4) ? g_cfg.healProbe : 0],
            was, now, Rel(rip), Rel(st[0]), Rel(st[1]), Rel(st[2]), Rel(st[3]), s2 ? s2[0] : 0, InP2Update() ? " [update P2]" : "");
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

static DWORD WINAPI HpArm(LPVOID p) {
    uintptr_t addr = (uintptr_t)p;
    HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, g_hpThread);
    if (!t) return 0;
    SuspendThread(t);
    CONTEXT c{};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    GetThreadContext(t, &c);
    c.Dr0 = addr;
    c.Dr7 = (c.Dr7 & ~0xF0003ull) | (addr ? (1 | (1ull << 16) | (3ull << 18)) : 0);   // DR0: write, 4 bytes
    SetThreadContext(t, &c);
    ResumeThread(t);
    CloseHandle(t);
    return 0;
}

static void HpSet(uintptr_t addr, bool wait) {
    if (addr == g_hpAddr) return;
    if (addr) g_hpLast = *reinterpret_cast<int32_t*>(addr);
    g_hpAddr = addr;
    HANDLE h = CreateThread(nullptr, 0, HpArm, (LPVOID)addr, 0, nullptr);
    if (!h) return;
    if (wait) WaitForSingleObject(h, 2000);
    CloseHandle(h);
    if (addr) Log("sonda: vigilando %d en %llx", g_cfg.healProbe, Rel(addr));
}

static void HpWatchFrame() {
    g_hpThread = GetCurrentThreadId();
    uintptr_t p1 = kh2::Player(), p2 = P2Sora();
    uintptr_t want = 0;
    // heal_probe: 1 = P1's HP, 2 = P2's HP, 3 = P1's Drive bytes (slot +0x1b0: tenths, bars, max, form level), 4 = P2's
    int hp = g_cfg.healProbe;
    if (hp && p1 && p2 && !g_shuttingDown) {
        uintptr_t s = Field<uintptr_t>((hp == 2 || hp == 4) ? p2 : p1, kh2::obj::Status);
        want = s ? s + (hp >= 3 ? 0x1b0 : 0) : 0;
    }
    if (want && !g_hpVeh) g_hpVeh = AddVectoredExceptionHandler(1, HpWatchHandler);
    HpSet(want, false);
}

// E-Dustries: player 2 goes down instead of dying (2026-12-20). At 0 HP the Sora death handler (0x140404d60,
// method form; twin 0x1404051e0 taking the Sora directly) runs the go-down (0x140405a00: lying motion 0x36,
// action 41 YS::ACTION_DEADSORA) and then starts the game over (0x1403aabe0(90 frames)). For player 2's Sora
// only the go-down runs, plus the game's downed flag (0x1403d2e80: obj+0x9b8 bit 2; while it is set the stat
// changer 0x1403d2eb0 ignores hits). After p2_revive_sec, or when player 1 uses a healing item, the game's own
// revive (0x1403c3c30: clears the flag, plays the get-up motion 0x37 when lying) brings player 2 back with half
// HP. Player 2 dying in a Drive form keeps the game's form death (and its game over): the down motion is Sora's.
static ULONGLONG g_watchUntil;
static bool P2GoDown(uintptr_t obj) {
    if (!g_cfg.p2Revive || !obj || obj != P2Sora()) return false;
    if (GameFn<bool (*)(uintptr_t)>(0x1403aa4f0)(obj)) {   // in a Drive form
        Log("Sora P2 cae en forma de Drive: muerte normal del juego");
        return false;
    }
    GameFn<void (*)(uintptr_t)>(0x140405a00)(obj);   // go down
    GameFn<void (*)(uintptr_t)>(0x1403d2e80)(obj);   // downed flag
    g_downP2 = obj;
    g_downAt = GetTickCount64();
    g_reviveReq = false;
    g_watchUntil = GetTickCount64() + 5000;
    Log("Sora P2 derribado (sin game over): se levanta en %d s o con un objeto de curacion de P1", g_cfg.p2ReviveSec);
    return true;
}
using SoraDeathFn = void (*)(uintptr_t self, uintptr_t obj);
static SoraDeathFn o_SoraDeath;
// The game's form death (0x14040cd80) sets the current form (save byte 0x1409acdd4) to 0. The killing hit lands outside
// player 2's update, where that byte is player 1's: player 2's own form stayed set (back in Valor after the next zone
// load, edustries.21-.24) and a form of player 1's was forgotten. Player 2's form death runs with player 2's form in place.
static bool P2DiesInForm(uintptr_t obj) { return obj && obj == P2Sora() && GameFn<bool (*)(uintptr_t)>(0x1403aa4f0)(obj); }
static void h_SoraDeath(uintptr_t self, uintptr_t obj) {
    if (P2GoDown(obj)) return;
    if (P2DiesInForm(obj)) { P2FormScope formScope; o_SoraDeath(self, obj); return; }
    o_SoraDeath(self, obj);
}
using SoraDeath2Fn = void (*)(uintptr_t obj);
static SoraDeath2Fn o_SoraDeath2;
static void h_SoraDeath2(uintptr_t obj) {
    if (P2GoDown(obj)) return;
    if (P2DiesInForm(obj)) { P2FormScope formScope; o_SoraDeath2(obj); return; }
    o_SoraDeath2(obj);
}

// E-Dustries: player 1 falls while player 2 is in a Drive form. The game-over task (0x1403fcec0, step +0x10; it also brings
// King Mickey) waits in step 4 until nobody is in a form (bit 0 of 0x142a10508), which can only be player 2 then, and the
// game keeps waiting until that gauge runs out. After 3 seconds player 2 reverts, by the game's own form change request
// (0x14040ce60(sora, 0)) and under the same conditions as when the gauge is empty (0x140404a40). The last of them, "the
// revert command is available" (0x1403a9ea0 with command 5), is dropped after 10 seconds: the game would wait forever.
using GameOverTickFn = bool (*)(uintptr_t state);
using FormRequestFn = void (*)(uintptr_t sora, int form);
static GameOverTickFn o_GameOverTick;
static bool h_GameOverTick(uintptr_t state) {
    static int waited;
    uintptr_t p2 = P2Sora();
    if (Field<int32_t>(state, 0x10) != 4 || !(Global<uint32_t>(0x142a10508) & 1) || !p2 || forms::OwnForm(p2)) {
        waited = 0;
    } else if (++waited % 180 == 0 && waited <= 900 && !Global<uintptr_t>(kFormContext) && Persist().p2Form &&
               GameFn<bool (*)(uintptr_t)>(0x1403aa4f0)(p2) && !(Field<uint32_t>(p2, 0x9b8) & 4) &&
               !Field<uintptr_t>(p2, 0xd48) && !(Field<uint32_t>(p2, 0x18c) >> 14 & 1) &&
               (waited > 600 || GameFn<bool (*)(uintptr_t, uintptr_t)>(0x1403a9ea0)(p2, GameFn<uintptr_t (*)(int)>(0x1403b68b0)(5)))) {
        Log("P1 ha caido y P2 sigue en forma %d: P2 revierte", Persist().p2Form);
        P2FormScope formScope;
        GameFn<FormRequestFn>(0x14040ce60)(p2, 0);
    }
    return o_GameOverTick(state);
}

// Getting up in the middle of an enemy's combo meant going down again at once (2026-12-22: healed by an HP orb or Cure
// in the same second player 2 fell). HP loss is ignored for a moment after getting up.
static const ULONGLONG kSafeMs = 3000;
static ULONGLONG g_safeUntil;

static void ReviveFrame() {
    if (!g_downP2) return;
    uintptr_t p2 = P2Sora();
    if (p2 != g_downP2) { g_downP2 = 0; g_reviveReq = false; return; }   // replaced (zone load): back with full HP
    bool timeUp = g_cfg.p2ReviveSec > 0 && GetTickCount64() - g_downAt >= (ULONGLONG)g_cfg.p2ReviveSec * 1000;
    if (!timeUp && !g_reviveReq) return;
    const char* why = g_reviveReq ? "objeto de P1" : "tiempo";
    g_downP2 = 0;
    g_reviveReq = false;
    uint32_t* s = Field<uint32_t*>(p2, kh2::obj::Status);
    if (!s) return;
    int half = (int)(s[1] + 1) / 2;
    // .13 used the game's revive (0x1403c3c30: get-up motion 0x37) + idle action: player 2 stayed in a T-pose,
    // unable to move. .14 tried three ways (2026-12-20 test, log 12-20-revive-variants.log): only this one gets
    // player 2 moving again (motion 6 -> 1 -> 2, idle action); the game's revive alone left action 41 + motion 0x36.
    using MotionFn = void (*)(uintptr_t motion, int id, float a, float b);
    Field<uint32_t>(p2, 0x9b8) &= ~4u;                                    // downed flag off
    GameFn<void (*)(uintptr_t, int)>(0x1403b4da0)(p2, 0);                 // action 41 -> idle
    GameFn<MotionFn>(0x1403c86a0)(p2 + 0x158, 0, 0.0f, 0.0f);            // motion 0 (stand) at once
    GameFn<int (*)(uint32_t*, int, int)>(0x1403c0860)(s, half, 0);        // HP + half, clamped
    g_safeP2 = p2;
    g_safeUntil = GetTickCount64() + kSafeMs;
    Log("Sora P2 se levanta (%s): HP %u/%u", why, s[0], s[1]);
    g_watchUntil = GetTickCount64() + 5000;
}

// Logs player 2's action / motion / flags while they change, for 5 s after going down or getting up.
static void DownWatchFrame() {
    uintptr_t p2 = P2Sora();
    if (!g_cfg.healProbe || !p2 || GetTickCount64() > g_watchUntil) return;   // diagnostics only
    static uint32_t la, lm, lf, ls;
    uint32_t a = Field<uint32_t>(p2, 0xc), m = Field<uint32_t>(p2, 0x180), f = Field<uint32_t>(p2, 0x9b8), st = Field<uint32_t>(p2, 0xde0);
    if (a == la && m == lm && f == lf && st == ls) return;
    la = a; lm = m; lf = f; ls = st;
    Log("sonda P2: accion %08x movimiento %x banderas %08x estado %x", a, m, f, st);
}

// E-Dustries shared heals (2026-12-20): Cure healed only player 1 (it heals the player and the party table,
// which player 2's Sora is not in). Every HP gain of one Sora through the stat changer
// (0x1403d2eb0(obj, amount, index, flag); method form 0x1403d2c50(self, obj, ...)) is given to the other Sora
// too. A downed player 2 is not healed directly (the changer's own revive branch leaves a T-pose): it gets up
// through ReviveFrame instead.
using StatChangeFn = int (*)(uintptr_t obj, int amount, int index, bool flag);
using StatChangeMFn = int (*)(uintptr_t self, uintptr_t obj, int amount, int index, bool flag);
static StatChangeFn o_StatChange;
static StatChangeMFn o_StatChangeM;
static bool g_mirroring;
static void MirrorHeal(uintptr_t obj, int amount, int index) {
    if (!g_cfg.shareHeals || g_mirroring || amount <= 0 || index != 0) return;
    uintptr_t p1 = kh2::Player(), p2 = P2Sora();
    if (!p1 || !p2 || (obj != p1 && obj != p2)) return;
    if (g_downP2 == p2) {
        if (obj == p1 && !g_reviveReq) { g_reviveReq = true; Log("curacion de P1 (%d): levanta al Sora P2 derribado", amount); }
        return;
    }
    uintptr_t other = obj == p1 ? p2 : p1;
    uint32_t* s = Field<uint32_t*>(other, kh2::obj::Status);
    uint32_t before = s ? s[0] : 0;
    g_mirroring = true;
    o_StatChange(other, amount, 0, false);
    g_mirroring = false;
    static int n = 0;
    if (n++ < 30 || magic::P2CureRecent()) Log("curacion compartida: %s +%d -> %s (HP %u -> %u)", obj == p1 ? "P1" : "P2", amount,
                      obj == p1 ? "P2" : "P1", before, s ? s[0] : 0);
}
// Player 2's HP loss (amount < 0, index 0): true if it is ignored because player 2 just got up. hp = the HP before.
static bool P2HitIgnored(uintptr_t obj, int amount, int index, int& hp) {
    hp = 0;
    if (amount >= 0 || index != 0 || !obj || obj != P2Sora()) return false;
    uint32_t* s = Field<uint32_t*>(obj, kh2::obj::Status);
    if (!s) return false;
    hp = (int)s[0];
    if (hp <= 0 || obj != g_safeP2 || GetTickCount64() >= g_safeUntil) return false;
    Log("Sora P2 recien levantado: golpe de %d ignorado (HP %d)", -amount, hp);
    return true;
}
static void LogP2Fall(int hp, int amount, int r) {
    if (hp > 0 && r == 0) Log("golpe mortal a Sora P2: %d con HP %d", -amount, hp);
}
static int h_StatChange(uintptr_t obj, int amount, int index, bool flag) {
    int hp;
    if (P2HitIgnored(obj, amount, index, hp)) return hp;
    int r = o_StatChange(obj, amount, index, flag);
    LogP2Fall(hp, amount, r);
    MirrorHeal(obj, amount, index);
    return r;
}
static int h_StatChangeM(uintptr_t self, uintptr_t obj, int amount, int index, bool flag) {
    int hp;
    if (P2HitIgnored(obj, amount, index, hp)) return hp;
    int r = o_StatChangeM(self, obj, amount, index, flag);
    LogP2Fall(hp, amount, r);
    MirrorHeal(obj, amount, index);
    return r;
}

void Frame() {
    if (kh2::Player()) g_aloneLoaded = false;
    WatchFormWorld();
    LimitLog();
    HpWatchFrame();
    FindP2Sora();
    ReviveFrame();
    DownWatchFrame();
    if (g_repairFrames > 0) { g_repairFrames--; RepairP1Pointers(g_repairP1, P2Sora()); }
    FollowJoin();
}

// Core unload (loader thread): player 2 leaves first, on the game thread, so nothing of player 2's (its
// command menu above all, which needs this core's context switching) runs once the hooks are gone.
void Shutdown() {
    g_shutdownFrame = g_frame;
    g_shuttingDown = true;
    for (int i = 0; i < 300 && P2Sora(); i++) Sleep(20);   // E-Dustries: up to 6 s (was 2 s), see FollowJoin
    HpSet(0, true);   // E-Dustries: clear the heal-probe watchpoint before this code goes away
    if (g_hpVeh) { RemoveVectoredExceptionHandler(g_hpVeh); g_hpVeh = nullptr; }
}

bool Install() {
    return Hook("PartySlotObjId", 0x1403c32e0, "40534883ec208bd9b9ffffffffe82efb", (void*)h_PartySlotObjId, (void**)&o_PartySlotObjId)
        && Hook("SoraCtor", 0x140405030, "48895c2408574883ec30f30f10442468", (void*)h_SoraCtor, (void**)&o_SoraCtor)
        && Hook("StatusSlotFor", 0x1403c04e0, "40574883ec208d41ff8bf983f80e0f87", (void*)h_StatusSlotFor, (void**)&o_StatusSlotFor)
        && Hook("SoraDestroy", 0x140404bb0, "488bca48c7056a4e6e0200000000e96d", (void*)h_SoraDestroy, (void**)&o_SoraDestroy)
        && Hook("PlayerBind", 0x1403aa850, "40534883ec208b15744f6602488bd985", (void*)h_PlayerBind, (void**)&o_PlayerBind)
        && Hook("DriveRequirement", 0x1404005e0, "40535741564883ec300fb741026683f8", (void*)h_DriveRequirement, (void**)&o_DriveRequirement)
        && Hook("MotionEvent", 0x14040d810, "4053574883ec58488b05dab934004833", (void*)h_MotionEvent, (void**)&o_MotionEvent)
        && Hook("ScriptPlayer", 0x14042b230, "40534883ec20488bd9e8428cf8ff488b", (void*)h_ScriptPlayer, (void**)&o_ScriptPlayer)
        && Hook("ScriptSame", 0x14042b5d0, "48895c2408574883ec20488bd98b09e8", (void*)h_ScriptSame, (void**)&o_ScriptSame)
        && Hook("ScriptOffer", 0x140430010, "40534883ec50488b05db9132004833c4", (void*)h_ScriptOffer, (void**)&o_ScriptOffer)
        && Hook("AimTurn", 0x1403d4aa0, "48895c2408574883ec30488b1d1fbb63", (void*)(AimFn)h_Aim<&o_AimTurn, 0x1403d3970>, (void**)&o_AimTurn)      // E-Dustries
        && Hook("AimGlide", 0x1403d4b10, "48895c2408574883ec30488b1dafba63", (void*)(AimFn)h_Aim<&o_AimGlide, 0x1403d3a90>, (void**)&o_AimGlide)   // E-Dustries
        && Hook("WhereIs", 0x14042b7b0, "40534883ec20488bd98b09e8b01a0800", (void*)h_WhereIs, (void**)&o_WhereIs)                               // E-Dustries
        && Hook("LimitReady", 0x1403e75d0, "40534883ec20488b1df38f6202488bcb", (void*)h_LimitReady, (void**)&o_LimitReady)                         // E-Dustries
        && CheckBytes(0x1403dccd0, "8339017511488b4138488b9050010000") && CheckBytes(0x1403d3970, "48895c2408574881ec80000000f30f10") && CheckBytes(0x1403d3a90, "488bc448895808574881ec90000000f3")
        && Hook("AbsorbParty", 0x140400b20, "48895c24084889742410574883ec300f", (void*)h_AbsorbParty, (void**)&o_AbsorbParty)
        && Hook("ResAcquire", 0x14039cc40, "40534883ec20e895150000488bd84885", (void*)h_ResAcquire, (void**)&o_ResAcquire)   // E-Dustries
        && CheckBytes(0x1403e0cc0, "48895c2408574883ec206683794e0048")    // E-Dustries: weapon object id
        && CheckBytes(0x1403d6770, "40554883ec208b8120010000488be9c1")    // generic object destroy
        && CheckBytes(0x1403e0b50, "48895c2408574883ec204885d2488d79")    // ObjModelName
        && CheckBytes(0x14039e1e0, "48895c2408574883ec208bda488bf945")    // ResFind
        && CheckBytes(0x1403df930, "48895c2410574883ec400f297424300f")    // SpawnObject
        && CheckBytes(0x1403e31c0, "83e901742183e901741683e901740b83")    // charId -> party member id
        && CheckBytes(0x140400410, "85c9742583f9077d2083e901741483e9")    // IsAbsorbedByForm
        && CheckBytes(0x1403dfeb0, "40534883ec208bc18bd125ffffff0f3d")    // objentry lookup
        && CheckBytes(0x1403c3270, "4863c1488d0d36076602488b04c1c3cc")    // friend in party slot i
        && CheckBytes(0x1403ba720, "40534883ec20488bd9e84254000084c0")    // object alive
        && CheckBytes(0x1403c38f0, "40534883ec20488bd9e85200000084c0")    // member able
        && CheckBytes(0x1402be8a0, "40534883ec2081490c01000100488bd9")    // effect kill
        && Hook("StatChange", 0x1403d2eb0, "48895c241048896c2418564883ec2048", (void*)h_StatChange, (void**)&o_StatChange)   // E-Dustries
        && Hook("StatChangeM", 0x1403d2c50, "48895c241048896c2418564883ec2048", (void*)h_StatChangeM, (void**)&o_StatChangeM)   // E-Dustries
        && Hook("SoraDeath", 0x140404d60, "40534883ec208b0594c66002488bdac1", (void*)h_SoraDeath, (void**)&o_SoraDeath)   // E-Dustries
        && Hook("SoraDeath2", 0x1404051e0, "40534883ec208b0514c26002488bd9c1", (void*)h_SoraDeath2, (void**)&o_SoraDeath2)   // E-Dustries
        && Hook("GameOverTick", 0x1403fcec0, "40534883ec3048634110488bd983f808", (void*)h_GameOverTick, (void**)&o_GameOverTick)   // E-Dustries
        && CheckBytes(0x1403a9ea0, "48895c2408574883ec20488bda488bf9")    // E-Dustries: command available
        && CheckBytes(0x14040ce60, "48895c2410574883ec208bfa488bd9e8")    // E-Dustries: form change request
        && CheckBytes(0x140405a00, "40534883ec20488bd9e8124bfdff84c0")    // E-Dustries: Sora go-down
        && CheckBytes(0x1403d2e80, "8389b8090000044881c14c060000e94d")    // E-Dustries: downed flag on
        && CheckBytes(0x1403c86a0, "48895c24084889742410574883ec400f")    // E-Dustries: play motion
        && CheckBytes(0x1403c0860, "4963c04c8d0440468b0c81428b448108")    // E-Dustries: stat add, clamped
        && CheckBytes(0x1403b4da0, "48895c2408574883ec20488bf98bda8b")    // E-Dustries: set action
        && CheckBytes(0x1403aa4f0, "40534883ec20488bd9e822b6000083f8")    // E-Dustries: in a Drive form
        && Hook("ItemHealOne", 0x1403c4b80, "48895c240848896c2410488974241848", (void*)h_ItemHealOne, (void**)&o_ItemHealOne)   // E-Dustries
        && Hook("SlotWriteBack", 0x1403c2120, "40534883ec20488bd98b8950020000e8", (void*)h_SlotWriteBack, (void**)&o_SlotWriteBack)
        && Hook("SpawnFromEntry", 0x1403fe590, "48895c24084889742410574883ec30f3", (void*)h_SpawnFromEntry, (void**)&o_SpawnFromEntry)   // E-Dustries
        && CheckBytes(0x1403b6f20, "4883ec380f57c90f297424200f28d00f")    // E-Dustries: angle into range
        && Hook("ObjPreload", 0x1403e0460, "48895c24104889742418574883ec208b", (void*)h_ObjPreload, (void**)&o_ObjPreload)
        && CheckBytes(0x1403e0660, "40535557415541574883ec30458be941")    // E-Dustries: ObjLoad
        && Hook("WeaponSwap", 0x1403d59c0, "44894c242048894c2408535657415441", (void*)h_WeaponSwap, (void**)&o_WeaponSwap)   // E-Dustries
        && Hook("WeaponLoad", 0x1403e0a20, "48895c240848896c2410488974241857", (void*)h_WeaponLoad, (void**)&o_WeaponLoad)   // E-Dustries
        && CheckBytes(0x1403d7c70, "48895c240848896c2410488974241857")    // E-Dustries: weapon create
        && CheckBytes(0x1403eff20, "40534883ec20488bd98b09e840d30b00")    // E-Dustries: weapon destroy
        && CheckBytes(0x1403ba840, "40534883ec20f7812401000080010000")    // E-Dustries: object hidden
        && CheckBytes(0x1403ef8b0, "40534883ec2085c9743f85d2743b4863")    // E-Dustries: weapon object id (kind, item)
        && CheckBytes(0x14039e270, "890dbad165028915bcd165028915b2d1")    // E-Dustries: file rooms (see SetSoraRoom)
        && Hook("FormLoad", 0x1403e0630, "4883ec28e8574b020041b9070000008b", (void*)h_FormLoad, (void**)&o_FormLoad)   // E-Dustries
        && Hook("TrapObjPart", 0x14042bae0, "40534883ec20488bd98b09e880170800", (void*)h_TrapObjPart, (void**)&o_TrapObjPart)   // E-Dustries
        && Hook("TrapTexAnim", 0x14042f820, "40534883ec208b59088b09e840da0700", (void*)h_TrapTexAnim, (void**)&o_TrapTexAnim)   // E-Dustries
        && Hook("ObjUpdate", 0x1403bfd30, "40534883ec30488bd90f297424208b49", (void*)h_ObjUpdate, (void**)&o_ObjUpdate)
        && CheckBytes(0x1403d6fc0, "48895c2410574883ec3081a124010000")    // ExecCommand, called directly
        && CheckBytes(0x1403fe650, "48895c24084889742410574883ec20f3")    // SpawnFromEntryAt
        && CheckBytes(0x1401b7f70, "48895c2408488974241048897c241841")    // party table re-bind
        && CheckBytes(0x1403bd2e0, "48895c240848896c2410488974241857");   // first reference mover
}

}  // namespace party
