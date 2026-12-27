// E-Dustries: both players in Drive forms at the same time. [coop] both_forms:
//   0 = off: nothing in this file is hooked, player 2's forms work as before (one form at a time, whoever's it is)
//   1 = measure: only watches the game's file memory and writes the least free space per area to kh2coop_memory.txt
//   2 = measure and load: also keeps the files of player 2's Valor form loaded, without using them
//   3 = on
//
// Why only one form at a time: a form's files go to one fixed 3 MB room of the file memory (priorities 5000..5099), and
// bit 0 of 0x142a10508 says "that room is in use". The form change, summons, the Limit files, King Mickey and the game
// over all empty the room before they fill it (Demote 0x14039cca0(5000)).
// Player 2's form files therefore get a place of their own: priorities 2390..2399, at the end of the room for Sora's
// files (2300..2399, size at 0x1429fb430), which is made larger at a zone load, before anything of the zone is alive.
// Nothing there moves until the next zone: a priority of its own behind 5000 would not do, because the packer gives the
// 3 MB room its place only while something is in it, so player 1's first form would push player 2's live files away.
// Player 2 then never takes the lock, and everything that empties the 5000 room leaves player 2 alone.
//
// Whether it fits is measured, not assumed: an area gets the larger room only after a visit has shown enough free
// memory there (same world, room and program numbers), kept in kh2coop_memory.txt. Elsewhere player 2's forms work the
// old way. With a bigger file memory (cache_mb) an area doesn't need that first visit: see Unmeasured.
#include "modules.h"
#include "game.h"
#include "cache.h"
#include <intrin.h>
#include <cstdio>
#include <cstdlib>

using namespace kc;

namespace forms {

static const uintptr_t kFileList = 0x1429f33c8;     // first file entry; next = handle at +0x70
static const uintptr_t kPoolLimit = 0x140749740;
static const uintptr_t kSoraRoom = 0x1429fb430;
static const uintptr_t kFormRoomSize = 0x1429fb43c, kRoom5100Size = 0x1429fb440;
static const uintptr_t kFormLock = 0x142a10508;     // bit 0: the 5000 room is in use
static const uintptr_t kFormContext = 0x142ae9fa8;  // running form change: +0 Sora, +8 form, +0x30 give the party back
static const uintptr_t kActiveLimit = 0x142a24cc0;
static const uintptr_t kNow = 0x140717008;          // world, room, door (bytes), +4 map, battle, event program (words)
static const int kOwn = 2390, kOwnEnd = 2399;       // player 2's form files: model, right hand, left hand
static const uint32_t kMargin = 0x100000;           // what has to stay free on top of everything
static const uint32_t kKeybladeSlack = 0x40000;     // another Keyblade may be equipped later in the zone

// ---------------------------------------------------------------- file entries
// +1 state (3 = loaded), +2 references (u16), +4 name, +0x48 priority (10000 and up: cached, may be overwritten),
// +0x50 size, +0x58 address, +0x60 address it was loaded to, +0x68 previous priority.
static uintptr_t First() { return Global<uintptr_t>(kFileList); }
static uintptr_t Next(uintptr_t e) { return kh2::HandleToPtr(Field<uint32_t>(e, 0x70)); }
static int Prio(uintptr_t e) { return Field<int32_t>(e, 0x48); }
static uint64_t Size(uintptr_t e) { return Field<uint64_t>(e, 0x50); }
static uintptr_t Addr(uintptr_t e) { return Field<uintptr_t>(e, 0x58); }
static const char* Name(uintptr_t e) { return reinterpret_cast<const char*>(e + 4); }
static bool IsOwn(int prio) { return prio >= kOwn && prio <= kOwnEnd; }
static bool IsShared(int prio) { return prio >= 5000 && prio < 5100; }

static void Unlink(uintptr_t e) { GameFn<void (*)(uintptr_t)>(0x14039e2a0)(e); }
static void Insert(uintptr_t e) { GameFn<void (*)(uintptr_t)>(0x14039dd70)(e); }   // sorted by priority

static uint32_t g_granted;      // room player 2's form files have in this zone (0 = none)
static uint64_t g_grantedKey;
static bool g_loadingOwn;       // the files being queued are player 2's form files

// ---------------------------------------------------------------- memory per area
struct Area { uint64_t key; int32_t least; uint32_t visits; };   // least: free bytes, with the game's own room for Sora
static Area g_areas[1024];
static int g_areaCount;
static bool g_dirty, g_fileRead;
static uint64_t g_nowKey;
static int32_t g_loggedLeast;
static ULONGLONG g_savedAt;

static uintptr_t PoolStart() { return filecache::Start(VA(0x140000000)); }     // the loader can have moved it (cache.h)
static unsigned PoolMb() { return (unsigned)(filecache::Bytes(VA(0x140000000)) >> 20); }

static uint64_t ZoneKey() {     // world, room, map, battle, event (the door only changes where Sora starts)
    const uint8_t* n = &Global<uint8_t>(kNow);
    uint16_t prog[3];
    memcpy(prog, n + 4, 6);
    return (uint64_t)n[0] << 56 | (uint64_t)n[1] << 48 | (uint64_t)prog[0] << 32 | (uint64_t)prog[1] << 16 | prog[2];
}

static void MemoryFilePath(char* path) {
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    char* slash = strrchr(path, '\\');
    if (!slash) return;
    // What was measured only counts for the size it was measured with, so every size has a file of its own.
    size_t left = MAX_PATH - (slash + 1 - path);
    if (PoolMb() == 30) strcpy_s(slash + 1, left, "kh2coop_memory.txt");
    else sprintf_s(slash + 1, left, "kh2coop_memory_%u.txt", PoolMb());
}

static Area* FindArea(uint64_t key, bool add) {
    for (int i = 0; i < g_areaCount; i++)
        if (g_areas[i].key == key) return &g_areas[i];
    if (!add || g_areaCount == (int)(sizeof(g_areas) / sizeof(g_areas[0]))) return nullptr;
    g_areas[g_areaCount] = {key, INT32_MAX, 0};
    return &g_areas[g_areaCount++];
}

static void ReadMemoryFile() {
    if (g_fileRead) return;
    g_fileRead = true;
    char path[MAX_PATH], line[160];
    MemoryFilePath(path);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "r") || !f) return;
    while (fgets(line, sizeof(line), f)) {
        unsigned w, r, m, b, e, visits;
        int kb;
        if (line[0] == '#' || sscanf_s(line, "%u %u %u %u %u %d %u", &w, &r, &m, &b, &e, &kb, &visits) != 7) continue;
        if (w > 0xff || r > 0xff || m > 0xffff || b > 0xffff || e > 0xffff || kb > 0x40000 || kb < -0x40000) continue;
        Area* a = FindArea((uint64_t)w << 56 | (uint64_t)r << 48 | (uint64_t)m << 32 | (uint64_t)b << 16 | e, true);
        if (a) { a->least = kb * 1024; a->visits = visits; }
    }
    fclose(f);
    Log("formas: memoria medida en %d zonas (%s)", g_areaCount, strrchr(path, '\\') + 1);
}

