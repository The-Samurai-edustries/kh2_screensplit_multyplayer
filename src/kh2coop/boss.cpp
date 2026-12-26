// E-Dustries: the boss picker's end in the game, a testing tool. On only when kh2coop_boss.txt is next to the
// game when it starts: the picker's launcher puts it there and takes it away again. One line of numbers, the first counts up with every order:
//   order world room door map battle event recov god weaken refill [object ids of the boss, hex ...]
// world 255 = stay here. Jumping is the game's own area jump (AREA::MapJump 0x140152990), the one its story scripts use.
// kh2coop_boss_status.txt says what the game is doing, for the picker and for tests.
#include "modules.h"
#include "game.h"
#include <cstdio>

using namespace kc;

namespace boss {

struct Area { uint8_t world, room, door, pad; uint16_t map, battle, event; };   // as the game keeps it (10 bytes)
constexpr uintptr_t kNow = 0x140717008, kAreaRuns = 0x1409ba8d0, kInJumpThread = 0x1409ba8d1, kJumpTask = 0x1409ba928, kLoading = 0x1409006b0;

static char g_order[MAX_PATH], g_status[MAX_PATH];
static FILETIME g_seen;
static int g_done = -1, g_wait;
static bool g_on, g_first = true, g_pending, g_god;
static int g_v[11];
static uint32_t g_ids[16];
static int g_idCount;

static const uint8_t* g_pads;
const uint8_t* Pads() { return g_pads; }

static bool ReadOrder() {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(g_order, GetFileExInfoStandard, &a) || !CompareFileTime(&a.ftLastWriteTime, &g_seen)) return false;
    FILE* f = nullptr;
    if (fopen_s(&f, g_order, "r") || !f) return false;   // being written: next time
    char line[256] = {};
    bool got = fgets(line, sizeof(line), f) != nullptr;
    fclose(f);
    if (!got || !strchr(line, '\n')) return false;       // half a line: next time
    g_seen = a.ftLastWriteTime;
    int v[11], n = 0;
    char* p = line;
    for (char* e; n < 11; n++, p = e) { v[n] = strtol(p, &e, 10); if (e == p) return false; }
    if (v[0] == g_done) return false;
    if (g_first) { g_first = false; g_done = v[0]; return false; }   // what was there when the game started is old
    memcpy(g_v, v, sizeof(v));
    g_idCount = 0;
    for (char* e; g_idCount < 16; p = e) { uint32_t id = strtoul(p, &e, 16); if (e == p) break; g_ids[g_idCount++] = id; }
    return true;
}

static bool CanJump() {
    return Global<uint8_t>(kAreaRuns) && !Global<uint8_t>(kInJumpThread) && !Global<uintptr_t>(kJumpTask) && !Global<uint8_t>(kLoading)
        && kh2::IsLiveSora(kh2::Player());
}

static uintptr_t StatusOf(uintptr_t o) { return o ? Field<uintptr_t>(o, kh2::obj::Status) : 0; }
// Player 2's character: the second Sora, or Riku against Final Xemnas.
static uintptr_t P2() { return party::P2Sora() ? party::P2Sora() : input::Joined() && friendctl::RikuFight() ? friendctl::Goofy() : 0; }
static void Refill(uintptr_t st) {
    if (!st || Field<int32_t>(st, 0) <= 0) return;
    Field<int32_t>(st, 0) = Field<int32_t>(st, 4);
    if (Field<float>(st, 0x1c0) <= 0) Field<int32_t>(st, 0x180) = Field<int32_t>(st, 0x184);   // not while MP is recharging
    if (Field<uint8_t>(st, 0x1af) == 1) { Field<uint8_t>(st, 0x1b1) = Field<uint8_t>(st, 0x1b2); Field<uint8_t>(st, 0x1b0) = 100; }
}
template <class F> static void EachBoss(F f) {
    int guard = 0;
    for (uintptr_t o = Global<uintptr_t>(kh2::ObjectListHead); o && guard < 600; o = kh2::HandleToPtr(Field<uint32_t>(o, kh2::obj::ListNext)), guard++) {
        uintptr_t st = StatusOf(o);
        if (!st) continue;
        uintptr_t entry = kh2::HandleToPtr(Field<uint32_t>(o, 8));   // its line in the object table
        uint32_t id = entry ? Field<uint32_t>(entry, 0) : 0;
        for (int i = 0; i < g_idCount; i++) if (g_ids[i] == id) { f(st); break; }
    }
}

