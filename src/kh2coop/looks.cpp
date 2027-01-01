// E-Dustries: player 2's own models.
//
// Every look of Sora has its own object entry (00objentry.bin: id, model name, animations, moveset, Keyblade kind). Player 2
// gets copies of those entries that differ in one thing, the model's name: P_EX100.mdlx -> P2_EX100.mdlx, P_EX100_NM_BTLF.mdlx
// -> P2_EX100_NM_BTLF.mdlx and so on. A mod that brings a P2_ file changes player 2 only; player 1's files are never touched.
// 1. The entries: every lookup by id ends in ObjEntryFind 0x1403e0f10(id) (three tables in a row, then nothing). Ids the game
//    doesn't use (kFirstId and up) are answered here.
// 2. The files: the game and OpenKH's loader (Panacea) both ask GetFileInfo 0x140106940(path, altBase) for the package entry of a
//    file, and Panacea uses the answer without checking it, so a name that is in no package crashes. A P2_ name is
//    answered with the entry of the P_ file it stands for. Panacea then reads the mod's own file and its own HD pictures; a file the
//    mod doesn't bring (e.g. the companion archive P2_EX100.a.us) is the game's own.
// 3. The moves: both Soras play the same file (P_EX100.mset), also when player 1's mod brings its own. Moves made for more bones than
//    player 2's model has write past the end of its pose, over its first face animation (crash in 0x1401a8290 when player 2 joins,
//    2026-12-31: the Roxas Mod's 229 bones on a model with 228). Then player 2 gets a file of their own, P2_EX100.mset: the mod's, or
//    the game's own by rule 2. It is a second 2.4 MB, so only then (or when a mod brings that file), and Sora's room grows with it.
#include "modules.h"
#include "cache.h"
#include <cstdio>
#include <cstring>
#include <vector>

using namespace kc;

namespace looks {

static const uint32_t kFirstId = 0xE00;      // the game's last id is 0xa01
static const int kForms = 7;
static const uint16_t kGame[][kForms] = {    // base, Valor, Wisdom, Master, Final, Anti, Limit (read from 00objentry.bin)
    {0x054, 0x055, 0x056, 0x057, 0x058, 0x059, 0x95d},   // normal
    {0x2b5, 0x3e6, 0x3e7, 0x3e8, 0x3e9, 0x3ea, 0x95e},   // Halloween Town
    {0x955, 0x956, 0x957, 0x958, 0x959, 0x95a, 0x95f},   // Christmas Town
    {0x656, 0x669, 0x66b, 0x66d, 0x66f, 0x671, 0x960},   // Space Paranoids
    {0x657, 0x66a, 0x66c, 0x66e, 0x670, 0x672, 0x961},   // Timeless River
    {0x28a}, {0x3be},                                    // Pride Lands (lion), Atlantica (mermaid): only their own file, no fallback
};
static const char* kNames[][kForms] = {
    {"EX100", "EX100_BTLF", "EX100_MAGF", "EX100_TRIF", "EX100_ULTF", "EX100_HTLF", "EX100_KH1F"},
    {"EX100_NM", "EX100_NM_BTLF", "EX100_NM_MAGF", "EX100_NM_TRIF", "EX100_NM_ULTF", "EX100_NM_HTLF", "EX100_NM_KH1F"},
    {"EX100_XM", "EX100_XM_BTLF", "EX100_XM_MAGF", "EX100_XM_TRIF", "EX100_XM_ULTF", "EX100_XM_HTLF", "EX100_XM_KH1F"},
    {"EX100_TR", "EX100_TR_BTLF", "EX100_TR_MAGF", "EX100_TR_TRIF", "EX100_TR_ULTF", "EX100_TR_HTLF", "EX100_TR_KH1F"},
    {"EX100_WI", "EX100_WI_BTLF", "EX100_WI_MAGF", "EX100_WI_TRIF", "EX100_WI_ULTF", "EX100_WI_HTLF", "EX100_WI_KH1F"},
    {"LK100"}, {"LM100"},
};
static const int kRows = 7, kOutfits = 5;    // rows that may fall back to the normal look
static const size_t kEntry = 0x60;

static bool g_have[kRows][kForms];
static bool g_any;
static wchar_t g_folder[1400];               // the mods folder, its kh2/obj/
static uint8_t* g_entries;                   // kRows * kForms entries; objects keep handles to them, so never freed

bool Any() { return g_any; }

// Player 2's own version of one of Sora's entries, 0 = none.
uint32_t For(uint32_t id) {
    if (!g_any) return 0;
    for (int r = 0; r < kRows; r++)
        for (int f = 0; f < kForms; f++) {
            if (!id || kGame[r][f] != id) continue;
            if (g_have[r][f]) return kFirstId + r * kForms + f;
            return r && r < kOutfits && g_have[0][f] ? kFirstId + f : 0;    // no look for this world: the normal one
        }
    return 0;
}

// A file of the mods folder, empty = not there.
static std::vector<uint8_t> ModFile(const char* name) {
    std::vector<uint8_t> data;
    wchar_t path[1500];
    swprintf_s(path, L"%s%hs", g_folder, name);
    FILE* f = nullptr;
    if (!g_folder[0] || _wfopen_s(&f, path, L"rb") || !f) return data;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && size < 0x4000000) {
        data.resize(size);
        if (fread(data.data(), 1, size, f) != (size_t)size) data.clear();
    }
    fclose(f);
    return data;
}