static void WriteMemoryFile() {
    if (!g_dirty) return;
    g_dirty = false;
    g_savedAt = GetTickCount64();
    char path[MAX_PATH];
    MemoryFilePath(path);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "w") || !f) return;
    fprintf(f, "# KH2 co-op, [coop] both_forms: least free file memory seen per area. Delete the file to measure again.\n"
               "# world room map battle event free_KB visits\n");
    for (int i = 0; i < g_areaCount; i++) {
        const Area& a = g_areas[i];
        if (a.least == INT32_MAX) continue;
        fprintf(f, "%u %u %u %u %u %d %u\n", (unsigned)(a.key >> 56), (unsigned)(a.key >> 48 & 0xff), (unsigned)(a.key >> 32 & 0xffff),
                (unsigned)(a.key >> 16 & 0xffff), (unsigned)(a.key & 0xffff), a.least / 1024, a.visits);
    }
    fclose(f);
}

struct Usage { uintptr_t end, top; bool form, any; int files; };
static Usage Measure() {        // the way the game does it (0x14039dab0), plus the fixed rooms
    Usage u = {PoolStart(), Global<uintptr_t>(kPoolLimit), false, false, 0};
    uintptr_t formRoom = 0, room5100 = 0;
    int n = 0;
    for (uintptr_t e = First(); e && n < 4000; e = Next(e), n++) {
        int p = Prio(e);
        if (p >= 10000 || !Addr(e)) continue;
        u.files++;
        if (p < 0) { if (Addr(e) < u.top) u.top = Addr(e); continue; }
        if (Addr(e) + Size(e) > u.end) u.end = Addr(e) + Size(e);
        if (IsShared(p) && (!formRoom || Addr(e) < formRoom)) formRoom = Addr(e);
        if (p >= 5100 && p < 5200 && (!room5100 || Addr(e) < room5100)) room5100 = Addr(e);
        if (p >= 2300 && p < 2400) u.any = true;
    }
    if (formRoom && formRoom + Global<uint32_t>(kFormRoomSize) > u.end) u.end = formRoom + Global<uint32_t>(kFormRoomSize);
    if (room5100 && room5100 + Global<uint32_t>(kRoom5100Size) > u.end) u.end = room5100 + Global<uint32_t>(kRoom5100Size);
    u.form = formRoom != 0;
    return u;
}

