#include "common.h"
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include "MinHook.h"

namespace kc {

LogFn Log = [](const char*, ...) {};
uintptr_t g_base = 0;
int g_frame = 0;
Config g_cfg;

bool CheckBytes(uintptr_t va, const char* sigHex) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(VA(va));
    int n = (int)strlen(sigHex) / 2;
    for (int i = 0; i < n; i++) {
        unsigned b;
        sscanf_s(sigHex + i * 2, "%2x", &b);
        if (p[i] != b) {
            Log("firma no coincide en %llx (byte %d)", (unsigned long long)va, i);
            return false;
        }
    }
    return true;
}

bool Hook(const char* name, uintptr_t va, const char* sigHex, void* detour, void** original) {
    if (!CheckBytes(va, sigHex)) {
        Log("hook %s: version del juego distinta", name);
        return false;
    }
    MH_STATUS s = MH_CreateHook(reinterpret_cast<void*>(VA(va)), detour, original);
    if (s != MH_OK) {
        Log("hook %s (%llx): MH_CreateHook = %d", name, (unsigned long long)va, s);
        return false;
    }
    return true;
}

bool Readable(const void* p, size_t n) {
    uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if (a < 0x10000 || a + n < a) return false;
    // One-region cache: the object list lives in a handful of regions, so most checks are two compares.
    // Valid for one frame only, so a region freed later is never trusted from the cache.
    static uintptr_t cacheLo = 0, cacheHi = 0;
    static int cacheFrame = -1;
    if (cacheFrame != g_frame) { cacheFrame = g_frame; cacheLo = cacheHi = 0; }
    if (a >= cacheLo && a + n <= cacheHi) return true;
    uintptr_t cur = a;
    while (cur < a + n) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(reinterpret_cast<void*>(cur), &mbi, sizeof(mbi))) return false;
        const DWORD ok = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                         PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (mbi.State != MEM_COMMIT || !(mbi.Protect & ok) || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;
        uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (cur == a) { cacheLo = reinterpret_cast<uintptr_t>(mbi.BaseAddress); cacheHi = end; }
        cur = end;
    }
    return true;
}

// ---------------------------------------------------------------- keys
static bool g_prevDown[256];

// Keys count only while the game window has the focus (typing in another window must not reach the mod).
static bool GameHasFocus() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

