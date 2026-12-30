// KH2-Coop core: hot-reloadable DLL loaded by the dinput8.dll loader (see loader.cpp).
// Wires the modules together: each installs its hooks; RenderPrep (start of the render task list, once
// per frame on the game thread) drives their per-frame ticks.
#include "modules.h"
#include "game.h"
#include "MinHook.h"

using namespace kc;

#define KH2COOP_VERSION "0.47-edustries.55"

using VoidFn = void (*)();
static VoidFn o_RenderPrep;

static void h_RenderPrep() {
    g_frame++;
    input::Frame();       // poll player 2
    party::Frame();       // second Sora: discovery, repair, live swap on join/leave
    friendctl::Frame();   // Goofy under player 2 (when there is no second Sora)
    hud::Frame();         // player 2 gauge
    marker::Frame();      // off-screen marker for player 2
    voice::Frame();       // player 2's battle voice
    forms::Frame();       // file memory for both players' Drive forms
    debugtools::Frame();
    boss::Frame();        // boss picker (only when its window started the game)
    split::Frame();       // split-screen toggle / keep-alive (must run before the engine's RenderPrep)
    o_RenderPrep();
}

extern "C" __declspec(dllexport) bool CoreInit(LogFn log) {
    Log = log;
    g_base = (uintptr_t)GetModuleHandleW(nullptr);
    LoadConfig();
#ifdef KH2COOP_DEBUG
    Log("KH2-Coop core v" KH2COOP_VERSION " (debug)  base=%llx", (unsigned long long)g_base);
#else
    Log("KH2-Coop core v" KH2COOP_VERSION "  base=%llx", (unsigned long long)g_base);
#endif
    if (MH_Initialize() != MH_OK) { Log("MH_Initialize fallo"); return false; }
    bool ok = Hook("RenderPrep", 0x14016fe70, "40534883ec20488b0dc3d59400e8ee80", (void*)h_RenderPrep, (void**)&o_RenderPrep)
           && CheckBytes(0x1404ad270, "85c9750333c0c3e974010000cccccccc")   // HandleToPtr (engine codec)
           && CheckBytes(0x1404ad240, "40534883ec20488bd94885c9750833c0")   // PtrToHandle
           && split::Install()
           && input::Install()
           && looks::Install()
           && party::Install()
           && friendctl::Install()
           && hud::Install()
           && marker::Install()
           && voice::Install()
           && forms::Install()
           && cmdmenu::Install()
           && magic::Install()
           && boss::Install()
           && debugtools::Install();
    if (!ok || MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        Log("no se activan los hooks (version del juego distinta o fallo de MinHook)");
        MH_Uninitialize();
        return false;
    }
    Log("listo. pantalla dividida: tecla %d, jugador 2 como Sora: %d", g_cfg.keySplit, g_cfg.secondSora);
    Log("E-Dustries: split_auto=%d split_layout=%d/%.2f/%.2f p2_menu_hide=%d effect_guard=%d low_hp_beep=%d p2_gauge_x=%d p2_gauge_scale=%.2f heal_probe=%d p2_sync=%d p2_revive=%d/%ds share_heals=%d p2_look=%d p2_book_page=%d p2_marker=%d/%d p2_voice=%d both_forms=%d p2_always=%d",
        g_cfg.splitAuto, g_cfg.splitLayout, g_cfg.stackedZoom, g_cfg.stackedHud, g_cfg.p2MenuHide, g_cfg.effectGuard, g_cfg.lowHpBeep, g_cfg.p2GaugeX, g_cfg.p2GaugeScale, g_cfg.healProbe, g_cfg.p2Sync, g_cfg.p2Revive, g_cfg.p2ReviveSec, g_cfg.shareHeals, g_cfg.p2Look, g_cfg.p2BookPage, g_cfg.p2Marker, g_cfg.p2MarkerSize, g_cfg.p2Voice[0] != 0, g_cfg.bothForms, g_cfg.p2Always);
    return true;
}

extern "C" __declspec(dllexport) void CoreShutdown() {
    party::Shutdown();            // player 2 leaves (second Sora back to Goofy) on the game thread
    split::Shutdown();            // ends the dual-camera mode on the game thread
    input::Shutdown();
    hud::Shutdown();
    marker::Shutdown();
    voice::Shutdown();
    forms::Shutdown();
    MH_DisableHook(MH_ALL_HOOKS);
    debugtools::Shutdown();
    split::ShutdownAfterHooks();
    Sleep(100);                   // let in-flight detours return
    MH_Uninitialize();
    Log("core apagado");
}