// Free bytes with player 1's form room counted as taken and without what this mod adds to Sora's room.
static int32_t FreeNow(const Usage& u) {
    int64_t f = (int64_t)u.top - (int64_t)u.end;
    if (!u.form) f -= Global<uint32_t>(kFormRoomSize);
    uint32_t room = Global<uint32_t>(kSoraRoom), game = Persist().soraRoom;
    if (game && room > game) f += room - game;
    return (int32_t)f;
}

static void Sample(const char* when) {
    uintptr_t p1 = kh2::Player();
    if (!p1 || !kh2::IsLiveSora(p1)) return;
    Usage u = Measure();
    if (!u.any) return;         // the zone is being torn down
    uint64_t key = ZoneKey();
    Area* a = FindArea(key, true);
    if (!a) return;
    if (key != g_nowKey) {
        g_nowKey = key;
        g_loggedLeast = INT32_MAX;
        a->visits++;
        g_dirty = true;
    }
    int32_t f = FreeNow(u);
    if (f < a->least) { a->least = f; g_dirty = true; }
    if (g_loggedLeast == INT32_MAX || f < g_loggedLeast - 0x20000) {
        g_loggedLeast = f;
        const uint8_t* n = &Global<uint8_t>(kNow);
        Log("formas: zona %u/%u programas %u/%u/%u: libres %d KB (minimo %d KB), %d archivos, tope %u KB, eventos %u KB, sitio de Sora +%u KB, ventanas %d/64 [%s]",
            n[0], n[1], (unsigned)(key >> 32 & 0xffff), (unsigned)(key >> 16 & 0xffff), (unsigned)(key & 0xffff), f / 1024, a->least / 1024, u.files,
            (unsigned)((Global<uintptr_t>(kPoolLimit) - PoolStart()) >> 10), (unsigned)((Global<uintptr_t>(kPoolLimit) - u.top) >> 10),
            (unsigned)((Global<uint32_t>(kSoraRoom) - Persist().soraRoom) >> 10), filecache::WindowsUsed(VA(0x140000000)), when);
    }
}

// ---------------------------------------------------------------- queueing files
// ResQueue 0x14039e000(name, priority, size) keeps one entry per name: a loaded file is used where it is, a cached one
// comes back at the new priority. Both players' forms share names (animations, and models without an outfit version), so
// the two rooms must not see each other: a file in the other one doesn't count, and a second copy is made.
using ResQueueFn = uintptr_t (*)(const char* name, int priority, uint64_t size);
static ResQueueFn o_ResQueue;
static struct { bool on; int count; uint64_t bytes; char names[32][64]; } g_collect;

static uintptr_t FindName(const char* name, bool (*hidden)(int)) {
    int n = 0;
    for (uintptr_t e = First(); e && n < 4000; e = Next(e), n++)
        if (!(hidden && hidden(Prio(e))) && !strcmp(Name(e), name)) return e;
    return 0;
}
static uintptr_t FindOwn(const char* name) {
    int n = 0;
    for (uintptr_t e = First(); e && n < 4000; e = Next(e), n++)
        if (IsOwn(Prio(e)) && !strcmp(Name(e), name)) return e;
    return 0;
}
// The copy player 2 uses. What the normal Soras have in this zone (2300, Keyblades 2301) goes first, as in the game: a file
// in the form room is gone with the next form, while the normal Sora's Keyblade is still drawn.
static uintptr_t FindP2(const char* name) {
    uintptr_t e = FindName(name, IsOwn);
    return e && Prio(e) >= 2300 && Prio(e) < kOwn ? e : FindOwn(name);
}

// A form's left Keyblade is looked up at exactly its priority, so the game always gives it a file of its own (5002 = 0x138a in
// 0x14039e000), also when that Keyblade is already in memory. The same for player 2's: Valor with Star Seeker in both hands
// (Star Seeker is Valor's own left one) crashed in 0x14039cc40.
static bool NotLeft(int prio) { return prio < 10000 && prio != kOwn + 2; }