bool KeyDown(int vk) { return GameHasFocus() && (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool KeyPressed(int vk) {
    bool down = KeyDown(vk);
    bool edge = down && !g_prevDown[vk & 0xFF];
    g_prevDown[vk & 0xFF] = down;
    return edge;
}

// ---------------------------------------------------------------- config
static int ParseKey(const char* s, int def) {
    if (!s || !*s) return def;
    if ((s[0] == 'F' || s[0] == 'f') && isdigit((unsigned char)s[1])) {
        int n = atoi(s + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (!s[1] && isalnum((unsigned char)s[0])) return toupper((unsigned char)s[0]);
    return def;
}

Persistent& Persist() {
    static Persistent* p = nullptr;
    if (p) return *p;
    char buf[32] = {};
    if (GetEnvironmentVariableA("KH2COOP_STATE", buf, sizeof(buf)))
        p = reinterpret_cast<Persistent*>(_strtoui64(buf, nullptr, 16));
    if (!p) {
        p = static_cast<Persistent*>(VirtualAlloc(nullptr, 0x4000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        sprintf_s(buf, "%llx", (unsigned long long)p);
        SetEnvironmentVariableA("KH2COOP_STATE", buf);
    }
    return *p;
}

void LoadConfig() {
    char path[MAX_PATH];
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&LoadConfig), &self);
    GetModuleFileNameA(self, path, MAX_PATH);   // the loader copies the core next to the game exe
    if (char* slash = strrchr(path, '\\')) strcpy_s(slash + 1, MAX_PATH - (slash + 1 - path), "kh2coop.ini");

    char buf[32];
    GetPrivateProfileStringA("keys", "split", "F8", buf, sizeof(buf), path);
    g_cfg.keySplit = ParseKey(buf, VK_F8);
    GetPrivateProfileStringA("keys", "split_layout", "F5", buf, sizeof(buf), path);
    g_cfg.keyLayout = ParseKey(buf, VK_F5);
    g_cfg.secondSora = GetPrivateProfileIntA("coop", "second_sora", 1, path) != 0;
    g_cfg.splitAuto = GetPrivateProfileIntA("coop", "split_auto", 0, path) != 0;
    g_cfg.splitLayout = GetPrivateProfileIntA("coop", "split_layout", 0, path) == 1;
    GetPrivateProfileStringA("coop", "split_zoom", "0.55", buf, sizeof(buf), path);
    if (char* comma = strchr(buf, ',')) *comma = '.';
    g_cfg.stackedZoom = (float)atof(buf);
    if (!(g_cfg.stackedZoom >= 0.5f && g_cfg.stackedZoom <= 1.0f)) g_cfg.stackedZoom = 0.55f;
    GetPrivateProfileStringA("coop", "split_hud_scale", "0.7", buf, sizeof(buf), path);
    if (char* comma = strchr(buf, ',')) *comma = '.';
    g_cfg.stackedHud = (float)atof(buf);
    if (!(g_cfg.stackedHud >= 0.3f && g_cfg.stackedHud <= 1.0f)) g_cfg.stackedHud = 0.7f;
    g_cfg.p2MenuHide = GetPrivateProfileIntA("coop", "p2_menu_hide", 1, path);
    g_cfg.p2MenuX = GetPrivateProfileIntA("coop", "p2_menu_x", 0, path);
    g_cfg.p2MenuY = GetPrivateProfileIntA("coop", "p2_menu_y", -162, path);
    g_cfg.effectGuard = GetPrivateProfileIntA("coop", "effect_guard", 1, path) != 0;
    g_cfg.lowHpBeep = GetPrivateProfileIntA("coop", "low_hp_beep", 0, path) != 0;
    g_cfg.p2GaugeX = GetPrivateProfileIntA("coop", "p2_gauge_x", -230, path);
    // a size such as 0.7 (0,7 works too); anything that isn't a sensible size = the default
    GetPrivateProfileStringA("coop", "p2_gauge_scale", "0.6", buf, sizeof(buf), path);
    if (char* comma = strchr(buf, ',')) *comma = '.';
    g_cfg.p2GaugeScale = (float)atof(buf);
    if (!(g_cfg.p2GaugeScale >= 0.3f && g_cfg.p2GaugeScale <= 1.5f)) g_cfg.p2GaugeScale = 0.6f;
    g_cfg.p2Sync = GetPrivateProfileIntA("coop", "p2_sync", 1, path) != 0;
    g_cfg.p2Revive = GetPrivateProfileIntA("coop", "p2_revive", 1, path) != 0;
    g_cfg.p2ReviveSec = GetPrivateProfileIntA("coop", "p2_revive_sec", 15, path);
    g_cfg.shareHeals = GetPrivateProfileIntA("coop", "share_heals", 1, path) != 0;
    g_cfg.p2Look = GetPrivateProfileIntA("coop", "p2_look", 0, path);
    g_cfg.p2BookPage = GetPrivateProfileIntA("coop", "p2_book_page", 0, path);
    g_cfg.p2Marker = GetPrivateProfileIntA("coop", "p2_marker", 1, path) != 0;
    g_cfg.p2MarkerSize = GetPrivateProfileIntA("coop", "p2_marker_size", 60, path);
    if (g_cfg.p2MarkerSize < 20 || g_cfg.p2MarkerSize > 200) g_cfg.p2MarkerSize = 60;
    // player 2's voice folder: relative to the game folder, or a full path; empty turns it off
    char voiceDir[MAX_PATH];
    GetPrivateProfileStringA("coop", "p2_voice", "p2-voice", voiceDir, sizeof(voiceDir), path);
    if (!voiceDir[0] || strchr(voiceDir, ':')) {
        strcpy_s(g_cfg.p2Voice, voiceDir);
    } else {
        char* slash = strrchr(path, '\\');
        if (!slash || _snprintf_s(g_cfg.p2Voice, _TRUNCATE, "%.*s\\%s", (int)(slash - path), path, voiceDir) < 0) g_cfg.p2Voice[0] = 0;
    }
    g_cfg.bothForms = GetPrivateProfileIntA("coop", "both_forms", 0, path);
    g_cfg.p2Always = GetPrivateProfileIntA("coop", "p2_always", 1, path) != 0;
    g_cfg.healProbe = GetPrivateProfileIntA("coop", "heal_probe", 0, path);
}

}  // namespace kc