// The most bones in a BAR archive: a model's skeleton (part 4) or the moves of a moveset (part 0x11, an archive each, its part 9).
static uint32_t Bones(const uint8_t* d, size_t size, bool inside = false) {
    uint32_t most = 0;
    if (size < 16 || memcmp(d, "BAR\1", 4) != 0) return 0;
    uint32_t count = *(const uint32_t*)(d + 4);
    for (uint32_t i = 0; i < count && 16 + 16 * ((size_t)i + 1) <= size; i++) {
        const uint8_t* part = d + 16 + 16 * (size_t)i;
        uint16_t kind = *(const uint16_t*)part;
        size_t at = *(const uint32_t*)(part + 8), len = *(const uint32_t*)(part + 12);
        if (!len || at >= size || len > size - at) continue;
        uint32_t n = 0;
        if (kind == 0x11 && !inside) n = Bones(d + at, len, true);
        else if (kind == (inside ? 9 : 4) && len >= 0xA2) n = *(const uint16_t*)(d + at + 0xA0);
        if (n > most) most = n;
    }
    return most;
}

// Which moves file player 2's entry names. false = the model can't be used: it needs its own and there is no room for that.
static bool SetMoves(uint8_t* e) {
    char* moves = (char*)e + 0x28;
    if (_strnicmp(moves, "P_", 2) != 0 || strlen(moves) > 30) return true;
    char own[0x20], model[0x28];
    sprintf_s(own, "P2_%s", moves + 2);
    sprintf_s(model, "%s.mdlx", (char*)e + 8);
    const bool roomy = filecache::Start(VA(0x140000000)) != VA(0x140000000) + filecache::kOwnStart;
    std::vector<uint8_t> theirs = ModFile(moves), mine = ModFile(model);
    const uint32_t need = Bones(theirs.data(), theirs.size()), have = Bones(mine.data(), mine.size());
    const bool clash = have && need > have, brought = !ModFile(own).empty();
    if (!clash && !(brought && roomy)) return true;
    if (!roomy) { Log("p2_look: %s tiene %u huesos y %s pide %u; sin memoria para otro (cache_mb=0), aspecto de Sora", model, have, moves, need); return false; }
    Log("p2_look: %s con movimientos propios, %s (%s; huesos %u, los de %s %u)", model, own, brought ? "del mod" : "del juego", have, moves, need);
    memset(moves, 0, 0x20);
    strcpy_s(moves, 0x20, own);
    return true;
}

bool OwnMoves(uintptr_t objentry, char (&path)[96]) {
    if (!g_any || !objentry || _strnicmp((const char*)objentry + 0x28, "P2_", 3) != 0) return false;
    sprintf_s(path, "obj/%.32s", (const char*)objentry + 0x28);
    return true;
}

using EntryFn = uintptr_t (*)(int id);
static EntryFn o_ObjEntryFind;
static uintptr_t h_ObjEntryFind(int id) {
    uint32_t n = (uint32_t)id - kFirstId;
    if (n >= (uint32_t)(kRows * kForms)) return o_ObjEntryFind(id);
    int r = n / kForms, f = n % kForms;
    if (!g_have[r][f] || !g_entries) return 0;
    uint8_t* e = g_entries + n * kEntry;
    if (!*(uint32_t*)e) {
        uintptr_t own = o_ObjEntryFind(kGame[r][f]);
        if (!own) return 0;
        memcpy(e + 4, (void*)(own + 4), kEntry - 4);
        memset(e + 8, 0, 0x20);
        sprintf_s((char*)e + 8, 0x20, "P2_%s", kNames[r][f]);
        if (!SetMoves(e)) sprintf_s((char*)e + 8, 0x20, "P_%s", kNames[r][f]);
        *(uint32_t*)e = id;
        Log("p2_look: modelo propio %s (%x, como %x)", (char*)e + 8, id, kGame[r][f]);
    }
    return (uintptr_t)e;
}