static uintptr_t h_ResQueue(const char* name, int priority, uint64_t size) {
    if (g_collect.on) {         // only adding up what a form needs
        alignas(16) static uint8_t dummy[0x80];
        for (int i = 0; i < g_collect.count; i++)
            if (!strcmp(g_collect.names[i], name)) return (uintptr_t)dummy;
        if (g_collect.count < 32) strcpy_s(g_collect.names[g_collect.count++], name);
        uint64_t bytes = size ? size : ((uint64_t)GameFn<int64_t (*)(const char*)>(0x1403a09b0)(name) + 0x7ff) & ~0x7ffull;
        g_collect.bytes += (bytes + 0x7f) & ~0x7full;
        return (uintptr_t)dummy;
    }
    bool (*hidden)(int) = !g_loadingOwn ? IsOwn : priority == kOwn + 2 ? NotLeft : IsShared;
    int n = 0;
    bool clash = false;
    for (uintptr_t e = First(); e && n < 4000 && !clash; e = Next(e), n++) clash = hidden(Prio(e)) && !strcmp(Name(e), name);
    if (!clash) return o_ResQueue(name, priority, size);
    if (uintptr_t e = FindName(name, hidden)) {     // what the game does with an entry it finds
        if (Prio(e) >= 10000) {
            Unlink(e);
            Field<int32_t>(e, 0x68) = Prio(e);
            Field<int32_t>(e, 0x48) = priority;
            Field<uint8_t>(e, 1) = 0;
            Field<uintptr_t>(e, 0x58) = 0;
            Insert(e);
        } else {
            Field<uint8_t>(e, 1) = 0;
        }
        return e;
    }
    // Priority 2301 makes the game add a second entry for a name it already has; it is then moved to where it belongs.
    // The ones there are hidden from it meanwhile, or it would hand back the normal Soras' own (first letter of the name).
    uintptr_t there[8];
    int count = 0;
    while (count < 8 && (there[count] = FindName(name, nullptr)) != 0) Field<char>(there[count++], 4) ^= 0x20;
    uintptr_t e = o_ResQueue(name, 2301, size);
    for (int i = 0; i < count; i++) Field<char>(there[i], 4) ^= 0x20;
    if (e) {
        Unlink(e);
        Field<int32_t>(e, 0x48) = Field<int32_t>(e, 0x68) = priority;
        Insert(e);
    }
    return e;
}

static void ObjLoad(uint32_t id) { GameFn<void (*)(uint32_t, uint32_t, int, int)>(0x1403e0660)(id, kOwn, 4, 7); }

static uint32_t SetSize(uint32_t id) {      // all files of a form: model, animations, both Keyblades
    memset(&g_collect, 0, sizeof(g_collect));
    g_collect.on = true;
    ObjLoad(id);
    g_collect.on = false;
    return (uint32_t)g_collect.bytes;
}

static void LoadOwn(uint32_t id) {
    g_loadingOwn = true;
    ObjLoad(id);
    g_loadingOwn = false;
}

// Player 2's previous form files become cached files, like the game does with the 5000 room.
static void DropOwn() {
    uintptr_t own[64];
    int count = 0, n = 0;
    for (uintptr_t e = First(); e && n < 4000 && count < 64; e = Next(e), n++)
        if (IsOwn(Prio(e))) own[count++] = e;
    for (int i = 0; i < count; i++) {
        Unlink(own[i]);
        Field<int32_t>(own[i], 0x48) += 10000;
        Insert(own[i]);
    }
}

// ---------------------------------------------------------------- the larger room
int PrioAt(uintptr_t address) {          // priority of the loaded file at this address, -1 if there is none
    int n = 0;
    for (uintptr_t e = First(); address && e && n < 4000; e = Next(e), n++)
        if (Prio(e) < 10000 && Addr(e) && address >= Addr(e) && address < Addr(e) + Size(e)) return Prio(e);
    return -1;
}

bool RoomRange(uintptr_t& lo, uintptr_t& hi) {
    uintptr_t start = 0;
    int n = 0;
    for (uintptr_t e = First(); e && n < 4000; e = Next(e), n++)
        if (Prio(e) >= 2300 && Prio(e) < 2400 && Addr(e) && (!start || Addr(e) < start)) start = Addr(e);
    if (!start || !g_granted) return false;
    lo = start + Global<uint32_t>(kSoraRoom) - g_granted;
    hi = lo + g_granted;
    return true;
}

