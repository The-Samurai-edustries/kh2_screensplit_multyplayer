// E-Dustries: player 2's own battle voice.
//
// The game keeps three voice files for the party (slots at 0x142a244a8: flags, voice id, area number), one per
// character: both Soras share Sora's. A character's VOICE object (object +0xd78) only holds a bank number (+0x20) that
// it hands to the sound driver with the line number, and the driver looks banks up by number in a linked list. Player 2
// therefore gets a bank of its own, outside the three slots: nobody loses a voice, and joining in the middle of an area
// works too.
//
// The files are battle voice files with the game's own names (<world>0_sora.win32.scd), because the line numbers
// differ per world. They are read from [coop] p2_voice, a folder next to the game exe: directly in it, or in
// voice/us/battle inside it (the layout of a voice mod). A world without a file keeps Sora's voice.
//
// The driver copies the file on a worker thread and then runs the queue entry's callback. That callback is SetEvent,
// so no code of this DLL is referenced by the queue and a core reload in between is harmless.
#include "modules.h"
#include "game.h"
#include <cstdio>
#include <cstdlib>

using namespace kc;

namespace voice {

static const int kBank = 0x5a;                      // the game uses 0..2 for voices
static const uintptr_t kWorldId = 0x140717008;      // current world (byte)
static const uintptr_t kSlots = 0x142a244a8;        // 3 x {flags, voice id, area number}
static const uintptr_t kQueueFree = 0x140728e40;    // free entries of the sound driver's load queue
static const size_t kVoice = 0xd78;                 // VOICE: +8 active, +0x20 bank
static const int kSoraVoice = 1;

static uint8_t* g_data;          // file being copied by the driver
static HANDLE g_copied;          // set by the driver when it is done with g_data
static bool g_loading, g_ready;
static int g_key = -1;           // world and number that g_ready / the last attempt belongs to

static uint8_t* ReadVoiceFile(const char* file, uint32_t& size) {
    FILE* f = nullptr;
    if (fopen_s(&f, file, "rb") || !f) return nullptr;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* d = n > 0x60 && n < 0x400000 ? static_cast<uint8_t*>(malloc(n)) : nullptr;
    bool ok = d && fread(d, 1, n, f) == (size_t)n && memcmp(d, "SEDBSSCF", 8) == 0;
    fclose(f);
    if (!ok) {
        Log("voz P2: %s no es un archivo de voz valido", file);
        free(d);
        return nullptr;
    }
    size = (uint32_t)n;
    return d;
}

static int AreaNumber() {
    for (int i = 0; i < 3; i++) {
        const int32_t* s = &Global<int32_t>(kSlots + i * 12);
        if (s[1] == kSoraVoice) return s[2];
    }
    return 0;
}

static void Load(int world, int number) {
    const char* name = GameFn<const char* (*)(int)>(0x1401531f0)(world);
    if (!name || !Readable(name, 3)) return;
    char file[MAX_PATH];
    uint32_t size = 0;
    for (const char* sub : {"", "voice\\us\\battle\\"}) {
        if (_snprintf_s(file, _TRUNCATE, "%s\\%s%.2s%d_sora.win32.scd", g_cfg.p2Voice, sub, name, number) < 0) continue;
        if ((g_data = ReadVoiceFile(file, size)) != nullptr) break;
    }
    if (!g_data) {
        Log("voz P2: sin archivo para %.2s%d, voz de Sora", name, number);
        return;
    }
    ResetEvent(g_copied);
    // SndLoadVoiceBank(bank, data, size, callback, callback argument)
    GameFn<void (*)(int, void*, uint32_t, void*, void*)>(0x1401df0e0)(
        kBank, g_data, size, reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetEvent")), g_copied);
    g_loading = true;
    Log("voz P2: cargando %.2s%d (%u bytes)", name, number, size);
}

void Frame() {
    if (!g_cfg.p2Voice[0] || !g_copied) return;
    if (g_loading) {
        if (WaitForSingleObject(g_copied, 0) != WAIT_OBJECT_0) return;
        free(g_data);
        g_data = nullptr;
        g_loading = false;
        g_ready = true;
        Log("voz P2: lista");
    }
    uintptr_t p2 = party::P2Sora();
    if (!p2 || p2 == kh2::Player()) return;
    int world = Global<uint8_t>(kWorldId), number = AreaNumber();
    int key = world << 8 | (number & 0xff);
    if (key != g_key && Global<int32_t>(kQueueFree) > 4) {
        g_key = key;
        g_ready = false;
        Load(world, number);
    }
    uintptr_t v = p2 + kVoice;
    if (Field<int32_t>(v, 8) != 1) return;   // the object has no voice at all
    int bank = g_ready ? kBank : GameFn<int (*)(int)>(0x1403cda70)(kSoraVoice);
    if (bank >= 0) Field<int32_t>(v, 0x20) = bank;
}

bool Install() {
    g_copied = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    return CheckBytes(0x1401df0e0, "4883ec38488b44246048894424284c89")    // SndLoadVoiceBank
        && CheckBytes(0x1403cda70, "33d2488d05336a65024c8d05506a6502")    // VoiceSlotOf(voice id)
        && CheckBytes(0x1403ce570, "448b49188b4920e994f9e0ffcccccccc")    // VOICE::Play: bank = +0x20
        && CheckBytes(0x1401531f0, "4863c1488d0d16405c00488b04c1c3cc");   // WorldName
}

// The bank stays with the driver (it owns its copy). A copy still in progress keeps its buffer and event.
void Shutdown() {
    if (g_loading && WaitForSingleObject(g_copied, 500) != WAIT_OBJECT_0) return;
    free(g_data);
    g_data = nullptr;
    if (g_copied) CloseHandle(g_copied);
    g_copied = nullptr;
}

}  // namespace voice