using FileInfoFn = uintptr_t (*)(const char* path, const char* altBase);
static FileInfoFn o_GetFileInfo;
static uintptr_t h_GetFileInfo(const char* path, const char* altBase) {
    const char* slash = path ? strrchr(path, '/') : nullptr;
    if (!slash || _strnicmp(slash + 1, "P2_", 3) != 0 || slash - path < 3 || _strnicmp(slash - 3, "obj", 3) != 0 || strlen(path) >= 0x100)
        return o_GetFileInfo(path, altBase);
    char game[0x104];
    size_t head = slash + 2 - path;                   // up to and including the P
    memcpy(game, path, head);
    strcpy_s(game + head, sizeof(game) - head, slash + 3);   // the 2 is left out
    uintptr_t info = o_GetFileInfo(game, altBase);
    // The open file's name (+0x158, 0x104 bytes): Panacea keeps its list of HD pictures per name, and a later request for the
    // game's own file must not find it "already open".
    if (info) strcpy_s((char*)(info + 0x158), 0x104, path);
    return info;
}

// The mods folder of OpenKH's loader, KH2's part of it, found the way Panacea finds it: panacea_settings.txt next to the game,
// UTF-8, the last mod_path= line that isn't empty; no such line (or no file) = mod in the game folder.
static bool ModFolder(wchar_t* out, size_t size) {
    wchar_t game[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, game, MAX_PATH);
    if (!len || len >= MAX_PATH) return false;
    wchar_t* slash = wcsrchr(game, L'\\');
    if (!slash) return false;
    slash[1] = 0;
    wchar_t settings[MAX_PATH + 32];
    swprintf_s(settings, L"%spanacea_settings.txt", game);
    char line[1024], mods[1024] = "mod";
    FILE* f = nullptr;
    if (!_wfopen_s(&f, settings, L"r") && f) {
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "mod_path=", 9) && line[9]) strcpy_s(mods, line + 9);
        }
        fclose(f);
    }
    wchar_t wide[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, mods, -1, wide, 1024)) return false;
    bool full = wide[0] == L'\\' || wide[0] == L'/' || (wide[0] && wide[1] == L':');    // else: from the game folder
    return swprintf_s(out, size, L"%s%s\\kh2\\obj\\", full ? L"" : game, wide) > 0;
}

static bool Start() {
    g_entries = (uint8_t*)VirtualAlloc(nullptr, kRows * kForms * kEntry, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!g_entries) return true;
    if (!Hook("ObjEntryFind", 0x1403e0f10, "48895c240848896c2410488974241857", (void*)h_ObjEntryFind, (void**)&o_ObjEntryFind)
        || !Hook("GetFileInfo", 0x140106940, "405355564883ec50488b05a928650048", (void*)h_GetFileInfo, (void**)&o_GetFileInfo)) return false;
    g_any = true;
    return true;
}

bool Install() {
    wchar_t (&folder)[1400] = g_folder;
    int n = 0;
    if (!ModFolder(folder, _countof(folder))) folder[0] = 0;
    else
        for (int r = 0; r < kRows; r++)
            for (int f = 0; f < kForms; f++) {
                if (!kNames[r][f]) continue;
                wchar_t file[1500];
                swprintf_s(file, L"%sP2_%hs.mdlx", folder, kNames[r][f]);
                DWORD a = GetFileAttributesW(file);
                g_have[r][f] = a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
                n += g_have[r][f];
            }
    if (!n) {                        // no own models: nothing is hooked, everything as before
        char shown[4200] = "";       // the log is UTF-8
        WideCharToMultiByte(CP_UTF8, 0, folder, -1, shown, sizeof(shown), nullptr, nullptr);
        Log("p2_look: 0 modelos propios del jugador 2; buscados (P2_*.mdlx) en: %s", shown);
        return true;
    }
    Log("p2_look: %d modelos propios del jugador 2 (P2_*.mdlx)", n);
    return Start();
}

}  // namespace looks