bool InBaseOutfit(const char* name) {     // loaded for the normal Soras of this area, not only for a form
    uintptr_t e = FindName(name, IsOwn);
    return e && Prio(e) >= 2300 && Prio(e) < kOwn;
}

bool OwnRoom() { return g_cfg.bothForms >= 3 && g_granted && ZoneKey() == g_grantedKey; }

// What an area that was never measured has free at least. The game's own files fit in its own 30 MB (with the same pieces
// taken at startup), so everything above that is free; player 1's form room is taken off, because it counts as in use
// here and an area where nobody can Drive may not have had space for it. 0 = can't tell, with the game's own block.
static int32_t Unmeasured() {
    int extra = (int)PoolMb() - 30;
    return extra > 0 ? (extra << 20) - (int32_t)Global<uint32_t>(kFormRoomSize) : 0;
}

static uint32_t Grant(uint32_t outfitRoom) {
    uint32_t need = 0;
    for (int form = 1; form < 7; form++) {
        uint32_t id = party::P2FormId(form), s = id ? SetSize(id) : 0;
        if (s > need) need = s;
    }
    if (!need) return 0;
    need = (need + kKeybladeSlack + 0x7fff) & ~0x7fffu;
    const Area* a = FindArea(ZoneKey(), false);
    const uint8_t* n = &Global<uint8_t>(kNow);
    const bool measured = a && a->least != INT32_MAX;
    const int32_t least = measured ? a->least : Unmeasured();
    if (!measured && least <= 0) {
        Log("formas: zona %u/%u sin medir todavia, P2 sin sitio propio (hacen falta %u KB)", n[0], n[1], need >> 10);
        return 0;
    }
    if ((int64_t)least < (int64_t)outfitRoom + need + kMargin) {
        Log("formas: zona %u/%u con %d KB libres, no caben %u KB mas", n[0], n[1], least / 1024, (outfitRoom + need + kMargin) >> 10);
        return 0;
    }
    g_grantedKey = ZoneKey();
    Log("formas: zona %u/%u con %d KB libres%s, sitio propio para P2: %u KB", n[0], n[1], least / 1024, measured ? "" : " como minimo (sin medir todavia)", need >> 10);
    return need;
}

uint32_t ZoneRoom(uint32_t outfitRoom, bool coop) {
    g_granted = 0;
    // With space to spare also before player 2 joins, or a form in the area it joins in would take player 1's room.
    if (g_cfg.bothForms < 2 || !coop && (g_cfg.bothForms < 3 || Unmeasured() <= 0)) return 0;
    return g_granted = Grant(outfitRoom);
}

bool Fits(uint32_t bytes) {
    const Area* a = FindArea(ZoneKey(), false);
    return !a || a->least == INT32_MAX || (int64_t)a->least >= (int64_t)bytes + kMargin;
}

// Zone load with player 2 in a form: true = its files go to its own room (the base outfit is asked for separately).
bool ZoneForm() {
    int form = Persist().p2Form;
    if (form < 1 || form > 6 || !OwnRoom()) return false;
    uint32_t id = party::P2FormId(form), size = id ? SetSize(id) : 0;
    if (!size || size > g_granted) return false;
    LoadOwn(id);
    Log("formas: P2 entra en forma %d (%x), en su propio sitio", form, id);
    return true;
}

// The files of the zone being loaded have just been asked for (both_forms=2: a trial set goes along).
void ZoneRequested() {
    if (g_cfg.bothForms != 2 || !g_granted) return;
    uint32_t id = party::P2FormId(1);
    if (id) LoadOwn(id);
}

using VoidFn = void (*)();
static VoidFn o_Pack;
static void h_Pack() {
    o_Pack();
    if (!g_granted) return;
    // Everything of Sora's room starts at its first file; player 2's form files end up at its end, whatever Keyblade
    // is in front of them.
    uintptr_t start = 0;
    int n = 0;
    for (uintptr_t e = First(); e && n < 4000; e = Next(e), n++)
        if (Prio(e) >= 2300 && Prio(e) < 2400 && (!start || Addr(e) < start)) start = Addr(e);
    if (!start) return;
    uintptr_t at = start + Global<uint32_t>(kSoraRoom) - g_granted;
    n = 0;
    for (uintptr_t e = First(); e && n < 4000; e = Next(e), n++)
        if (IsOwn(Prio(e))) { Field<uintptr_t>(e, 0x58) = at; at += Size(e); }
}

using StackAllocFn = void* (*)(uint64_t size);
static StackAllocFn o_StackAlloc;
static void* h_StackAlloc(uint64_t size) {      // memory taken from the end of the pool (menus, events)
    void* r = o_StackAlloc(size);
    Sample("bloque");
    return r;
}