static void WriteStatus() {
    static char last[256];
    const Area& now = Global<Area>(kNow);
    uintptr_t s1 = CanJump() ? StatusOf(kh2::Player()) : 0, s2 = s1 ? StatusOf(P2()) : 0;
    int hp = 0, top = 0;
    if (s1) EachBoss([&](uintptr_t st) { if (Field<int32_t>(st, 4) > top) { hp = Field<int32_t>(st, 0); top = Field<int32_t>(st, 4); } });
    char text[256];
    sprintf_s(text, "order %d%s\nroom %d %d %d %d %d %d\nready %d\np1 %d %d\np2 %d %d\nboss %d %d\n", g_done, g_pending ? " waiting" : "", now.world, now.room,
              now.door, now.map, now.battle, now.event, s1 != 0, s1 ? Field<int32_t>(s1, 0) : 0, s1 ? Field<int32_t>(s1, 4) : 0,
              s2 ? Field<int32_t>(s2, 0) : 0, s2 ? Field<int32_t>(s2, 4) : 0, hp, top);
    if (!strcmp(text, last)) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_status, "w") || !f) return;
    fputs(text, f);
    fclose(f);
    strcpy_s(last, text);
}

void Frame() {
    if (!g_on) return;
    if (g_frame % 10 == 0 && ReadOrder()) { g_pending = true; g_wait = 0; }
    if (g_pending && CanJump()) {
        const int* v = g_v;
        uintptr_t s1 = StatusOf(kh2::Player()), s2 = StatusOf(P2());
        g_god = v[8] != 0;
        if (v[9]) EachBoss([](uintptr_t st) { int low = Field<int32_t>(st, 4) / 20 + 1; if (Field<int32_t>(st, 0) > low) Field<int32_t>(st, 0) = low; });
        if (v[10]) { Refill(s1); Refill(s2); }
        if (v[1] != 255) {
            Area to = { (uint8_t)v[1], (uint8_t)v[2], (uint8_t)v[3], 0, (uint16_t)v[4], (uint16_t)v[5], (uint16_t)v[6] };
            Log("jefes: orden %d, a %d/%d puerta %d (%d/%d/%d)", v[0], v[1], v[2], v[3], v[4], v[5], v[6]);
            GameFn<void (*)(const Area*, uint32_t, int, bool, int)>(0x140152990)(&to, 1, 0, false, v[7]);
        }
        g_done = v[0];
        g_pending = false;
    }
    if (g_god && CanJump())
        for (uintptr_t st : { StatusOf(kh2::Player()), friendctl::RikuFight() && !friendctl::Rescue() ? 0 : StatusOf(P2()) })   // Riku may be knocked out: Xemnas seems to wait for that before he grabs Sora
            if (st && Field<int32_t>(st, 0) > 0) Field<int32_t>(st, 0) = Field<int32_t>(st, 4);
    if (g_frame % 15 == 0) WriteStatus();
}

bool Install() {
    char dir[MAX_PATH];
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(&Install), &self);
    GetModuleFileNameA(self, dir, MAX_PATH);
    if (char* slash = strrchr(dir, '\\')) *slash = 0;
    if (_snprintf_s(g_order, _TRUNCATE, "%s\\kh2coop_boss.txt", dir) < 0 || _snprintf_s(g_status, _TRUNCATE, "%s\\kh2coop_boss_status.txt", dir) < 0) return false;
    g_on = GetFileAttributesA(g_order) != INVALID_FILE_ATTRIBUTES;
    if (!g_on) return true;
    if (HANDLE m = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 64, "Local\\kh2coop_pads"))   // tools/testpads.py; open until the game closes
        g_pads = static_cast<const uint8_t*>(MapViewOfFile(m, FILE_MAP_READ, 0, 0, 64));
    Log("jefes: selector activado");
    return CheckBytes(0x140152990, "48895c240848896c2410488974241857");
}

}  // namespace boss
