// E-Dustries: a bigger file memory. [coop] cache_mb: 0 = the game's own 30 MB block, 64..224 = a new block of that size.
//
// The game keeps nearly all its files in a fixed array inside the exe (0x140bf33c0, 30 MB). Its start is written in two
// instructions (the packer and the free-space count), its end in one variable. The loader changes these three before the
// game's own code runs: startup already takes permanent pieces off the top, so later would be too late.
// Limits: the start has to be within 2 GB of the exe, and the game packs addresses into 32 bits with a table of 64
// windows of 32 MB for everything together, so the block starts on a window boundary and stays well below that.
// Used by the loader (Move), the core (Start, Bytes, WindowsUsed) and the dump tests.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace filecache {

constexpr uintptr_t kImageSize = 0x2c2b000;
constexpr uintptr_t kPackerLea = 0x39d719, kFreeLea = 0x39dac1;     // lea r14 / lea rdi,[start]
constexpr uintptr_t kEndVar = 0x749740;
constexpr uintptr_t kOwnStart = 0xbf33c0, kOwnEnd = 0x29f33c0;
constexpr uintptr_t kWindows = 0x2b0d720;                           // 64 x 8 bytes, -1 = not used yet
constexpr uintptr_t kWindow = 0x2000000;
constexpr int kMinMb = 64, kMaxMb = 224;

inline uintptr_t LeaTarget(uintptr_t at) { return at + 7 + *reinterpret_cast<const int32_t*>(at + 3); }

// Where the file memory starts now, moved or not.
inline uintptr_t Start(uintptr_t base) { return LeaTarget(base + kPackerLea); }

// Its whole size, with what the game took off the top at startup.
inline uint64_t Bytes(uintptr_t base) {
    uintptr_t start = Start(base);
    if (start == base + kOwnStart) return kOwnEnd - kOwnStart;
    MEMORY_BASIC_INFORMATION m{};
    return VirtualQuery(reinterpret_cast<void*>(start), &m, sizeof(m)) ? m.RegionSize : 0;
}

inline int WindowsUsed(uintptr_t base) {
    int n = 0;
    for (int i = 0; i < 64; i++) {
        uint64_t w = reinterpret_cast<const uint64_t*>(base + kWindows)[i];
        n += w != ~0ull && w != 0;
    }
    return n;
}

inline void* TryAt(uintptr_t at, size_t size) {
    MEMORY_BASIC_INFORMATION m{};
    if (!VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof(m)) || m.State != MEM_FREE) return nullptr;
    if (reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize < at + size) return nullptr;
    return VirtualAlloc(reinterpret_cast<void*>(at), size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

inline void* AllocNear(uintptr_t base, size_t size) {
    constexpr uintptr_t kReach = 0x70000000;    // under 2 GB, whichever end of the exe is looked at
    uintptr_t up = (base + kImageSize + kWindow - 1) & ~(kWindow - 1), down = (base & ~(kWindow - 1)) - size;
    for (uintptr_t d = 0; d + size <= kReach; d += kWindow) {
        if (void* p = TryAt(up + d, size)) return p;
        if (down > d && down - d >= kWindow)
            if (void* p = TryAt(down - d, size)) return p;
    }
    return nullptr;
}

// Gives the game a block of mb megabytes. Returns nullptr when done, else why not; then nothing has been changed.
inline const char* Move(uintptr_t base, int mb) {
    if (mb < kMinMb || mb > kMaxMb) return "size not between 64 and 224";
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return "not an exe";
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->OptionalHeader.SizeOfImage != kImageSize) return "not KINGDOM HEARTS II, or another version of it";
    const uintptr_t a = base + kPackerLea, b = base + kFreeLea;
    uintptr_t* end = reinterpret_cast<uintptr_t*>(base + kEndVar);
    if (memcmp(reinterpret_cast<void*>(a), "\x4c\x8d\x35", 3) || LeaTarget(a) != base + kOwnStart) return "start (packer) is not what was expected";
    if (memcmp(reinterpret_cast<void*>(b), "\x48\x8d\x3d", 3) || LeaTarget(b) != base + kOwnStart) return "start (free space) is not what was expected";
    if (*end != base + kOwnEnd) return "end is not what was expected";

    const size_t size = (static_cast<size_t>(mb) << 20) & ~(kWindow - 1);
    void* block = AllocNear(base, size);
    if (!block) return "no free addresses close enough to the game";
    const uintptr_t start = reinterpret_cast<uintptr_t>(block);
    const int64_t da = static_cast<int64_t>(start - (a + 7)), db = static_cast<int64_t>(start - (b + 7));
    DWORD old = 0, back = 0;
    const size_t span = kFreeLea + 7 - kPackerLea;
    if (da != static_cast<int32_t>(da) || db != static_cast<int32_t>(db)
        || !VirtualProtect(reinterpret_cast<void*>(a), span, PAGE_EXECUTE_READWRITE, &old)) {
        VirtualFree(block, 0, MEM_RELEASE);
        return "the game's code can't be changed";
    }
    *reinterpret_cast<int32_t*>(a + 3) = static_cast<int32_t>(da);
    *reinterpret_cast<int32_t*>(b + 3) = static_cast<int32_t>(db);
    *end = start + size;
    VirtualProtect(reinterpret_cast<void*>(a), span, old, &back);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(a), span);
    return nullptr;
}

}  // namespace filecache