static void ZoneEnd() {     // every file of the zone has just been given up: the room goes back
    WriteMemoryFile();
    if (!g_granted) return;
    Persistent& ps = Persist();
    if (Global<uint32_t>(kSoraRoom) == ps.soraRoomSet) {
        Global<uint32_t>(kSoraRoom) -= g_granted;
        ps.soraRoomSet -= g_granted;
    }
    g_granted = 0;
}

// ---------------------------------------------------------------- whose form change it is
static uintptr_t g_p2Ctx;       // player 2's running form change ...
static bool g_p2CtxOwn;         // ... and whether its files go to player 2's own room
static uintptr_t g_ownForm;     // player 2's Sora in a form that doesn't hold the lock
static bool g_skipLock;         // the lock call about to come is for that Sora

static bool P2CtxRunning() { return g_p2Ctx && Global<uintptr_t>(kFormContext) == g_p2Ctx; }

using DemoteFn = void (*)(int priority);
static DemoteFn o_Demote;
static void h_Demote(int priority) {
    if (priority == 5000 && (uintptr_t)_ReturnAddress() == VA(0x14040d108) && P2CtxRunning() && g_p2CtxOwn) {
        party::ClearFormRoom("al cargarla");
        DropOwn();
        return;
    }
    o_Demote(priority);
    if (priority >= 0 && priority <= 2000) ZoneEnd();
}

bool LoadForm(uint32_t objId) {     // from the form change task, right after the Demote above
    if (!P2CtxRunning() || !g_p2CtxOwn) return false;
    LoadOwn(objId);
    Log("formas: forma de P2 (%x) en su propio sitio", objId);
    return true;
}

bool OwnForm(uintptr_t p2) { return p2 && p2 == g_ownForm; }
void FormBuilt(uintptr_t p2, int form) { if (form > 0 && form < 7 && g_p2CtxOwn && P2CtxRunning()) g_ownForm = p2; }

static bool InForm(uintptr_t sora) {
    int form = sora ? Field<int32_t>(sora, 0xde0) : 0;
    return form > 0 && form < 7;
}

// FormRequest 0x14040ce60(Sora, form; 0 = revert). A new request cancels the one that is running, whoever's it is; the
// menus are greyed meanwhile, but a gauge that runs out asks without looking. That one asks again every frame, so it can
// wait until the other player is done.
using FormRequestFn = void (*)(uintptr_t sora, int form);
static FormRequestFn o_FormRequest;
static void h_FormRequest(uintptr_t sora, int form) {
    uintptr_t p2 = party::P2Sora(), ctx = Global<uintptr_t>(kFormContext);
    bool isP2 = p2 && sora == p2;
    if (ctx && isP2 != (ctx == g_p2Ctx)) return;
    bool own = false;
    if (isP2 && form > 0 && form < 7 && OwnRoom()) {
        uint32_t id = party::P2FormId(form), size = id ? SetSize(id) : 0;
        own = size && size <= g_granted;
        if (own && !party::ClearFormRoom("antes de pedirla")) return;     // no form now is better than a crash
        if (!own) Log("formas: la forma %d de P2 no cabe (%u KB de %u)", form, size >> 10, g_granted >> 10);
    }
    if (isP2 && form > 0 && !own && (Global<uint32_t>(kFormLock) & 1)) return;     // the shared room is taken
    if (isP2) g_p2CtxOwn = own;
    o_FormRequest(sora, form);
    uintptr_t now = Global<uintptr_t>(kFormContext);
    if (!isP2) { if (now != ctx) g_p2Ctx = 0; return; }
    if (!now || now == ctx) return;
    g_p2Ctx = now;
    if (form == 0) Field<uint8_t>(now, 0x30) = 0;   // player 2 took nobody: Donald and Goofy stay with player 1's form
}

// ---------------------------------------------------------------- the lock
using LockFn = void (*)(uint32_t* lock, int bit);
using TestLockFn = bool (*)(uint32_t* lock, int bit);
static LockFn o_SetLock, o_ClearLock;
static TestLockFn o_TestLock;

static bool IsFormLock(uint32_t* lock, int bit) { return lock == &Global<uint32_t>(kFormLock) && bit == 0; }

static void h_SetLock(uint32_t* lock, int bit) {
    if (IsFormLock(lock, bit)) {
        if (g_skipLock) return;
        if ((uintptr_t)_ReturnAddress() == VA(0x14040d07e) && P2CtxRunning() && g_p2CtxOwn) return;
    }
    o_SetLock(lock, bit);
}
static void h_ClearLock(uint32_t* lock, int bit) {
    if (IsFormLock(lock, bit)) {
        if (g_skipLock) return;
        uintptr_t from = (uintptr_t)_ReturnAddress();   // a form change that ended before the new Sora was built
        if ((from == VA(0x14040cca6) || from == VA(0x14040cfd1)) && P2CtxRunning() && g_p2CtxOwn) return;
    }
    o_ClearLock(lock, bit);
}
// The Drive command and the Drive list ask whether the lock is free. For player 2 with a room of its own the lock only
// counts if it is not player 1's form that holds it; and in a form that doesn't hold it, player 2 can't pick another.
static bool h_TestLock(uint32_t* lock, int bit) {
    if (IsFormLock(lock, bit)) {
        uintptr_t from = (uintptr_t)_ReturnAddress();
        if (from == VA(0x140401e7f) || from == VA(0x140401cb4) || from == VA(0x1403f2ccf) || from == VA(0x1403f315f)) {
            uintptr_t p2 = party::P2Sora();
            if (p2 && cmdmenu::InP2Code()) {
                if (InForm(p2)) return true;
                if (OwnRoom() && InForm(kh2::Player()) && !Global<uintptr_t>(kActiveLimit)) return false;
            }
        }
    }
    return o_TestLock(lock, bit);
}

using SoraInitFn = void (*)(uintptr_t sora);
static SoraInitFn o_SoraInit;
// A zone load in a form: player 1's files are in the 5000 room, player 2's in Sora's room or in its own.
static void h_SoraInit(uintptr_t sora) {
    bool p2 = sora && party::IsP2Object(sora) && InForm(sora) && !Field<int32_t>(sora, 0xe10);
    if (p2) g_ownForm = sora;
    g_skipLock = p2;
    o_SoraInit(sora);
    g_skipLock = false;
}
using SoraFinalFn = void (*)(uintptr_t type, uintptr_t sora);
static SoraFinalFn o_SoraFinal;
static void h_SoraFinal(uintptr_t type, uintptr_t sora) {
    bool own = sora && sora == g_ownForm;
    g_skipLock = own;
    o_SoraFinal(type, sora);
    g_skipLock = false;
    if (own) g_ownForm = 0;
}

// ---------------------------------------------------------------- looking files up by name
static bool HaveOwn() {
    int n = 0;
    for (uintptr_t e = First(); e && n < 4000; e = Next(e), n++) {
        if (IsOwn(Prio(e))) return true;
        if (Prio(e) > kOwnEnd) break;       // sorted
    }
    return false;
}

// ResAcquire with priority -1 takes the first file of that name. Player 2's copies are only for player 2.
// A left Keyblade's model is asked for at exactly its priority, its textures (<model>.a.us) later once more by name alone: they come from
// the same copy, not from the normal Soras' one, which goes away when player 1 changes the Keyblade.
static uintptr_t SameCopy(const char* name, int priority) {
    static char stem[64];
    const char* dot = strrchr(name, '/');
    size_t len = strcspn(dot ? dot : name, ".") + (dot ? dot - name : 0);
    if (priority == kOwn + 2) { strncpy_s(stem, name, len < 63 ? len : 63); return 0; }
    if (priority != -1) { stem[0] = 0; return 0; }      // another object's model
    if (!stem[0] || strlen(stem) != len || strncmp(stem, name, len)) return 0;
    for (uintptr_t e = First(); e; e = Next(e)) if (Prio(e) == kOwn + 2 && !strcmp(Name(e), name)) return e;
    return 0;
}

bool Acquire(const char* name, int priority, bool p2, uintptr_t& address) {
    if (name && p2 && g_cfg.bothForms >= 3)
        if (uintptr_t e = SameCopy(name, priority)) {
            Field<uint16_t>(e, 2)++;
            address = Addr(e);
            return true;
        }
    if (g_cfg.bothForms < 2 || priority != -1 || !name || !HaveOwn()) return false;
    uintptr_t e = p2 && g_cfg.bothForms >= 3 ? FindP2(name) : FindName(name, IsOwn);
    if (!e || Prio(e) >= 10000) return false;
    Field<uint16_t>(e, 2)++;
    address = Addr(e);
    return true;
}
using PrioByNameFn = int (*)(const char* name);
static PrioByNameFn o_PrioByName;
static int h_PrioByName(const char* name) {     // a Keyblade is looked up at its owner's priority + 1 or 2
    if (name && HaveOwn()) {
        uintptr_t e = g_cfg.bothForms >= 3 && party::P2Scope() ? FindP2(name) : FindName(name, IsOwn);
        if (e) return Prio(e);
    }
    return o_PrioByName(name);
}

// ---------------------------------------------------------------- per frame
static void WatchOwn() {        // both_forms=2: the trial set has to load and then stay where it is
    static uintptr_t where[64];
    static int known;
    static bool reported;
    if (!g_granted) { known = 0; reported = false; return; }
    int n = 0, i = 0, ready = 0;
    uint64_t bytes = 0;
    bool moved = false;
    for (uintptr_t e = First(); e && n < 4000 && i < 64; e = Next(e), n++) {
        if (!IsOwn(Prio(e))) continue;
        if (Field<uint8_t>(e, 1) == 3 && Addr(e) && Addr(e) == Field<uintptr_t>(e, 0x60)) ready++;
        if (known && i < known && where[i] != Addr(e)) moved = true;
        if (!known) where[i] = Addr(e);
        bytes += Size(e);
        i++;
    }
    if (!i || ready != i) { if (!reported) known = 0; return; }
    if (!reported) {
        reported = true;
        known = i;
        Log("formas: prueba cargada, %d archivos, %u KB de %u, en %llx", i, (unsigned)(bytes >> 10), g_granted >> 10, Rel(where[0]));
    } else if (moved || i != known) {
        Log("formas: AVISO, la prueba se ha movido (%d archivos, antes %d)", i, known);
        known = 0;
        reported = false;
    }
}

void Frame() {
    if (g_cfg.bothForms <= 0) return;
    if (g_frame % 6 == 0) Sample("juego");
    if (g_cfg.bothForms == 2) WatchOwn();
    if (g_dirty && GetTickCount64() - g_savedAt > 10000) WriteMemoryFile();
    if (g_p2Ctx && Global<uintptr_t>(kFormContext) != g_p2Ctx) g_p2Ctx = 0;
}

bool Install() {
    if (g_cfg.bothForms <= 0) return true;
    ReadMemoryFile();
    bool ok = Hook("StackAlloc", 0x14039d300, "40564883ec208b0544c43a00488d717f", (void*)h_StackAlloc, (void**)&o_StackAlloc)
        && Hook("Demote", 0x14039cca0, "48895c240848896c2410488974241848", (void*)h_Demote, (void**)&o_Demote);
    if (!ok || g_cfg.bothForms < 2) return ok;
    ok = Hook("Pack", 0x14039d590, "48895c24104889742418555741544156", (void*)h_Pack, (void**)&o_Pack)
        && Hook("ResQueue", 0x14039e000, "405556574881ec30010000488b05e6b1", (void*)h_ResQueue, (void**)&o_ResQueue)
        && Hook("PrioByName", 0x14039db20, "48895c2408574883ec2033ff488bd98b", (void*)h_PrioByName, (void**)&o_PrioByName)
        && CheckBytes(0x14039e2a0, "48895c2408574883ec20488b1d175165")    // unlink a file entry
        && CheckBytes(0x14039dd70, "48895c2408574883ec204c8b05475665")    // insert it by priority
        && CheckBytes(0x1403e0660, "40535557415541574883ec30458be941");   // ObjLoad
    if (!ok || g_cfg.bothForms < 3) return ok;
    return Hook("FormRequest", 0x14040ce60, "48895c2410574883ec208bfa488bd9e8", (void*)h_FormRequest, (void**)&o_FormRequest)
        && Hook("SetLock", 0x1403a5810, "4c8bc1b8010000008bcad3e0410900c3", (void*)h_SetLock, (void**)&o_SetLock)
        && Hook("ClearLock", 0x1403a5820, "4c8bc1b8010000008bcad3e0f7d04121", (void*)h_ClearLock, (void**)&o_ClearLock)
        && Hook("TestLock", 0x1403a57f0, "448b0185d2740c8bcab801000000d3e0", (void*)h_TestLock, (void**)&o_TestLock)
        && Hook("SoraInit", 0x140405630, "48895c24084889742410574883ec4048", (void*)h_SoraInit, (void**)&o_SoraInit)
        && Hook("SoraFinal", 0x140404b70, "40534883ec20488bca488bdae81fe3fc", (void*)h_SoraFinal, (void**)&o_SoraFinal);
}

void Shutdown() { WriteMemoryFile(); }

}  // namespace forms
