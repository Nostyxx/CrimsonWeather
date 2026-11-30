#include "pch.h"
#include "runtime_shared.h"
#include "hook_chain.h"

// AOB scan and hook installation
#if defined(CW_VERBOSE_AOB) || defined(CW_DEV_BUILD)
#define CW_AOB_VERBOSE_LOG(...) Log(__VA_ARGS__)
#else
#define CW_AOB_VERBOSE_LOG(...) do {} while (0)
#endif

#if defined(CW_WIND_ONLY)
static bool EnableWeatherTickHook() { return false; }
static bool EnableIntensityHooks() { return true; }
static bool EnableWindHooks() { return false; }
static bool EnableSceneFrameHook() { return false; }
static bool EnableRegionHook() { return false; }
static bool EnableGameTimeHooks() { return false; }
static bool DevLaunchOptionIsFullProfile() { return false; }
#else
#if defined(CW_DEV_BUILD)
static DevLaunchOption ActiveDevLaunchOption() {
    return g_devLaunchOption.load();
}

static bool DevLaunchOptionIsFullProfile() {
    return ActiveDevLaunchOption() == DevLaunchOption::Full;
}

static bool EnableWeatherTickHook() {
    const DevLaunchOption option = ActiveDevLaunchOption();
    return option == DevLaunchOption::Full || option == DevLaunchOption::WeatherTickHook;
}

static bool EnableIntensityHooks() {
    const DevLaunchOption option = ActiveDevLaunchOption();
    return option == DevLaunchOption::Full || option == DevLaunchOption::IntensityHooks;
}

static bool EnableWindHooks() {
    const DevLaunchOption option = ActiveDevLaunchOption();
    return option == DevLaunchOption::Full || option == DevLaunchOption::WindHooks;
}

static bool EnableSceneFrameHook() {
    const DevLaunchOption option = ActiveDevLaunchOption();
    return option == DevLaunchOption::Full || option == DevLaunchOption::FrameHooks;
}

static bool EnableRegionHook() {
    const DevLaunchOption option = ActiveDevLaunchOption();
    return option == DevLaunchOption::Full || option == DevLaunchOption::RegionHook;
}

static bool EnableGameTimeHooks() {
    return ActiveDevLaunchOption() == DevLaunchOption::Full;
}

#else
static bool EnableWeatherTickHook() { return true; }
static bool EnableIntensityHooks() { return true; }
static bool EnableWindHooks() { return true; }
static bool EnableSceneFrameHook() { return true; }
static bool EnableRegionHook() { return true; }
static bool EnableGameTimeHooks() { return true; }
static bool DevLaunchOptionIsFullProfile() { return true; }
#endif
#endif

static bool PatchPointerSlot(void** slot, void* value);

const char* RuntimeHookLabel(RuntimeHookId id) {
    switch (id) {
    case RuntimeHookId::WeatherTick: return "WeatherTick";
    case RuntimeHookId::WeatherCompose: return "WeatherCompose";
    case RuntimeHookId::GetSnowIntensity: return "GetSnowIntensity";
    case RuntimeHookId::GetDustIntensity: return "GetDustIntensity";
    case RuntimeHookId::ProcessWindState: return "ProcessWindState";
    case RuntimeHookId::WindPack: return "WindPack";
    case RuntimeHookId::SceneFrameUpdate: return "SceneFrameUpdate";
    case RuntimeHookId::MinimapRegionLabels: return "MinimapRegionLabels";
    case RuntimeHookId::MinimapGameTimeUpdate: return "MinimapGameTimeUpdate";
    case RuntimeHookId::GameTimeGetter: return "GameTimeGetter";
    default: return "Unknown";
    }
}

static const char* RuntimeHookKind(RuntimeHookId id) {
    switch (id) {
    case RuntimeHookId::WeatherTick: return "Core tick";
    case RuntimeHookId::WeatherCompose: return "Weather table";
    case RuntimeHookId::GetSnowIntensity:
    case RuntimeHookId::GetDustIntensity:
        return "Intensity";
    case RuntimeHookId::ProcessWindState:
    case RuntimeHookId::WindPack:
        return "Wind/cloud";
    case RuntimeHookId::SceneFrameUpdate:
        return "Frame";
    case RuntimeHookId::MinimapRegionLabels:
        return "Region";
    case RuntimeHookId::MinimapGameTimeUpdate:
        return "HUD time";
    case RuntimeHookId::GameTimeGetter:
        return "Game time";
    default:
        return "";
    }
}

RuntimeHookId RuntimeHookIdFromName(const char* name) {
    if (!name || !name[0]) {
        return RuntimeHookId::Count;
    }
    for (size_t i = 0; i < static_cast<size_t>(RuntimeHookId::Count); ++i) {
        const auto id = static_cast<RuntimeHookId>(i);
        if (_stricmp(name, RuntimeHookLabel(id)) == 0) {
            return id;
        }
    }
    return RuntimeHookId::Count;
}

void ResetRuntimeHookControls() {
    for (auto& entry : g_runtimeHookControls) {
        entry.target = nullptr;
        entry.detour = nullptr;
        entry.pointerSlot = nullptr;
        entry.original = nullptr;
        entry.installed.store(false);
        entry.enabled.store(false);
        entry.pointerPatch.store(false);
    }
}

void RegisterRuntimeMinHook(RuntimeHookId id, void* target, void* detour) {
    if (id == RuntimeHookId::Count) {
        return;
    }
    auto& entry = g_runtimeHookControls[static_cast<size_t>(id)];
    entry.target = target;
    entry.detour = detour;
    entry.pointerSlot = nullptr;
    entry.original = nullptr;
    entry.pointerPatch.store(false);
    entry.installed.store(target != nullptr);
    entry.enabled.store(target != nullptr);
}

void RegisterRuntimePointerHook(RuntimeHookId id, void* target, void* detour, void** slot, void* original) {
    if (id == RuntimeHookId::Count) {
        return;
    }
    auto& entry = g_runtimeHookControls[static_cast<size_t>(id)];
    entry.target = target;
    entry.detour = detour;
    entry.pointerSlot = slot;
    entry.original = original;
    entry.pointerPatch.store(true);
    entry.installed.store(slot != nullptr && original != nullptr && detour != nullptr);
    entry.enabled.store(slot != nullptr && original != nullptr && detour != nullptr);
}

size_t GetRuntimeHookStatusEntries(RuntimeHookStatusEntry* outEntries, size_t maxEntries) {
    if (!outEntries || maxEntries == 0) {
        return 0;
    }
    size_t count = 0;
    for (size_t i = 0; i < static_cast<size_t>(RuntimeHookId::Count) && count < maxEntries; ++i) {
        const auto id = static_cast<RuntimeHookId>(i);
        const auto& control = g_runtimeHookControls[i];
        outEntries[count++] = RuntimeHookStatusEntry{
            id,
            RuntimeHookLabel(id),
            RuntimeHookKind(id),
            control.pointerPatch.load() ? reinterpret_cast<void*>(control.pointerSlot) : control.target,
            control.installed.load(),
            control.enabled.load(),
            control.pointerPatch.load()
        };
    }
    return count;
}

bool RuntimeHookEnabled(RuntimeHookId id) {
    if (id == RuntimeHookId::Count) {
        return false;
    }
    const auto& entry = g_runtimeHookControls[static_cast<size_t>(id)];
    return entry.installed.load() && entry.enabled.load();
}

static int HexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool ParsePattern(const char* pattern, uint8_t* bytes, uint8_t* mask, size_t& len) {
    len = 0;
    if (!pattern || !bytes || !mask) return false;

    const char* p = pattern;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;

        if (p[0] == '?' && p[1] == '?') {
            bytes[len] = 0;
            mask[len] = 0;
            ++len;
            p += 2;
            continue;
        }

        const int hi = HexNibble(p[0]);
        const int lo = HexNibble(p[1]);
        if (hi < 0 || lo < 0) return false;

        bytes[len] = static_cast<uint8_t>((hi << 4) | lo);
        mask[len] = 0xFF;
        ++len;
        p += 2;
    }

    return len > 0;
}

static bool ReadBytesSafe(uintptr_t addr, uint8_t* out, size_t n);
static bool IsWritableAddress(uintptr_t addr, size_t bytes);
uintptr_t FindFunctionStartViaUnwind(uintptr_t pc);
static size_t FindCallsitesTo(uintptr_t target, uintptr_t* out, size_t cap);
static uintptr_t ReadCall(uintptr_t address);

static uintptr_t ScanModule(const char*pat){
    uint8_t bytes[256],mask[256];size_t len=0;
    if(!ParsePattern(pat,bytes,mask,len))return 0;
    auto*hMod=reinterpret_cast<uint8_t*>(GetModuleHandleA(nullptr));
    auto*dos=reinterpret_cast<IMAGE_DOS_HEADER*>(hMod);
    auto*nt=reinterpret_cast<IMAGE_NT_HEADERS*>(hMod+dos->e_lfanew);
    auto*sec=IMAGE_FIRST_SECTION(nt);
    for(int i=0;i<nt->FileHeader.NumberOfSections;i++,sec++){
        if(!(sec->Characteristics&IMAGE_SCN_MEM_EXECUTE))continue;
        uintptr_t base=reinterpret_cast<uintptr_t>(hMod)+sec->VirtualAddress;
        auto*mem=reinterpret_cast<const uint8_t*>(base);
        size_t sz=sec->Misc.VirtualSize;
        for(size_t j=0;j<=sz-len;j++){
            bool ok=true;for(size_t k=0;k<len;k++)if(mask[k]&&mem[j+k]!=bytes[k]){ok=false;break;}
            if(ok)return base+j;}
    }return 0;}

static uintptr_t ScanModuleUnique(const char* pattern, size_t& matchCount) {
    matchCount = 0;
    uint8_t bytes[256] = {};
    uint8_t mask[256] = {};
    size_t len = 0;
    if (!ParsePattern(pattern, bytes, mask, len)) return 0;

    auto* hMod = reinterpret_cast<uint8_t*>(GetModuleHandleA(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(hMod);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(hMod + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    uintptr_t onlyMatch = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        const size_t size = sec->Misc.VirtualSize;
        if (size < len) continue;
        const uintptr_t base = reinterpret_cast<uintptr_t>(hMod) + sec->VirtualAddress;
        const auto* mem = reinterpret_cast<const uint8_t*>(base);
        for (size_t j = 0; j <= size - len; ++j) {
            bool matches = true;
            for (size_t k = 0; k < len; ++k) {
                if (mask[k] && mem[j + k] != bytes[k]) {
                    matches = false;
                    break;
                }
            }
            if (!matches) continue;
            onlyMatch = base + j;
            ++matchCount;
            if (matchCount > 1) return 0;
        }
    }
    return onlyMatch;
}

static bool LooksLikeWeatherCompose(uintptr_t address) {
    uint8_t code[0x580] = {};
    if (!ReadBytesSafe(address, code, sizeof(code))) return false;

    for (size_t i = 0; i + 4 < sizeof(code); ++i) {
        bool parentLoad = false;
        size_t loadLength = 0;
        // The weather state is in rdi (pre-DLC) or rsi (DLC 1.0.0.3392).
        if (g_weatherNodeContainerOffset >= INT8_MIN && g_weatherNodeContainerOffset <= INT8_MAX &&
            code[i] == 0x48 && code[i + 1] == 0x8B && (code[i + 2] == 0x47 || code[i + 2] == 0x46) &&
            static_cast<int8_t>(code[i + 3]) == g_weatherNodeContainerOffset) {
            parentLoad = true;
            loadLength = 4;
        } else if (i + 7 <= sizeof(code) &&
                   code[i] == 0x48 && code[i + 1] == 0x8B && (code[i + 2] == 0x87 || code[i + 2] == 0x86) &&
                   *reinterpret_cast<const int32_t*>(code + i + 3) == g_weatherNodeContainerOffset) {
            parentLoad = true;
            loadLength = 7;
        }
        if (!parentLoad) continue;

        const size_t end = min(sizeof(code), i + loadLength + 0x30);
        for (size_t j = i + loadLength; j + 6 <= end; ++j) {
            if (code[j] == 0xFF && code[j + 1] == 0x90 &&
                *reinterpret_cast<const uint32_t*>(code + j + 2) == 0x160) {
                return true;
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Seasons of Pywel compatibility
//
// Seasons.asi hooks the same weather update function as our WeatherCompose
// hook (the function that calls the compositor), replacing its first
// instruction with a jump. When Seasons is loaded, that jump is accepted if it
// leads into Seasons.asi, and our hook is installed on top of it: the game's
// weather, then Seasons' season weather, then our overrides. Seasons only
// hooks the function if it still has the game's original bytes, so we wait
// for its hook before installing ours. Without Seasons nothing here runs.
// ---------------------------------------------------------------------------
struct LoadedModuleRange {
    uintptr_t base = 0;
    size_t size = 0;
};

static LoadedModuleRange SeasonsOfPywelModule() {
    const HMODULE module = GetModuleHandleW(L"Seasons.asi");
    if (!module) return {};
    const auto base = reinterpret_cast<uintptr_t>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    return { base, nt->OptionalHeader.SizeOfImage };
}

static bool IsSeasonsOfPywelHook(uintptr_t function) {
    const LoadedModuleRange seasons = SeasonsOfPywelModule();
    const auto read = [](uintptr_t address, void* out, size_t size) {
        return ReadBytesSafe(address, static_cast<uint8_t*>(out), size);
    };
    return HookJumpLeadsInto(function, seasons.base, seasons.size, read);
}

static void DetectSeasonsOfPywel() {
    const bool detected = SeasonsOfPywelModule().base != 0;
    g_seasonsOfPywelDetected.store(detected);
    if (detected) Log("[startup] compatibility: Seasons of Pywel detected; sharing the weather update hook\n");
}

// Waits (up to kSeasonsHookWaitMs) until Seasons of Pywel has hooked
// `function`, so that our hook goes on top of its hook and not the other way round.
static void WaitForSeasonsOfPywelHook(uintptr_t function) {
    constexpr DWORD kSeasonsHookWaitMs = 15000;
    constexpr DWORD kPollMs = 250;
    for (DWORD waited = 0;; waited += kPollMs) {
        if (IsSeasonsOfPywelHook(function)) {
            Log("[startup] compatibility: Seasons of Pywel hook found after %lu ms; installing ours on top\n", waited);
            return;
        }
        if (waited >= kSeasonsHookWaitMs || CrimsonWeatherShutdownRequested()) break;
        Sleep(kPollMs);
    }
    Log("[W] compatibility: Seasons of Pywel did not hook the weather update within %lu ms; "
        "hooking it normally (Seasons' season weather stays off)\n", kSeasonsHookWaitMs);
}

static bool LooksLikeWeatherComposeCaller(uintptr_t caller, uintptr_t compositor) {
    uint8_t code[0x80] = {};
    if (!ReadBytesSafe(caller, code, sizeof(code))) return false;
    // Pre-DLC: mov [rsp+10h],rbx; push rbp; push rsi; push rdi
    // DLC 1.0.0.3392: mov rax,rsp; push rbx; push rbp; push rsi; push rdi
    const bool oldTail = code[5] == 0x55 && code[6] == 0x56 && code[7] == 0x57;
    const bool dlcTail = code[5] == 0x56 && code[6] == 0x57;
    const bool oldStart = code[0] == 0x48 && code[1] == 0x89 && code[2] == 0x5C && code[3] == 0x24 && oldTail;
    const bool dlcStart = code[0] == 0x48 && code[1] == 0x8B && code[2] == 0xC4 && code[3] == 0x53 &&
        code[4] == 0x55 && dlcTail;
    const bool originalStart = oldStart || dlcStart;
    // Bytes 0-4 hold Seasons' jump when it hooked first; the rest is the game's.
    const bool seasonsHookStart = !originalStart && (oldTail || dlcTail) &&
        g_seasonsOfPywelDetected.load() && IsSeasonsOfPywelHook(caller);
    if (!originalStart && !seasonsHookStart) {
        return false;
    }

    for (size_t i = 0; i + 5 <= sizeof(code); ++i) {
        if (code[i] != 0xE8 || ReadCall(caller + i) != compositor) continue;
        const size_t end = min(sizeof(code), i + 0x28);
        for (size_t j = i + 5; j + 8 <= end; ++j) {
            if (code[j] == 0x48 && code[j + 1] == 0x8B && code[j + 2] == 0x46 &&
                static_cast<int8_t>(code[j + 3]) == g_weatherNodeContainerOffset &&
                code[j + 4] == 0x48 && code[j + 5] == 0x8D &&
                code[j + 6] == 0x48 && code[j + 7] == g_weatherTableSlotOffset) {
                return true;
            }
        }
    }
    return false;
}

#if defined(CW_DEV_BUILD)
static uintptr_t g_devCompositor = 0;
static uintptr_t g_devCompositorCallsite = 0;
#endif

static uintptr_t ResolveWeatherCompose() {
    size_t matches = 0;
    uintptr_t address = ScanModuleUnique(
        "48 8B C4 C5 FA 11 48 10 48 89 48 08 55 53 56 57 "
        "41 54 41 55 41 56 41 57 48 8D 6C 24 88 48 81 EC",
        matches);
    if (!address) {
        // DLC 1.0.0.3392: larger frame, lea rbp,[rax-disp32].
        address = ScanModuleUnique(
            "48 8B C4 C5 FA 11 48 10 48 89 48 08 55 53 56 57 "
            "41 54 41 55 41 56 41 57 48 8D A8 ?? FF FF FF 48 81 EC",
            matches);
    }
    if (!address) {
        Log("[W] WeatherCompose signature expected one match, found %zu\n", matches);
        return 0;
    }
    if (!LooksLikeWeatherCompose(address)) {
        Log("[W] WeatherCompose semantic validation failed at %p\n", reinterpret_cast<void*>(address));
        return 0;
    }

    uintptr_t callsites[4] = {};
    const size_t callsiteCount = FindCallsitesTo(address, callsites, std::size(callsites));
    if (callsiteCount != 1) {
        Log("[W] WeatherCompose expected one native caller, found %zu\n", callsiteCount);
        return 0;
    }
#if defined(CW_DEV_BUILD)
    g_devCompositor = address;
    g_devCompositorCallsite = callsites[0];
#endif
    const uintptr_t caller = FindFunctionStartViaUnwind(callsites[0]);
    if (caller && g_seasonsOfPywelDetected.load()) WaitForSeasonsOfPywelHook(caller);
    if (!caller || !LooksLikeWeatherComposeCaller(caller, address)) {
        Log("[W] WeatherCompose caller validation failed call=%p entry=%p\n",
            reinterpret_cast<void*>(callsites[0]), reinterpret_cast<void*>(caller));
        return 0;
    }
    CW_AOB_VERBOSE_LOG("[AOB] WeatherCompose compositor=%p caller=%p call=%p\n",
        reinterpret_cast<void*>(address), reinterpret_cast<void*>(caller),
        reinterpret_cast<void*>(callsites[0]));
    return caller;
}

static uintptr_t ReadCall(uintptr_t a){
    if(*reinterpret_cast<uint8_t*>(a)!=0xE8)return 0;
    return a+5+*reinterpret_cast<int32_t*>(a+1);}
static uintptr_t ReadFirstDirectCallInRange(uintptr_t start, size_t offset, size_t len) {
    for (size_t i = offset; i + 5 <= len; ++i) {
        const uintptr_t site = start + i;
        if (*reinterpret_cast<uint8_t*>(site) != 0xE8) {
            continue;
        }
        const uintptr_t target = ReadCall(site);
        if (target) {
            return target;
        }
    }
    return 0;
}
static uintptr_t ReadRIP7(uintptr_t a){
    return a+7+*reinterpret_cast<int32_t*>(a+3);}
static uintptr_t ReadRIP6(uintptr_t a){
    return a+6+*reinterpret_cast<int32_t*>(a+2);}

static bool DiscoverGameClockLayout(uintptr_t getter) {
    g_addrGameClockSnapshotPrimary = 0;
    g_addrGameClockSnapshotTls = 0;
    g_gameClockTlsFlagOffset = 0;
    g_gameClockFieldStorageOffset = 0;
    g_gameClockFieldEnabledOffset = 0;
    if (!getter) return false;

    uint8_t code[0x100] = {};
    if (!ReadBytesSafe(getter, code, sizeof(code))) return false;

    uintptr_t snapshotLoads[2] = {};
    size_t snapshotCount = 0;
    for (size_t i = 0; i + 8 <= sizeof(code); ++i) {
        if (!g_gameClockTlsFlagOffset && i + 12 <= sizeof(code) &&
            code[i] == 0xBA &&
            code[i + 5] == 0x48 && code[i + 6] == 0x8B && code[i + 7] == 0x08 &&
            code[i + 8] == 0x0F && code[i + 9] == 0xB6 &&
            code[i + 10] == 0x04 && code[i + 11] == 0x0A) {
            g_gameClockTlsFlagOffset = *reinterpret_cast<const uint32_t*>(code + i + 1);
        }
        if (!g_gameClockFieldEnabledOffset && i + 7 <= sizeof(code) &&
            code[i] == 0x80 && code[i + 1] == 0xBB && code[i + 6] == 0x00) {
            // 1.0.0.3840: cmp byte ptr [rbx+disp32],0 (the enabled byte moved to +0x154).
            g_gameClockFieldEnabledOffset = *reinterpret_cast<const uint32_t*>(code + i + 2);
        }
        if (!g_gameClockFieldEnabledOffset &&
            code[i] == 0x80 && code[i + 1] == 0x78 && code[i + 3] == 0x00) {
            g_gameClockFieldEnabledOffset = code[i + 2];
        }
        if (!g_gameClockFieldStorageOffset && i + 5 <= sizeof(code) &&
            code[i] == 0xC5 && code[i + 1] == 0xFC && code[i + 2] == 0x10 &&
            (code[i + 3] == 0x40 || code[i + 3] == 0x41)) {
            // 1.0.0.3840: the 32-byte snapshot copy reads [rcx+disp8] (was rax); storage +0x50.
            g_gameClockFieldStorageOffset = code[i + 4];
        }
        if (snapshotCount < 2 &&
            code[i] == 0xC5 && code[i + 1] == 0xFC && code[i + 2] == 0x10 && code[i + 3] == 0x05) {
            const auto displacement = *reinterpret_cast<const int32_t*>(code + i + 4);
            snapshotLoads[snapshotCount++] = getter + i + 8 + displacement;
        }
    }

    if (snapshotCount == 2 && snapshotLoads[0] != snapshotLoads[1] &&
        IsWritableAddress(snapshotLoads[0], 0x20) &&
        IsWritableAddress(snapshotLoads[1], 0x20)) {
        // The getter tests the TLS flag before these loads: TLS first, primary second.
        g_addrGameClockSnapshotTls = snapshotLoads[0];
        g_addrGameClockSnapshotPrimary = snapshotLoads[1];
    }

    const bool ready = g_addrGameClockSnapshotPrimary && g_addrGameClockSnapshotTls &&
        g_gameClockTlsFlagOffset && g_gameClockFieldStorageOffset && g_gameClockFieldEnabledOffset;
    if (ready) {
        Log("[real-time] layout getter=%p snapshots={primary=%p tls=%p} tlsFlag=0x%X field={storage=0x%X enabled=0x%X}\n",
            reinterpret_cast<void*>(getter),
            reinterpret_cast<void*>(g_addrGameClockSnapshotPrimary),
            reinterpret_cast<void*>(g_addrGameClockSnapshotTls),
            g_gameClockTlsFlagOffset,
            g_gameClockFieldStorageOffset,
            g_gameClockFieldEnabledOffset);
    } else {
        Log("[W] Real game clock layout discovery failed getter=%p snapshots={primary=%p tls=%p} tlsFlag=0x%X field={storage=0x%X enabled=0x%X}\n",
            reinterpret_cast<void*>(getter),
            reinterpret_cast<void*>(g_addrGameClockSnapshotPrimary),
            reinterpret_cast<void*>(g_addrGameClockSnapshotTls),
            g_gameClockTlsFlagOffset,
            g_gameClockFieldStorageOffset,
            g_gameClockFieldEnabledOffset);
    }
    return ready;
}
uintptr_t FindFunctionStartViaUnwind(uintptr_t pc);
static bool ReadBytesSafe(uintptr_t addr, uint8_t* out, size_t n);
static bool FindDirectCallToTargetInRange(uintptr_t start, size_t len, uintptr_t target, uintptr_t* outSite = nullptr);

static uintptr_t PromoteToFunctionStart(uintptr_t addr, const char* name) {
    if (!addr) return 0;
    uintptr_t fn = FindFunctionStartViaUnwind(addr);
    if (fn && fn != addr) {
        CW_AOB_VERBOSE_LOG("[AOB] %s(entry) = %p <- %p\n", name, (void*)fn, (void*)addr);
        return fn;
    }
    return fn ? fn : addr;
}

static bool LooksLikeWindPack(uintptr_t f) {
    if (!f) return false;
    uint8_t wb[40] = {};
    if (!ReadBytesSafe(f, wb, sizeof(wb))) return false;

    const uint8_t oldShape[] = {
        0x48, 0x83, 0xEC, 0x18, 0x48, 0x8B, 0x01, 0x49, 0x8B, 0xC9,
        0x48, 0x85, 0xC0, 0x49, 0x8B, 0xD2, 0xB9, 0x40, 0x00, 0x00,
        0x00, 0x4C, 0x8D, 0x40, 0x18, 0x4C, 0x0F, 0x44, 0xC1
    };
    if (memcmp(wb, oldShape, sizeof(oldShape)) == 0) return true;

    const uint8_t newShape[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30,
        0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9, 0x48, 0x85, 0xC0, 0x48,
        0x8B, 0xFA, 0xB9, 0x40, 0x00, 0x00, 0x00, 0x4C, 0x8D, 0x40,
        0x18, 0x4C, 0x0F, 0x44, 0xC1
    };
    if (memcmp(wb, newShape, sizeof(newShape)) == 0) return true;

    const uint8_t v201Shape[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20,
        0x48, 0x8B, 0x01, 0x48, 0x8B, 0xD9, 0x48, 0x85, 0xC0, 0x48,
        0x8B, 0xFA, 0xB9, 0x40, 0x00, 0x00, 0x00, 0x4C, 0x8D, 0x40,
        0x18, 0x4C, 0x0F, 0x44, 0xC1
    };
    return memcmp(wb, v201Shape, sizeof(v201Shape)) == 0;
}

static bool LooksLikeNativeLightningScheduler(uintptr_t f, uintptr_t rain,
                                               ptrdiff_t* outElapsedOffset = nullptr,
                                               ptrdiff_t* outNextDelayOffset = nullptr) {
    if (!f || !rain) return false;
    uint8_t b[0x1C0] = {};
    if (!ReadBytesSafe(f, b, sizeof(b))) return false;

    const uint8_t oldPrologue[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x50
    };
    const uint8_t currentPrologue[] = {
        0x40, 0x53, 0x48, 0x83, 0xEC, 0x40
    };
    if (memcmp(b, oldPrologue, sizeof(oldPrologue)) != 0 &&
        memcmp(b, currentPrologue, sizeof(currentPrologue)) != 0) {
        return false;
    }
    if (!FindDirectCallToTargetInRange(f, 0x60, rain, nullptr)) return false;

    ptrdiff_t nextDelayOffset = 0;
    ptrdiff_t elapsedOffset = 0;
    for (size_t i = 0; i + 10 <= sizeof(b); ++i) {
        if (b[i] != 0xC7 || b[i + 1] != 0x83) continue;
        const int32_t disp = *reinterpret_cast<const int32_t*>(b + i + 2);
        const uint32_t value = *reinterpret_cast<const uint32_t*>(b + i + 6);
        if (disp < 0x80 || disp > 0x200) continue;
        if (value == 0xBF800000u) {
            nextDelayOffset = disp;
        } else if (value == 0u) {
            elapsedOffset = disp;
        }
    }
    if (!elapsedOffset || nextDelayOffset != elapsedOffset + sizeof(float)) return false;
    if (outElapsedOffset) *outElapsedOffset = elapsedOffset;
    if (outNextDelayOffset) *outNextDelayOffset = nextDelayOffset;
    return true;
}

static uintptr_t ResolveNativeLightningScheduler(uintptr_t tick, uintptr_t rain,
                                                  ptrdiff_t& outElapsedOffset,
                                                  ptrdiff_t& outNextDelayOffset) {
    if (!tick || !rain) return 0;
    for (uintptr_t a = tick; a + 5 < tick + 0x900; ++a) {
        if (*reinterpret_cast<uint8_t*>(a) != 0xE8) continue;
        const uintptr_t t = ReadCall(a);
        ptrdiff_t elapsedOffset = 0;
        ptrdiff_t nextDelayOffset = 0;
        if (LooksLikeNativeLightningScheduler(t, rain, &elapsedOffset, &nextDelayOffset)) {
            outElapsedOffset = elapsedOffset;
            outNextDelayOffset = nextDelayOffset;
            return t;
        }
    }
    return 0;
}

static void ResolveWeatherStateLayout(uintptr_t tick, uintptr_t rain) {
    uint8_t getter[0x30] = {};
    bool dlcLayout = false;
    if (ReadBytesSafe(rain, getter, sizeof(getter))) {
        if (getter[0] == 0x48 && getter[1] == 0x8B && getter[2] == 0x51) {
            g_weatherNodeContainerOffset = getter[3];
        } else if (getter[0] == 0x48 && getter[1] == 0x8B && getter[2] == 0x91) {
            g_weatherNodeContainerOffset = *reinterpret_cast<int32_t*>(getter + 3);
        }
        // The getter loads the weather table from its container slot:
        // mov rdx,[rcx+cont]; mov r10,rcx; test rdx,rdx; mov ecx,imm; lea rax,[rdx+slot]
        if (getter[2] == 0x51 && getter[15] == 0x48 && getter[16] == 0x8D && getter[17] == 0x42) {
            dlcLayout = getter[18] == 0x20;
        }
    }
    SelectWeatherTableLayout(dlcLayout);
    for (size_t i = 0; i + 7 <= sizeof(getter); ++i) {
        if (getter[i] != 0x4D || getter[i + 1] != 0x8D || getter[i + 2] != 0x81) continue;
        const int32_t rainField = *reinterpret_cast<const int32_t*>(getter + i + 3);
        if (rainField != WeatherTableField::Rain) {
            Log("[W] weather table layout: rain getter reads +0x%X, expected +0x%X\n",
                (unsigned)rainField, (unsigned)WeatherTableField::Rain);
        }
        break;
    }
    Log("[AOB] weather table layout: %s (table slot 0x%X, atmosphere slot 0x%X)\n",
        dlcLayout ? "DLC 1.0.0.3392" : "pre-DLC",
        (unsigned)g_weatherTableSlotOffset, (unsigned)g_atmosphereTableSlotOffset);

    for (uintptr_t a = tick; a + 5 < tick + 0x800; ++a) {
        if (*reinterpret_cast<uint8_t*>(a) != 0xE8 || ReadCall(a) != rain) continue;
        const uintptr_t begin = a > tick + 12 ? a - 12 : tick;
        for (uintptr_t p = begin; p + 7 <= a; ++p) {
            uint8_t b[7] = {};
            if (!ReadBytesSafe(p, b, sizeof(b))) continue;
            if (b[0] == 0x48 && b[1] == 0x8B && b[2] == 0x88) {
                g_envWeatherStateOffset = *reinterpret_cast<int32_t*>(b + 3);
            } else if (b[0] == 0x48 && b[1] == 0x8B && b[2] == 0x48) {
                g_envWeatherStateOffset = b[3];
            } else {
                continue;
            }
            CW_AOB_VERBOSE_LOG("[AOB] weather layout entity=0x%llX container=0x%llX\n",
                static_cast<unsigned long long>(g_envWeatherStateOffset),
                static_cast<unsigned long long>(g_weatherNodeContainerOffset));
            return;
        }
    }
}

static uint8_t* ResolveWeatherEffectGateByte(uintptr_t tick) {
    if (!tick) return nullptr;
    g_weatherEffectGateEnabledWhenZero = false;
    for (uintptr_t a = tick; a + 10 < tick + 0x220; ++a) {
        uint8_t b[10] = {};
        if (!ReadBytesSafe(a, b, sizeof(b))) continue;
        if (b[0] != 0x40 || b[1] != 0x38 || b[2] != 0x35) continue;
        const uintptr_t target = a + 7 + *reinterpret_cast<int32_t*>(a + 3);
        if ((b[7] == 0x0F && b[8] == 0x85) || b[7] == 0x75) {
            return reinterpret_cast<uint8_t*>(target);
        }
    }
    // 2.01 skips the whole component update when this byte is non-zero.
    for (uintptr_t a = tick; a + 9 < tick + 0x80; ++a) {
        uint8_t b[9] = {};
        if (!ReadBytesSafe(a, b, sizeof(b))) continue;
        if (b[0] != 0x80 || b[1] != 0x3D || b[6] != 0x00) continue;
        if (b[7] != 0x75 && !(b[7] == 0x0F && b[8] == 0x85)) continue;
        g_weatherEffectGateEnabledWhenZero = true;
        return reinterpret_cast<uint8_t*>(a + 7 + *reinterpret_cast<int32_t*>(a + 2));
    }
    return nullptr;
}

static uintptr_t ResolveWeatherSoundEventPlayer(uintptr_t processWind) {
    if (!processWind) return 0;
    uint8_t b[0x240] = {};
    if (!ReadBytesSafe(processWind, b, sizeof(b))) return 0;
    for (size_t i = 0; i + 19 <= sizeof(b); ++i) {
        if (b[i + 0] == 0x39 && b[i + 1] == 0xB3 &&
            b[i + 6] == 0x75 && b[i + 7] == 0x0D && b[i + 8] == 0xE8 &&
            b[i + 13] == 0x89 && b[i + 14] == 0x83 &&
            memcmp(b + i + 2, b + i + 15, sizeof(int32_t)) == 0) {
            return ReadCall(processWind + i + 8);
        }
    }
    return 0;
}

static uintptr_t ResolveDeactivateEffect(uintptr_t weatherTick) {
    if (!weatherTick) return 0;
    uint8_t b[0x850] = {};
    if (!ReadBytesSafe(weatherTick, b, sizeof(b))) return 0;

    for (size_t i = 0; i + 20 <= sizeof(b); ++i) {
        if (b[i] != 0x48 || b[i + 1] != 0x8D || b[i + 2] != 0x8B ||
            *reinterpret_cast<const int32_t*>(b + i + 3) != WCO::HANDLE_ARRAY ||
            b[i + 7] != 0xE8) {
            continue;
        }
        const uintptr_t target = ReadCall(weatherTick + i + 7);
        if (target) return target;
    }
    return 0;
}

static uintptr_t ResolveAkLoadBankById() {
    return ScanModule(
        "48 89 5C 24 08 48 89 7C 24 10 55 48 8D 6C 24 A9 "
        "48 81 EC E0 00 00 00 80 3D ?? ?? ?? ?? 00 8B DA 8B F9 "
        "75 0A B8 66 00 00 00 E9 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? "
        "48 8D 55 A7 48 8B 01 FF 50 20"
    );
}

static uintptr_t ResolveAkPostEventById() {
    return ScanModule(
        "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 4C 89 70 20 "
        "41 57 48 83 EC 70 45 33 D2 49 8B F1 41 8B E8 4C 8B F2 "
        "44 8B F9 44 39 94 24 A8 00 00 00 74 3E"
    );
}

static bool DiscoverSceneFrameLayout(uintptr_t f) {
    if (!f) return false;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(f);
        for (size_t i = 0; i + 25 <= 0x280; ++i) {
            if (p[i] != 0x48 || p[i + 1] != 0x8B || p[i + 2] != 0x8B ||
                p[i + 7] != 0x41 || p[i + 8] != 0xB8 ||
                p[i + 13] != 0x48 || p[i + 14] != 0x8B || p[i + 15] != 0x93 ||
                p[i + 20] != 0x48 || p[i + 21] != 0x8B ||
                p[i + 22] != 0x49 || p[i + 23] != 0x60 || p[i + 24] != 0xE8) {
                continue;
            }

            const auto ownerOffset = *reinterpret_cast<const int32_t*>(p + i + 3);
            const auto copyBytes = *reinterpret_cast<const uint32_t*>(p + i + 9);
            const auto sourceOffset = *reinterpret_cast<const int32_t*>(p + i + 16);
            if (sourceOffset <= 0 || ownerOffset <= 0 ||
                sourceOffset >= 0x2000 || ownerOffset >= 0x2000 ||
                copyBytes < 0x100 || copyBytes > 0x10000 ||
                abs(ownerOffset - sourceOffset) > 0x20) {
                continue;
            }

            g_sceneFrameSourceOffset = sourceOffset;
            g_sceneFrameOwnerOffset = ownerOffset;
            CW_AOB_VERBOSE_LOG(
                "[AOB] SceneFrame layout source=0x%X owner=0x%X copyBytes=0x%X\n",
                static_cast<uint32_t>(sourceOffset),
                static_cast<uint32_t>(ownerOffset),
                copyBytes);
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

static bool ReadBytesSafe(uintptr_t addr, uint8_t* out, size_t n){
    if(!addr || !out || n==0) return false;
    __try {
        memcpy(out, reinterpret_cast<const void*>(addr), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        memset(out, 0, n);
        return false;
    }
}

static bool IsExecutableAddress(uintptr_t addr) {
    if (!addr) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    const DWORD prot = mbi.Protect & 0xFFu;
    return prot == PAGE_EXECUTE || prot == PAGE_EXECUTE_READ ||
           prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
}

static bool IsReadableAddress(uintptr_t addr, size_t bytes) {
    if (!addr || bytes == 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    const DWORD prot = mbi.Protect & 0xFFu;
    if (prot == PAGE_NOACCESS || prot == PAGE_EXECUTE) return false;
    const uintptr_t regionStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
    const uintptr_t regionEnd = regionStart + mbi.RegionSize;
    return addr >= regionStart && (addr + bytes) <= regionEnd;
}

static bool IsWritableAddress(uintptr_t addr, size_t bytes) {
    if (!addr || bytes == 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_GUARD) != 0) return false;
    const DWORD prot = mbi.Protect & 0xFFu;
    const bool writable = prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
        prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
    if (!writable) return false;
    const uintptr_t regionStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
    const uintptr_t regionEnd = regionStart + mbi.RegionSize;
    return addr >= regionStart && bytes <= regionEnd - addr;
}

static bool LooksLikeFunctionEntry(uintptr_t addr) {
    if (!IsExecutableAddress(addr)) return false;
    uintptr_t fn = FindFunctionStartViaUnwind(addr);
    if (fn && fn != addr) return false;
    uint8_t b[8] = {};
    if (!ReadBytesSafe(addr, b, sizeof(b))) return false;
    return
        (b[0] == 0x48 && b[1] == 0x8B) ||
        (b[0] == 0x48 && b[1] == 0x83) ||
        (b[0] == 0x48 && b[1] == 0x89) ||
        (b[0] == 0x40 && b[1] == 0x53) ||
        (b[0] == 0x55);
}

static bool TryReadIntSafe(const int* ptr, int* outValue) {
    if (!ptr || !outValue) return false;
    __try {
        *outValue = *ptr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outValue = 0;
        return false;
    }
}

static RuntimeHealthState AggregateTargetHealth(std::initializer_list<AobTargetId> ids, std::string& outNote) {
    bool anyReady = false;
    bool anyDegraded = false;
    bool anyDisabled = false;
    outNote.clear();
    for (AobTargetId id : ids) {
        const RuntimeHealthEntry& entry = g_aobTargetHealth[static_cast<size_t>(id)];
        switch (entry.state) {
        case RuntimeHealthState::Ready:
            anyReady = true;
            break;
        case RuntimeHealthState::Degraded:
            anyDegraded = true;
            if (outNote.empty()) outNote = std::string(AobTargetLabel(id)) + ": " + entry.note;
            break;
        case RuntimeHealthState::Disabled:
        default:
            anyDisabled = true;
            if (outNote.empty()) outNote = std::string(AobTargetLabel(id)) + ": " + entry.note;
            break;
        }
    }

    if (!anyDisabled && !anyDegraded) return RuntimeHealthState::Ready;
    if (!anyReady && !anyDegraded) return RuntimeHealthState::Disabled;
    return RuntimeHealthState::Degraded;
}

static void RecomputeRuntimeHealthSummary() {
    std::string note;

#if defined(CW_WIND_ONLY)
    SetRuntimeGroupHealth(RuntimeHealthGroup::CoreWeather,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeGroupHealth(RuntimeHealthGroup::CloudExperiment,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeGroupHealth(RuntimeHealthGroup::Fog,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeGroupHealth(RuntimeHealthGroup::Time,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeGroupHealth(RuntimeHealthGroup::Infra,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");

    SetRuntimeFeatureHealth(RuntimeFeatureId::ForceClear,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::Rain,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::ThunderControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::Dust,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::Snow,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::TimeControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::CloudControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::FogControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::WindControls,
        AggregateTargetHealth({
            AobTargetId::GetDustIntensity
        }, note), note);
    SetRuntimeFeatureHealth(RuntimeFeatureId::NoWindControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::DetailControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::ExperimentControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::CelestialControls,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    SetRuntimeFeatureHealth(RuntimeFeatureId::NativeToast,
        RuntimeHealthState::Disabled,
        "Not included in Wind Only build");
    return;
#endif

    SetRuntimeGroupHealth(RuntimeHealthGroup::CoreWeather,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::WeatherCompose,
            AobTargetId::GetDustIntensity,
            AobTargetId::ActivateEffect,
            AobTargetId::SetIntensity,
            AobTargetId::EnvManagerPtr,
            AobTargetId::NullSentinel
        }, note), note);

    SetRuntimeGroupHealth(RuntimeHealthGroup::CloudExperiment,
        AggregateTargetHealth({
            AobTargetId::WeatherCompose,
            AobTargetId::EnvManagerPtr
        }, note), note);

    SetRuntimeGroupHealth(RuntimeHealthGroup::Fog,
        AggregateTargetHealth({
            AobTargetId::WeatherCompose
        }, note), note);

    SetRuntimeGroupHealth(RuntimeHealthGroup::Time,
        AggregateTargetHealth({
            AobTargetId::EnvManagerPtr,
            AobTargetId::TimeStores,
            AobTargetId::TimeDebugHandler
        }, note), note);

    SetRuntimeGroupHealth(RuntimeHealthGroup::Infra,
        AggregateTargetHealth({
            AobTargetId::NativeToast,
            AobTargetId::MinimapRegionLabels,
            AobTargetId::MinimapGameTimeUpdate
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::ForceClear,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::ActivateEffect,
            AobTargetId::SetIntensity,
            AobTargetId::EnvManagerPtr
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::Rain,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::WeatherCompose
        }, note), note);

    const bool thunderReady = g_pNativeLightningScheduler && g_pWeatherEffectGateByte &&
        g_pOrigGetRainIntensity;
    SetRuntimeFeatureHealth(RuntimeFeatureId::ThunderControls,
        thunderReady ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        thunderReady ? "native lightning scheduler ready" : "native lightning scheduler or rain bridge unavailable");

    SetRuntimeFeatureHealth(RuntimeFeatureId::Dust,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::GetDustIntensity,
            AobTargetId::ActivateEffect,
            AobTargetId::SetIntensity
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::Snow,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::WeatherCompose,
            AobTargetId::ActivateEffect,
            AobTargetId::SetIntensity
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::TimeControls,
        AggregateTargetHealth({
            AobTargetId::EnvManagerPtr,
            AobTargetId::TimeStores
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::CloudControls,
        AggregateTargetHealth({
            AobTargetId::WeatherCompose,
            AobTargetId::EnvManagerPtr
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::FogControls,
        AggregateTargetHealth({
            AobTargetId::WeatherCompose
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::WindControls,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::WeatherCompose,
            AobTargetId::EnvManagerPtr
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::NoWindControls,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::WeatherCompose,
            AobTargetId::EnvManagerPtr
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::DetailControls,
        AggregateTargetHealth({
            AobTargetId::WeatherTick,
            AobTargetId::EnvManagerPtr
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::ExperimentControls,
        AggregateTargetHealth({
            AobTargetId::WeatherCompose,
            AobTargetId::EnvManagerPtr
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::CelestialControls,
        AggregateTargetHealth({
            AobTargetId::WeatherCompose,
            AobTargetId::SceneFrameUpdate
        }, note), note);

    SetRuntimeFeatureHealth(RuntimeFeatureId::NativeToast,
        AggregateTargetHealth({
            AobTargetId::NativeToast
        }, note), note);
}

static void LogRuntimeHealthSummary() {
#if defined(CW_WIND_ONLY)
    const RuntimeHealthEntry& dustEntry = g_aobTargetHealth[static_cast<size_t>(AobTargetId::GetDustIntensity)];
    size_t windOnlyReadyTargets = dustEntry.state == RuntimeHealthState::Ready ? 1 : 0;
    size_t windOnlyDegradedTargets = dustEntry.state == RuntimeHealthState::Degraded ? 1 : 0;
    size_t windOnlyDisabledTargets = dustEntry.state == RuntimeHealthState::Disabled ? 1 : 0;
    if (dustEntry.state != RuntimeHealthState::Ready) {
        Log("[AOB] target %-22s %-9s addr=%p note=%s\n",
            AobTargetLabel(AobTargetId::GetDustIntensity),
            RuntimeHealthStateLabel(dustEntry.state),
            (void*)dustEntry.addr,
            dustEntry.note.empty() ? "-" : dustEntry.note.c_str());
    }
    const RuntimeHealthEntry& windEntry = g_runtimeFeatureHealth[static_cast<size_t>(RuntimeFeatureId::WindControls)];
    if (windEntry.state != RuntimeHealthState::Ready) {
        Log("[AOB] feature %-22s %-9s note=%s\n",
            RuntimeFeatureLabel(RuntimeFeatureId::WindControls),
            RuntimeHealthStateLabel(windEntry.state),
            windEntry.note.empty() ? "-" : windEntry.note.c_str());
    }
    Log("[AOB] summary targets ready=%zu degraded=%zu disabled=%zu\n",
        windOnlyReadyTargets, windOnlyDegradedTargets, windOnlyDisabledTargets);
    return;
#endif

    size_t readyTargets = 0, degradedTargets = 0, disabledTargets = 0;
    for (size_t i = 0; i < static_cast<size_t>(AobTargetId::Count); ++i) {
        const RuntimeHealthEntry& entry = g_aobTargetHealth[i];
        if (entry.state == RuntimeHealthState::Ready) {
            ++readyTargets;
            continue;
        }
        if (entry.state == RuntimeHealthState::Degraded) ++degradedTargets;
        else ++disabledTargets;
#if defined(CW_WIND_ONLY)
        if (entry.state == RuntimeHealthState::Disabled) continue;
#endif
        Log("[AOB] target %-22s %-9s addr=%p note=%s\n",
            AobTargetLabel(static_cast<AobTargetId>(i)),
            RuntimeHealthStateLabel(entry.state),
            (void*)entry.addr,
            entry.note.empty() ? "-" : entry.note.c_str());
    }
    for (size_t i = 0; i < static_cast<size_t>(RuntimeHealthGroup::Count); ++i) {
        const RuntimeHealthEntry& entry = g_runtimeGroupHealth[i];
        if (entry.state == RuntimeHealthState::Ready) continue;
#if defined(CW_WIND_ONLY)
        if (entry.state == RuntimeHealthState::Disabled) continue;
#endif
        Log("[AOB] group  %-22s %-9s note=%s\n",
            RuntimeHealthGroupLabel(static_cast<RuntimeHealthGroup>(i)),
            RuntimeHealthStateLabel(entry.state),
            entry.note.empty() ? "-" : entry.note.c_str());
    }
    for (size_t i = 0; i < static_cast<size_t>(RuntimeFeatureId::Count); ++i) {
        const RuntimeHealthEntry& entry = g_runtimeFeatureHealth[i];
        if (entry.state == RuntimeHealthState::Ready) continue;
#if defined(CW_WIND_ONLY)
        if (entry.state == RuntimeHealthState::Disabled) continue;
#endif
        Log("[AOB] feature %-22s %-9s note=%s\n",
            RuntimeFeatureLabel(static_cast<RuntimeFeatureId>(i)),
            RuntimeHealthStateLabel(entry.state),
            entry.note.empty() ? "-" : entry.note.c_str());
    }
    Log("[AOB] summary targets ready=%zu degraded=%zu disabled=%zu\n",
        readyTargets, degradedTargets, disabledTargets);
}

static size_t FindCallsitesTo(uintptr_t target, uintptr_t* out, size_t cap){
    if(!target || !out || cap==0) return 0;
    size_t found = 0;
    auto*hMod=reinterpret_cast<uint8_t*>(GetModuleHandleA(nullptr));
    auto*dos=reinterpret_cast<IMAGE_DOS_HEADER*>(hMod);
    auto*nt=reinterpret_cast<IMAGE_NT_HEADERS*>(hMod+dos->e_lfanew);
    auto*sec=IMAGE_FIRST_SECTION(nt);
    for(int i=0;i<nt->FileHeader.NumberOfSections;i++,sec++){
        if(!(sec->Characteristics&IMAGE_SCN_MEM_EXECUTE))continue;
        uintptr_t base=reinterpret_cast<uintptr_t>(hMod)+sec->VirtualAddress;
        auto*mem=reinterpret_cast<const uint8_t*>(base);
        size_t sz=sec->Misc.VirtualSize;
        if(sz < 5) continue;
        for(size_t j=0;j+5<=sz;j++){
            if(mem[j] != 0xE8) continue;
            uintptr_t site = base + j;
            if(ReadCall(site) == target){
                out[found++] = site;
                if(found >= cap) return found;
            }
        }
    }
    return found;
}

static bool DiscoverGameClockCommitPath() {
    g_pGameTimeSetter = nullptr;
    g_pGameTimeManagerRootGlobal = nullptr;
    g_gameTimeManagerOffset = 0;

    uintptr_t publishTail = ScanModule(
        "BA ?? ?? ?? ?? 65 48 8B 04 25 58 00 00 00 48 8B 08 "
        "C4 C1 7C 10 07 80 3C 0A 00 74 ?? "
        "C5 FC 11 05 ?? ?? ?? ?? EB ?? C5 FC 11 05 ?? ?? ?? ?? "
        "49 8B D7 48 8B CF C5 F8 77 E8 ?? ?? ?? ??"
    );
    // 2.0.0 uses r12 for the incoming clock snapshot instead of r15.
    if (!publishTail) {
        publishTail = ScanModule(
            "BA ?? ?? ?? ?? 65 48 8B 04 25 58 00 00 00 48 8B 08 "
            "C4 C1 7C 10 04 24 80 3C 0A 00 74 ?? "
            "C5 FC 11 05 ?? ?? ?? ?? EB ?? C5 FC 11 05 ?? ?? ?? ?? "
            "49 8B D4 49 8B CF C5 F8 77 E8 ?? ?? ?? ??"
        );
    }
    // 2.01 keeps the same six-argument setter and snapshot publish path, but
    // compares the TLS flag through r9b and retains the manager in r13.
    if (!publishTail) {
        publishTail = ScanModule(
            "BA ?? ?? ?? ?? 65 48 8B 04 25 58 00 00 00 48 8B 08 "
            "C4 C1 7C 10 04 24 44 38 0C 0A 74 ?? "
            "C5 FC 11 05 ?? ?? ?? ?? EB ?? C5 FC 11 05 ?? ?? ?? ?? "
            "49 8B D4 49 8B CD C5 F8 77 E8 ?? ?? ?? ??"
        );
    }
    const uintptr_t setter = publishTail
        ? PromoteToFunctionStart(publishTail, "GameTimeSetter")
        : 0;
    if (!setter) {
        Log("[W] Real game clock setter publish path not found\n");
        return false;
    }

    uintptr_t callsites[32] = {};
    const size_t callsiteCount = FindCallsitesTo(setter, callsites, std::size(callsites));
    for (size_t i = 0; i < callsiteCount; ++i) {
        const uintptr_t callsite = callsites[i];
        uint8_t code[11] = {};
        if (callsite < 11 || !ReadBytesSafe(callsite - 11, code, sizeof(code))) continue;
        if (code[0] != 0x48 || code[1] != 0x8B || code[2] != 0x0D ||
            code[7] != 0x48 || code[8] != 0x8B || code[9] != 0x49) {
            continue;
        }

        const int32_t displacement = *reinterpret_cast<const int32_t*>(code + 3);
        const uintptr_t rootGlobal = callsite - 4 + displacement;
        const ptrdiff_t managerOffset = static_cast<ptrdiff_t>(code[10]);
        if (!rootGlobal || !managerOffset || !IsReadableAddress(rootGlobal, sizeof(uintptr_t))) {
            continue;
        }

        g_pGameTimeSetter = reinterpret_cast<GameTimeSetter_fn>(setter);
        g_pGameTimeManagerRootGlobal = reinterpret_cast<uintptr_t*>(rootGlobal);
        g_gameTimeManagerOffset = managerOffset;
        Log("[real-time] commit-path setter=%p managerRoot=%p managerOffset=0x%zX\n",
            reinterpret_cast<void*>(setter),
            reinterpret_cast<void*>(rootGlobal),
            static_cast<size_t>(managerOffset));
        return true;
    }

    // 2.0.0 reaches the setter through small day/time command wrappers. The
    // manager is loaded from the engine root at +0x28 before those wrappers.
    const uintptr_t managerSite = ScanModule(
        "48 8B 05 ?? ?? ?? ?? 48 8B 58 28 48 8D 4D ?? E8 ?? ?? ?? ?? 8B 00"
    );
    if (managerSite) {
        const uintptr_t rootGlobal = ReadRIP7(managerSite);
        if (rootGlobal && IsReadableAddress(rootGlobal, sizeof(uintptr_t))) {
            __try {
                const uintptr_t root = *reinterpret_cast<const uintptr_t*>(rootGlobal);
                if (root && IsReadableAddress(root + 0x28, sizeof(uintptr_t))) {
                    const uintptr_t manager = *reinterpret_cast<const uintptr_t*>(root + 0x28);
                    if (manager) {
                        g_pGameTimeSetter = reinterpret_cast<GameTimeSetter_fn>(setter);
                        g_pGameTimeManagerRootGlobal = reinterpret_cast<uintptr_t*>(rootGlobal);
                        g_gameTimeManagerOffset = 0x28;
                        Log("[real-time] commit-path setter=%p managerRoot=%p managerOffset=0x%X source=2.0 wrapper\n",
                            reinterpret_cast<void*>(setter),
                            reinterpret_cast<void*>(rootGlobal),
                            static_cast<unsigned>(g_gameTimeManagerOffset));
                        return true;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
    }

    Log("[W] Real game clock manager path not found setter=%p callsites=%zu\n",
        reinterpret_cast<void*>(setter), callsiteCount);
    return false;
}

static bool FindDirectCallToTargetInRange(uintptr_t start, size_t len, uintptr_t target, uintptr_t* outSite) {
    if (!start || !target || len < 5) return false;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(start);
        for (size_t i = 0; i + 5 <= len; ++i) {
            if (p[i] != 0xE8) continue;
            int32_t rel = *reinterpret_cast<const int32_t*>(p + i + 1);
            uintptr_t site = start + i;
            uintptr_t dst = site + 5 + rel;
            if (dst == target) {
                if (outSite) *outSite = site;
                return true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

static uintptr_t FindNthDirectCallTargetInRange(uintptr_t start, size_t len, unsigned nth, uintptr_t* outSite = nullptr) {
    if (!start || len < 5 || nth == 0) return 0;
    unsigned seen = 0;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(start);
        for (size_t i = 0; i + 5 <= len; ++i) {
            if (p[i] != 0xE8) continue;
            ++seen;
            if (seen != nth) continue;
            uintptr_t site = start + i;
            if (outSite) *outSite = site;
            return ReadCall(site);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 0;
}

static uintptr_t FindPreviousDirectCallTarget(uintptr_t start, uintptr_t beforeSite, uintptr_t* outSite = nullptr) {
    if (!start || !beforeSite || beforeSite <= start + 5) return 0;
    uintptr_t lastSite = 0;
    uintptr_t lastTarget = 0;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(start);
        const size_t len = beforeSite - start;
        for (size_t i = 0; i + 5 <= len; ++i) {
            if (p[i] != 0xE8) continue;
            uintptr_t site = start + i;
            lastSite = site;
            lastTarget = ReadCall(site);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    if (outSite) *outSite = lastSite;
    return lastTarget;
}

static bool ResolveNativeToastBridgeAOB() {
    auto* hMod = reinterpret_cast<uint8_t*>(GetModuleHandleA(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(hMod);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(hMod + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);

    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;

        uintptr_t base = reinterpret_cast<uintptr_t>(hMod) + sec->VirtualAddress;
        auto* mem = reinterpret_cast<const uint8_t*>(base);
        size_t sz = sec->Misc.VirtualSize;
        if (sz < 0x60) continue;

        for (size_t j = 0; j + 0x60 <= sz; ++j) {
            const uint8_t* p = mem + j;
            if (p[0] != 0x48 || p[1] != 0x8B || p[2] != 0x05) continue;
            if (p[7] != 0x48 || p[8] != 0x8B || p[9] != 0x48) continue;
            if (p[11] != 0x48 || p[12] != 0x8B || p[13] != 0x99) continue;

            uintptr_t site = base + j;
            uintptr_t rootGlobal = ReadRIP7(site);
            uint32_t outerOffset = 0;
            uint32_t managerOffset = 0;
            __try {
                outerOffset = static_cast<uint32_t>(*reinterpret_cast<const uint8_t*>(site + 10));
                managerOffset = *reinterpret_cast<const uint32_t*>(site + 14);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                continue;
            }

            uintptr_t createFn = 0;
            uintptr_t pushFn = 0;
            uintptr_t releaseFn = 0;
            const size_t remaining = sz - j;
            const size_t windowEnd = (remaining < 0x90) ? remaining : size_t(0x90);

            for (size_t k = 18; k + 8 <= windowEnd; ++k) {
                if (!createFn &&
                    p[k + 0] == 0x48 && p[k + 1] == 0x8B && p[k + 2] == 0xC8 &&
                    p[k + 3] == 0xE8) {
                    createFn = ReadCall(site + k + 3);
                    continue;
                }

                if (!pushFn &&
                    p[k + 0] == 0x48 && p[k + 1] == 0x8B && p[k + 2] == 0xCB &&
                    p[k + 3] == 0xE8) {
                    pushFn = ReadCall(site + k + 3);
                    continue;
                }

                if (!releaseFn &&
                    p[k + 0] == 0x48 && p[k + 1] == 0x8B &&
                    p[k + 2] == 0x4C && p[k + 3] == 0x24) {
                    size_t callOffset = k + 5;
                    while (callOffset < windowEnd && p[callOffset] == 0x90) ++callOffset;
                    if (callOffset + 5 <= windowEnd && p[callOffset] == 0xE8) {
                        releaseFn = ReadCall(site + callOffset);
                    }
                }
            }

            if (!rootGlobal || !createFn || !pushFn || !releaseFn || !outerOffset || !managerOffset) {
                continue;
            }

            g_pNativeToastRootGlobal = reinterpret_cast<void**>(rootGlobal);
            g_nativeToastOuterOffset = outerOffset;
            g_nativeToastManagerOffset = static_cast<ptrdiff_t>(managerOffset);
            g_pNativeToastCreateString = reinterpret_cast<NativeToastCreateString_fn>(createFn);
            g_pNativeToastPush = reinterpret_cast<NativeToastPush_fn>(pushFn);
            g_pNativeToastReleaseString = reinterpret_cast<NativeToastReleaseString_fn>(releaseFn);

            CW_AOB_VERBOSE_LOG("[AOB] NativeToast root=%p outer=0x%X manager=0x%X create=%p push=%p release=%p\n",
                (void*)g_pNativeToastRootGlobal,
                (unsigned)outerOffset,
                (unsigned)managerOffset,
                (void*)createFn,
                (void*)pushFn,
                (void*)releaseFn);
            return true;
        }
    }

    // 1.18.00 emits the same create/push/release sequence, but resolves the
    // toast manager after creating the message instead of keeping it in RBX.
    uintptr_t latestSite = ScanModule(
        "48 8B C8 E8 ?? ?? ?? ?? 48 89 44 24 ?? "
        "48 8B 05 ?? ?? ?? ?? 48 8B 88 ?? ?? 00 00 "
        "45 33 C0 48 8D 54 24 ?? 48 8B 89 ?? ?? 00 00 "
        "E8 ?? ?? ?? ?? 90 48 8B 4C 24 ?? E8 ?? ?? ?? ??"
    );
    if (latestSite) {
        const uintptr_t rootGlobal = ReadRIP7(latestSite + 13);
        const uint32_t outerOffset = *reinterpret_cast<const uint32_t*>(latestSite + 23);
        const uint32_t managerOffset = *reinterpret_cast<const uint32_t*>(latestSite + 38);
        const uintptr_t createFn = ReadCall(latestSite + 3);
        const uintptr_t pushFn = ReadCall(latestSite + 42);
        const uintptr_t releaseFn = ReadCall(latestSite + 53);
        if (rootGlobal && outerOffset && managerOffset && createFn && pushFn && releaseFn) {
            g_pNativeToastRootGlobal = reinterpret_cast<void**>(rootGlobal);
            g_nativeToastOuterOffset = outerOffset;
            g_nativeToastManagerOffset = static_cast<ptrdiff_t>(managerOffset);
            g_pNativeToastCreateString = reinterpret_cast<NativeToastCreateString_fn>(createFn);
            g_pNativeToastPush = reinterpret_cast<NativeToastPush_fn>(pushFn);
            g_pNativeToastReleaseString = reinterpret_cast<NativeToastReleaseString_fn>(releaseFn);
            CW_AOB_VERBOSE_LOG("[AOB] NativeToast root=%p outer=0x%X manager=0x%X create=%p push=%p release=%p\n",
                (void*)g_pNativeToastRootGlobal,
                (unsigned)outerOffset,
                (unsigned)managerOffset,
                (void*)createFn,
                (void*)pushFn,
                (void*)releaseFn);
            return true;
        }
    }

    // 2.01.00 replaced the legacy manager/string-handle bridge with a
    // high-level AlertSystem entry point. Queue calls until the minimap UI
    // callback supplies a valid game UI root on the UI thread.
    uintptr_t showAlert = ScanModule(
        "48 89 5C 24 08 57 48 83 EC 20 48 8B FA 41 8B D8 "
        "48 8D 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 85 C0 "
        "0F 84 ?? ?? ?? ?? 4C 8B 80 A0 00 00 00"
    );
    if (showAlert) {
        // Callers get the UI root with `call [rax+slot*8]; mov r8d,ebx; mov rdx,rdi;
        // mov rcx,rax; call showAlert`. The slot moved from 34 to 35 in the DLC
        // update (1.0.0.3392), so read it from those call sites.
        uintptr_t callsites[64] = {};
        const size_t callsiteCount = FindCallsitesTo(showAlert, callsites, std::size(callsites));
        int slot = 0;
        for (size_t i = 0; i < callsiteCount && !slot; ++i) {
            uint8_t code[15] = {};
            if (callsites[i] < sizeof(code) || !ReadBytesSafe(callsites[i] - sizeof(code), code, sizeof(code))) continue;
            static constexpr uint8_t kTail[] = { 0x44, 0x8B, 0xC3, 0x48, 0x8B, 0xD7, 0x48, 0x8B, 0xC8 };
            if (code[0] != 0xFF || code[1] != 0x90 || memcmp(code + 6, kTail, sizeof(kTail)) != 0) continue;
            const int32_t disp = *reinterpret_cast<const int32_t*>(code + 2);
            if (disp > 0 && disp < 0x400 && (disp % 8) == 0) slot = disp / 8;
        }
        if (!slot) {
            Log("[W] NativeToast UI root slot not found (%zu call sites); toast disabled\n", callsiteCount);
            return false;
        }
        g_nativeToastUiRootSlot = slot;
        g_pNativeToastShowAlert = reinterpret_cast<NativeToastShowAlert_fn>(showAlert);
        CW_AOB_VERBOSE_LOG("[AOB] NativeToast AlertSystem entry=%p uiRootSlot=%d\n", (void*)showAlert, slot);
        return true;
    }

    Log("[W] AOB: NativeToast bridge not found\n");
    return false;
}

static bool LooksLikeCloudPack(uintptr_t fn, uintptr_t rain, uintptr_t dust) {
    if (!fn || !rain || !dust) return false;
    uint8_t b[16] = {};
    if (!ReadBytesSafe(fn, b, sizeof(b))) return false;
    if (!(b[0] == 0x48 && b[1] == 0x89 && b[2] == 0x5C && b[3] == 0x24)) return false;

    uintptr_t rainSite = 0;
    if (!FindDirectCallToTargetInRange(fn, 0x80, rain, &rainSite)) return false;
    if (!FindDirectCallToTargetInRange(rainSite + 5, 0x40, dust, nullptr)) return false;
    return true;
}

static uintptr_t ResolveCloudPackByCallPair(uintptr_t rain, uintptr_t dust) {
    if (!rain || !dust) return 0;
    uintptr_t xrefs[256] = {};
    size_t n = FindCallsitesTo(rain, xrefs, 256);
    for (size_t i = 0; i < n; ++i) {
        uintptr_t site = xrefs[i];
        uintptr_t fn = FindFunctionStartViaUnwind(site);
        if (!fn) continue;
        if (site < fn || (site - fn) > 0x90) continue;
        if (LooksLikeCloudPack(fn, rain, dust)) {
            return fn;
        }
    }
    return 0;
}

uintptr_t FindFunctionStartViaUnwind(uintptr_t pc){
    if (!pc) return 0;
    DWORD64 imageBase = 0;
    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry((DWORD64)pc, &imageBase, nullptr);
    if (!rf || !imageBase) return 0;
    return (uintptr_t)(imageBase + rf->BeginAddress);
}

static bool TryDeriveTimeVtableOffsetsFromFunction(uintptr_t fnStart,
                                                   ptrdiff_t& outEnvGetEntity,
                                                   ptrdiff_t& outEnvGetTime,
                                                   ptrdiff_t& outEntSetTime) {
    uint8_t buf[0x120] = {};
    if (!ReadBytesSafe(fnStart, buf, sizeof(buf))) return false;
    ptrdiff_t envGetTime = 0;
    ptrdiff_t envGetEntity = 0;
    ptrdiff_t entSetTime = 0;

    // call qword ptr [rax+disp32] -> env get-time
    for (size_t i = 0; i + 6 < sizeof(buf); ++i) {
        if (buf[i] == 0xFF && buf[i + 1] == 0x90) {
            int32_t d = *reinterpret_cast<int32_t*>(&buf[i + 2]);
            if (d > 0x80 && d < 0x300 && (d % 8) == 0) { envGetTime = d; break; }
        }
    }
    // call qword ptr [rax+disp8] -> env get-entity
    for (size_t i = 0; i + 2 < sizeof(buf); ++i) {
        if (buf[i] == 0xFF && buf[i + 1] == 0x50) {
            int8_t d = static_cast<int8_t>(buf[i + 2]);
            if (d > 0x20 && d <= 0x80 && (d % 8) == 0) { envGetEntity = d; break; }
        }
    }
    // jmp/call qword ptr [rdx+disp32] -> entity set-time
    for (size_t i = 0; i + 6 < sizeof(buf); ++i) {
        if (buf[i] == 0xFF && (buf[i + 1] == 0xA2 || buf[i + 1] == 0x92)) {
            int32_t d = *reinterpret_cast<int32_t*>(&buf[i + 2]);
            if (d > 0x80 && d < 0x300 && (d % 8) == 0) { entSetTime = d; break; }
        }
    }

    if (envGetEntity != 0x40) return false;
    if (envGetTime <= 0 || entSetTime <= 0) return false;
    if (envGetTime == entSetTime) return false;

    outEnvGetEntity = envGetEntity;
    outEnvGetTime = envGetTime;
    outEntSetTime = entSetTime;
    return true;
}

static uintptr_t FindTimeDebugHandlerAOB(ptrdiff_t& outEnvGetEntity,
                                         ptrdiff_t& outEnvGetTime,
                                         ptrdiff_t& outEntSetTime) {
    outEnvGetEntity = TD::ENV_GET_ENTITY_DEF;
    outEnvGetTime = TD::ENV_GET_TIME_DEF;
    outEntSetTime = TD::ENT_SET_TIME_DEF;

    uintptr_t site = ScanModule(
        "48 8B 49 30 48 8B 01 FF 90 ?? ?? ?? ?? 48 8B 4B 30 0F 28 F0 F3 0F 59 35 ?? ?? ?? ?? 48 8B 01 F3 0F 59 35 ?? ?? ?? ?? FF 50 ?? 0F 28 CE 48 8B C8 48 8B 10"
    );
    if (!site) {
        site = ScanModule(
            "48 8B 49 30 48 8B 01 FF 90 ?? ?? ?? ?? 48 8B 4B 30 0F 28 F0 48 8B 01 FF 50 ?? 0F 28 CE 48 8B C8 48 8B 10"
        );
    }
    if (!site) {
        site = ScanModule(
            "48 8B 49 30 48 8B 01 FF 90 ?? ?? ?? ?? 48 8B 4B 30 "
            "C5 FA 59 0D ?? ?? ?? ?? C5 F2 59 35 ?? ?? ?? ?? "
            "48 8B 01 FF 50 ?? C5 F8 28 CE 48 8B C8 48 8B 10"
        );
    }
    if (!site) return 0;
    uintptr_t fn = FindFunctionStartViaUnwind(site);
    if (!fn) return 0;

    ptrdiff_t envEnt = 0, envTime = 0, entSet = 0;
    if (!TryDeriveTimeVtableOffsetsFromFunction(fn, envEnt, envTime, entSet)) return 0;
    outEnvGetEntity = envEnt;
    outEnvGetTime = envTime;
    outEntSetTime = entSet;
    return fn;
}

static bool DiscoverTimeLayoutAOB() {
    bool ok = true;

    auto extractStoreDisp = [](uintptr_t site, int32_t& outDisp) {
        for (int i = 0; i < 0x60; ++i) {
            uint8_t* p = reinterpret_cast<uint8_t*>(site + i);
            if (p[0] == 0xF3 && p[1] == 0x0F && p[2] == 0x11 && (p[3] & 0xC0) == 0x80) {
                outDisp = *reinterpret_cast<int32_t*>(p + 4);
                return true;
            }
            if (p[0] == 0xC5 && p[1] == 0xFA && p[2] == 0x11 && (p[3] & 0xC0) == 0x80) {
                outDisp = *reinterpret_cast<int32_t*>(p + 4);
                return true;
            }
        }
        return false;
    };

    uintptr_t lowSite = ScanModule(
        "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? 48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? C5 FB 5A C8 C5 FA 11 8B C4 03 00 00"
    );
    uintptr_t uppSite = ScanModule(
        "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? 48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? C5 FB 5A C8 C5 FA 11 8B C8 03 00 00"
    );
    if (!lowSite) {
        lowSite = ScanModule(
        "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? 48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? C5 FB 5A C8 C5 FA 11 8B D4 03 00 00"
        );
    }
    if (!uppSite) {
        uppSite = ScanModule(
        "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? 48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? C5 FB 5A C8 C5 FA 11 8B D8 03 00 00"
        );
    }
    if (!lowSite) {
        lowSite = ScanModule(
            "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? 48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? C5 FB 5A C8 C5 FA 11 8B CC 03 00 00"
        );
    }
    if (!uppSite) {
        uppSite = ScanModule(
            "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? 48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? C5 FB 5A C8 C5 FA 11 8B D0 03 00 00"
        );
    }
    // 2.0.0 keeps the same environment-object dispatch, but moved the four
    // visual-time floats down by 0x18 bytes.
    if (!lowSite) {
        lowSite = ScanModule(
            "57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? "
            "48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 "
            "48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? "
            "C5 FB 5A C8 C5 FA 11 8B B4 03 00 00"
        );
    }
    if (!uppSite) {
        uppSite = ScanModule(
            "57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? "
            "48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 40 "
            "48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? "
            "C5 FB 5A C8 C5 FA 11 8B B8 03 00 00"
        );
    }
    // 2.01.00 keeps the visual-time handlers and field layout, but the
    // environment-object dispatch moved from vtable slot 0x40 to 0x60.
    if (!lowSite) {
        lowSite = ScanModule(
            "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? "
            "48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 60 "
            "48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? "
            "C5 FB 5A C8 C5 FA 11 8B B4 03 00 00"
        );
    }
    if (!uppSite) {
        uppSite = ScanModule(
            "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? "
            "48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 60 "
            "48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? "
            "C5 FB 5A C8 C5 FA 11 8B B8 03 00 00"
        );
    }
    // DLC 1.0.0.3392: same handlers, the visual-time floats moved up by 8.
    if (!lowSite) {
        lowSite = ScanModule(
            "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? "
            "48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 60 "
            "48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? "
            "C5 FB 5A C8 C5 FA 11 8B BC 03 00 00"
        );
    }
    if (!uppSite) {
        uppSite = ScanModule(
            "40 57 48 83 EC 20 83 7A 08 02 48 8B FA 72 ?? "
            "48 8B 09 48 89 5C 24 30 48 8B 01 FF 50 60 "
            "48 8B 0F 48 8B D8 48 8B 49 08 FF 15 ?? ?? ?? ?? "
            "C5 FB 5A C8 C5 FA 11 8B C0 03 00 00"
        );
    }
    if (!lowSite || !uppSite) {
        Log("[W] TimeAOB: lower/upper limit stores not found\n");
        ok = false;
    } else {
        int32_t lowOff = 0;
        int32_t uppOff = 0;
        if (!extractStoreDisp(lowSite, lowOff) || !extractStoreDisp(uppSite, uppOff)) {
            Log("[W] TimeAOB: failed to extract lower/upper store offsets\n");
            ok = false;
        }
        g_tdLowerLimit = static_cast<ptrdiff_t>(lowOff);
        g_tdUpperLimit = static_cast<ptrdiff_t>(uppOff);
        g_timeNativeVtableCallsEnabled = lowOff != 0x3BC;
        if (!g_timeNativeVtableCallsEnabled) {
            Log("[AOB] TimeAOB: DLC layout; native time get/set vtable calls disabled (unverified slots)\n");
        }
        // Current fields are adjacent in current family.
        g_tdCurrentA = g_tdLowerLimit - 0x4;
        g_tdCurrentB = g_tdLowerLimit - 0x8;
        g_addrTimeLowerHandler = FindFunctionStartViaUnwind(lowSite);
        g_addrTimeUpperHandler = FindFunctionStartViaUnwind(uppSite);
        CW_AOB_VERBOSE_LOG("[AOB] TimeLowerLimitStore = %p off=0x%X fn=%p\n",
            (void*)lowSite, (unsigned)lowOff, (void*)g_addrTimeLowerHandler);
        CW_AOB_VERBOSE_LOG("[AOB] TimeUpperLimitStore = %p off=0x%X fn=%p\n",
            (void*)uppSite, (unsigned)uppOff, (void*)g_addrTimeUpperHandler);
    }

    ptrdiff_t envGetEntity = 0, envGetTime = 0, entSetTime = 0;
    g_addrTimeDebugHandler = FindTimeDebugHandlerAOB(envGetEntity, envGetTime, entSetTime);
    if (!g_addrTimeDebugHandler) {
        CW_AOB_VERBOSE_LOG("[AOB] TimeAOB: using default vtable offsets (envGetEntity=0x%X envGetTime=0x%X entSetTime=0x%X)\n",
            (unsigned)g_tdEnvGetEntity, (unsigned)g_tdEnvGetTime, (unsigned)g_tdEntSetTime);
    } else {
        g_tdEnvGetEntity = envGetEntity;
        g_tdEnvGetTime = envGetTime;
        g_tdEntSetTime = entSetTime;
        CW_AOB_VERBOSE_LOG("[AOB] TimeDebugHandler = %p (envGetEntity=0x%X envGetTime=0x%X entSetTime=0x%X)\n",
            (void*)g_addrTimeDebugHandler,
            (unsigned)g_tdEnvGetEntity, (unsigned)g_tdEnvGetTime, (unsigned)g_tdEntSetTime);
    }

    if (!ok) {
        g_timeLayoutReady.store(false);
        g_timeCtrlActive.store(false);
        g_timeFreeze.store(false);
        g_timeApplyRequest.store(false);
        Log("[W] TimeAOB layout incomplete; Visual Time Override disabled\n");
        return false;
    }

    g_timeLayoutReady.store(true);
    CW_AOB_VERBOSE_LOG("[AOB] TimeLayout ready lower=0x%X upper=0x%X curA=0x%X curB=0x%X\n",
        (unsigned)g_tdLowerLimit, (unsigned)g_tdUpperLimit,
        (unsigned)g_tdCurrentA, (unsigned)g_tdCurrentB);
    return true;
}

bool InstallHook(void*t,void*d,void**tr,const char*n,bool req){
    if(!t){Log("[%s] %s: null\n",req?"E":"W",n);return!req;}
    MH_STATUS createStatus = MH_CreateHook(t,d,tr);
    if(createStatus!=MH_OK){
        if(!req && createStatus==MH_ERROR_UNSUPPORTED_FUNCTION){
            CW_AOB_VERBOSE_LOG("[AOB] %s direct hook unsupported at %p; fallback may apply\n", n, t);
            return !req;}
        Log("[%s] Hook failed: %s create=%s (%d) target=%p detour=%p\n",
            req?"E":"W",n,MH_StatusToString(createStatus),(int)createStatus,t,d);
        return!req;}
    MH_STATUS enableStatus = MH_EnableHook(t);
    if(enableStatus!=MH_OK){
        if(!req && enableStatus==MH_ERROR_UNSUPPORTED_FUNCTION){
            CW_AOB_VERBOSE_LOG("[AOB] %s enable unsupported at %p; fallback may apply\n", n, t);
            return !req;}
        Log("[%s] Hook failed: %s enable=%s (%d) target=%p\n",
            req?"E":"W",n,MH_StatusToString(enableStatus),(int)enableStatus,t);
        return!req;}
    RegisterRuntimeMinHook(RuntimeHookIdFromName(n), t, d);
    CW_AOB_VERBOSE_LOG("[+] Hooked %s at %p\n",n,t);return true;}

static void** FindVtableSlotForTarget(uintptr_t target) {
    if (!target) return nullptr;
    auto* hMod = reinterpret_cast<uint8_t*>(GetModuleHandleA(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(hMod);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(hMod + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_READ) || (sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uintptr_t base = reinterpret_cast<uintptr_t>(hMod) + sec->VirtualAddress;
        size_t sz = sec->Misc.VirtualSize;
        if (sz < sizeof(uintptr_t) * 3) continue;
        for (size_t off = sizeof(uintptr_t); off + sizeof(uintptr_t) * 2 <= sz; off += sizeof(uintptr_t)) {
            auto* slot = reinterpret_cast<void**>(base + off);
            uintptr_t cur = reinterpret_cast<uintptr_t>(*slot);
            if (cur != target) continue;
            uintptr_t prev = *reinterpret_cast<uintptr_t*>(base + off - sizeof(uintptr_t));
            uintptr_t next = *reinterpret_cast<uintptr_t*>(base + off + sizeof(uintptr_t));
            if (IsExecutableAddress(prev) && IsExecutableAddress(next)) {
                return slot;
            }
        }
    }
    return nullptr;
}

static bool PatchPointerSlot(void** slot, void* value) {
    if (!slot) return false;
    DWORD oldProtect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }
    *slot = value;
    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
    DWORD restoreProtect = 0;
    VirtualProtect(slot, sizeof(void*), oldProtect, &restoreProtect);
    return true;
}

bool SetRuntimeHookEnabled(RuntimeHookId id, bool enabled, char* outMessage, size_t outMessageSize) {
    if (outMessage && outMessageSize > 0) {
        outMessage[0] = '\0';
    }
    if (id == RuntimeHookId::Count) {
        if (outMessage && outMessageSize > 0) {
            strcpy_s(outMessage, outMessageSize, "Unknown hook");
        }
        return false;
    }

    auto& entry = g_runtimeHookControls[static_cast<size_t>(id)];
    const char* name = RuntimeHookLabel(id);
    if (!entry.installed.load()) {
        if (outMessage && outMessageSize > 0) {
            sprintf_s(outMessage, outMessageSize, "%s hook is not installed", name);
        }
        return false;
    }
    if (entry.enabled.load() == enabled) {
        if (outMessage && outMessageSize > 0) {
            sprintf_s(outMessage, outMessageSize, "%s already %s", name, enabled ? "enabled" : "disabled");
        }
        return true;
    }

    if (entry.pointerPatch.load()) {
        void* target = enabled ? entry.detour : entry.original;
        if (!PatchPointerSlot(entry.pointerSlot, target)) {
            if (outMessage && outMessageSize > 0) {
                sprintf_s(outMessage, outMessageSize, "%s pointer patch failed", name);
            }
            return false;
        }
        entry.enabled.store(enabled);
        Log("[hook-toggle] %s %s (pointer patch)\n", name, enabled ? "enabled" : "disabled");
        if (outMessage && outMessageSize > 0) {
            sprintf_s(outMessage, outMessageSize, "%s %s", name, enabled ? "enabled" : "disabled");
        }
        return true;
    }

    if (!entry.target) {
        if (outMessage && outMessageSize > 0) {
            sprintf_s(outMessage, outMessageSize, "%s hook target is unavailable", name);
        }
        return false;
    }

    const MH_STATUS status = enabled ? MH_EnableHook(entry.target) : MH_DisableHook(entry.target);
    if (status != MH_OK) {
        if (outMessage && outMessageSize > 0) {
            sprintf_s(outMessage, outMessageSize, "%s %s failed: %s",
                name,
                enabled ? "enable" : "disable",
                MH_StatusToString(status));
        }
        Log("[W] hook-toggle failed: %s %s=%s (%d) target=%p\n",
            name,
            enabled ? "enable" : "disable",
            MH_StatusToString(status),
            static_cast<int>(status),
            entry.target);
        return false;
    }

    entry.enabled.store(enabled);
    Log("[hook-toggle] %s %s\n", name, enabled ? "enabled" : "disabled");
    if (outMessage && outMessageSize > 0) {
        sprintf_s(outMessage, outMessageSize, "%s %s", name, enabled ? "enabled" : "disabled");
    }
    return true;
}

static bool InstallWeatherTickVtableHook(uintptr_t target) {
    if (g_pOriginalTick || g_pWeatherTickVtableSlot) return true;
    void** slot = FindVtableSlotForTarget(target);
    if (!slot) {
        Log("[W] WeatherTick vtable slot not found for %p\n", (void*)target);
        return false;
    }
    g_pOriginalTick = reinterpret_cast<WeatherTick_fn>(*slot);
    if (!PatchPointerSlot(slot, reinterpret_cast<void*>(&Hooked_WeatherTick))) {
        Log("[W] WeatherTick vtable patch failed at %p\n", slot);
        g_pOriginalTick = nullptr;
        return false;
    }
    g_pWeatherTickVtableSlot = slot;
    RegisterRuntimePointerHook(
        RuntimeHookId::WeatherTick,
        reinterpret_cast<void*>(target),
        reinterpret_cast<void*>(&Hooked_WeatherTick),
        slot,
        reinterpret_cast<void*>(g_pOriginalTick));
    CW_AOB_VERBOSE_LOG("[+] Vtable-hooked WeatherTick at %p\n", slot);
    return true;
}

void RestoreRuntimePatches() {
#if defined(CW_DEV_BUILD)
    RemoveDevCompositorDetour();
#endif
    if (g_pWeatherTickVtableSlot && g_pOriginalTick) {
        PatchPointerSlot(g_pWeatherTickVtableSlot, reinterpret_cast<void*>(g_pOriginalTick));
        auto& weatherTick = g_runtimeHookControls[static_cast<size_t>(RuntimeHookId::WeatherTick)];
        if (weatherTick.pointerPatch.load()) {
            weatherTick.enabled.store(false);
        }
    }
    g_pWeatherTickVtableSlot = nullptr;
}

static bool LooksLikeEffectiveWindTarget(uintptr_t address) {
    uint8_t code[0x90] = {};
    if (!ReadBytesSafe(address, code, sizeof(code))) return false;

    const auto contains = [&](const uint8_t* pattern, size_t length) {
        for (size_t i = 0; i + length <= sizeof(code); ++i) {
            if (memcmp(code + i, pattern, length) == 0) return true;
        }
        return false;
    };
    // lea rax/rdx,[r8+field] for the fields of the running build's weather table layout.
    const auto lea = [](uint8_t reg, ptrdiff_t field) {
        std::array<uint8_t, 7> b = { 0x49, 0x8D, reg, 0, 0, 0, 0 };
        const int32_t disp = static_cast<int32_t>(field);
        memcpy(b.data() + 3, &disp, sizeof(disp));
        return b;
    };
    const auto kWindSpeed = lea(0x80, WeatherTableField::WindSpeed);
    const auto kAltitudeWindRatio = lea(0x80, WeatherTableField::AltitudeWindRatio);
    const auto kWindBlendContribution = lea(0x90, WeatherTableField::WindBlendContribution);
    static constexpr uint8_t kWeatherMode[] = { 0x80, 0x79, 0x31, 0x00 };
    return contains(kWindSpeed.data(), kWindSpeed.size()) &&
        contains(kAltitudeWindRatio.data(), kAltitudeWindRatio.size()) &&
        contains(kWindBlendContribution.data(), kWindBlendContribution.size()) &&
        contains(kWeatherMode, sizeof(kWeatherMode));
}

static uintptr_t ResolveEffectiveWindTarget(uintptr_t weatherTick) {
    size_t matches = 0;
    uintptr_t target = ScanModuleUnique(
        "48 8B 41 60 41 B8 40 00 00 00 48 85 C0 41 B9 60 01 00 00 "
        "48 8D 50 18 B8 CC 01 00 00 49 0F 44 D0",
        matches);
    if (target && LooksLikeEffectiveWindTarget(target)) return target;

    // DLC 1.0.0.3392: weather table slot +0x20, wind blend contribution at +0x1AC.
    target = ScanModuleUnique(
        "48 8B 41 60 41 B8 48 00 00 00 48 85 C0 41 B9 60 01 00 00 "
        "48 8D 50 20 B8 D4 01 00 00 49 0F 44 D0",
        matches);
    if (target && LooksLikeEffectiveWindTarget(target)) return target;

    if (weatherTick) {
        for (uintptr_t site = weatherTick; site + 5 < weatherTick + 0x900; ++site) {
            if (*reinterpret_cast<const uint8_t*>(site) != 0xE8) continue;
            const uintptr_t candidate = ReadCall(site);
            if (candidate && LooksLikeEffectiveWindTarget(candidate)) return candidate;
        }
    }

    target = ScanModule(
        "48 8B 41 58 41 B8 40 00 00 00 48 85 C0 41 B9 60 01 00 00 48 8D 50 18 B8 CC 01 00 00 49 0F 44 D0"
    );
    if (!target) {
        target = ScanModule(
            "48 8B 41 50 41 B8 40 00 00 00 48 85 C0 41 B9 60 01 00 00 48 8D 50 18 B8 CC 01 00 00 49 0F 44 D0"
        );
    }
    if (!target) {
        target = ScanModule(
            "48 8B 41 50 41 B8 40 00 00 00 48 85 C0 41 B9 48 01 00 00 48 8D 50 18 B8 B4 01 00 00 49 0F 44 D0"
        );
    }
    return target && LooksLikeEffectiveWindTarget(target) ? target : 0;
}

static bool LooksLikeDustIntensityTarget(uintptr_t address) {
    uint8_t code[0x100] = {};
    if (!ReadBytesSafe(address, code, sizeof(code))) return false;

    const auto contains = [&](const uint8_t* pattern, size_t length) {
        for (size_t i = 0; i + length <= sizeof(code); ++i) {
            if (memcmp(code + i, pattern, length) == 0) return true;
        }
        return false;
    };
    // lea rax/rcx,[rdx+field] for the running build's weather table layout
    // (the two tail fields moved by 8 in the DLC update).
    const auto lea = [](uint8_t reg, ptrdiff_t field) {
        std::array<uint8_t, 7> b = { 0x48, 0x8D, reg, 0, 0, 0, 0 };
        const int32_t disp = static_cast<int32_t>(field);
        memcpy(b.data() + 3, &disp, sizeof(disp));
        return b;
    };
    static constexpr uint8_t kWeatherState[] = { 0x4C, 0x8B, 0x43, 0x60 };
    const auto kCascadeAmplitude1 = lea(0x82, CN::FOG_B);
    const auto kCascadeSize4 = lea(0x8A, CN::STORM_THRESH);
    static constexpr uint8_t kPuddleRate[] = { 0x48, 0x8D, 0x82, 0x3C, 0x01, 0x00, 0x00 };
    return contains(kWeatherState, sizeof(kWeatherState)) &&
        contains(kCascadeAmplitude1.data(), kCascadeAmplitude1.size()) &&
        contains(kCascadeSize4.data(), kCascadeSize4.size()) &&
        contains(kPuddleRate, sizeof(kPuddleRate));
}

static uintptr_t ResolveDustIntensityTarget(uintptr_t weatherTick) {
    size_t matches = 0;
    uintptr_t target = ScanModuleUnique(
        "53 48 83 EC 30 48 8B D9 48 8B 89 E8 00 00 00 "
        "C5 F8 29 74 24 20 48 8B 01 FF 90 00 01 00 00 4C 8B 43 60",
        matches);
    if (!target) {
        // DLC 1.0.0.3392: the environment pointer moved from +0xE8 to +0x100.
        target = ScanModuleUnique(
            "53 48 83 EC 30 48 8B D9 48 8B 89 00 01 00 00 "
            "C5 F8 29 74 24 20 48 8B 01 FF 90 00 01 00 00 4C 8B 43 60",
            matches);
    }
    if (target && !LooksLikeDustIntensityTarget(target)) {
        target = 0;
    }

    if (!target && weatherTick) {
        for (uintptr_t site = weatherTick; site + 5 < weatherTick + 0x900; ++site) {
            if (*reinterpret_cast<const uint8_t*>(site) != 0xE8) continue;
            const uintptr_t candidate = ReadCall(site);
            if (candidate && LooksLikeDustIntensityTarget(candidate)) {
                target = candidate;
                break;
            }
        }
    }
    if (!target) {
        Log("[W] Dust intensity accessor unresolved (signature matches=%zu)\n", matches);
        return 0;
    }

    CW_AOB_VERBOSE_LOG("[AOB] DustIntensity = %p\n", (void*)target);
    return target;
}

bool RunAOBScan(){
    ClearRuntimeHealthState();
    ResetRuntimeHookControls();
    DetectSeasonsOfPywel();

#if defined(CW_WIND_ONLY)
    uintptr_t windOnlyWeatherTick = ScanModule(
        "40 53 48 81 EC C0 00 00 00 C5 F2 58 81 C8 00 00 00 "
        "C5 F8 29 B4 24 B0 00 00 00 C5 78 29 54 24 70"
    );
    if (!windOnlyWeatherTick) {
        windOnlyWeatherTick = ScanModule(
        "48 8B C4 53 48 81 EC ?? 00 00 00 C5 F2 58 81 C8 00 00 00"
        );
    }
    if (!windOnlyWeatherTick) {
        windOnlyWeatherTick = ScanModule("48 8B C4 53 48 81 EC B0 00 00 00 80 3D");
    }
    // Wind Only never scans the rain getter, so pick the table layout here:
    // pre-DLC first, then the DLC (1.0.0.3392) layout.
    SelectWeatherTableLayout(false);
    uintptr_t windOnlyAddrGetDust = ResolveEffectiveWindTarget(windOnlyWeatherTick);
    if (!windOnlyAddrGetDust) {
        SelectWeatherTableLayout(true);
        windOnlyAddrGetDust = ResolveEffectiveWindTarget(windOnlyWeatherTick);
        if (windOnlyAddrGetDust) Log("[AOB] weather table layout: DLC 1.0.0.3392\n");
    }
    if (!windOnlyAddrGetDust) {
        Log("[E] AOB: GetDustIntensity not found\n");
        return false;
    }
    CW_AOB_VERBOSE_LOG("[AOB] GetDustIntensity(sig) = %p\n", (void*)windOnlyAddrGetDust);

    InstallHook((void*)windOnlyAddrGetDust, (void*)&Hooked_GetDustIntensity,
                (void**)&g_pOrigGetDustIntensity, "GetDustIntensity", false);

    SetAobTargetHealth(AobTargetId::GetDustIntensity,
        (windOnlyAddrGetDust && g_pOrigGetDustIntensity) ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        windOnlyAddrGetDust,
        (windOnlyAddrGetDust && g_pOrigGetDustIntensity) ? "hook installed" : "hook unavailable");

    RecomputeRuntimeHealthSummary();
    LogRuntimeHealthSummary();
    return windOnlyAddrGetDust && g_pOrigGetDustIntensity;
#endif

    // Anchor 1: WeatherTick
    uintptr_t tick=ScanModule(
        "40 53 48 81 EC C0 00 00 00 C5 F2 58 81 C8 00 00 00 "
        "C5 F8 29 B4 24 B0 00 00 00 C5 78 29 54 24 70"
    );
    const bool is201WeatherTick = tick != 0;
    if (!tick) tick=ScanModule("48 8B C4 53 48 81 EC ?? 00 00 00 C5 F2 58 81 C8 00 00 00");
    if(!tick){
        tick=ScanModule("48 8B C4 53 48 81 EC B0 00 00 00 80 3D");
    }
    if(!tick){Log("[E] AOB: WeatherTick not found\n");return false;}
    CW_AOB_VERBOSE_LOG("[AOB] WeatherTick = %p\n",(void*)tick);

    // Anchor 2: GetRainIntensity
    uintptr_t rain=ScanModule(
        "48 8B 51 60 4C 8B D1 48 85 D2 B9 40 00 00 00 "
        "48 8D 42 18 48 0F 44 C1 41 80 7A 31 00 4C 8B 08 "
        "4D 8D 81 6C 01 00 00"
    );
    if(!rain){
        rain=ScanModule(
            "48 8B 51 58 4C 8B D1 48 85 D2 B9 40 00 00 00 "
            "48 8D 42 18 48 0F 44 C1 41 80 7A 31 00 4C 8B 08 "
            "4D 8D 81 6C 01 00 00"
        );
    }
    if(!rain){
        rain=ScanModule("48 8B 51 50 4C 8B D1");
    }
    if(!rain){
        // DLC 1.0.0.3392: the weather table sits one container slot later (+0x20)
        // and rain moved to +0x170. The snow getter next to it has the same shape
        // with +0x16C, so the field offset stays in the signature.
        rain=ScanModule(
            "48 8B 51 60 4C 8B D1 48 85 D2 B9 48 00 00 00 "
            "48 8D 42 20 48 0F 44 C1 41 80 7A 31 00 4C 8B 08 "
            "4D 8D 81 70 01 00 00"
        );
    }
    if(!rain){Log("[E] AOB: GetRainIntensity not found\n");return false;}
    CW_AOB_VERBOSE_LOG("[AOB] GetRainIntensity = %p\n",(void*)rain);
    ResolveWeatherStateLayout(tick, rain);
    const uintptr_t addrWeatherCompose = ResolveWeatherCompose();
    if (addrWeatherCompose) {
        CW_AOB_VERBOSE_LOG("[AOB] WeatherCompose = %p\n", reinterpret_cast<void*>(addrWeatherCompose));
    } else {
        Log("[W] WeatherCompose unavailable; rain will use the legacy getter fallback\n");
    }

    uintptr_t addrNativeLightningScheduler = ResolveNativeLightningScheduler(
        tick, rain, g_lightningElapsedOffset, g_lightningNextDelayOffset);
    if (addrNativeLightningScheduler) {
        CW_AOB_VERBOSE_LOG("[AOB] NativeLightningScheduler = %p\n", (void*)addrNativeLightningScheduler);
    } else {
        Log("[W] NativeLightningScheduler not found (thunder bridge unavailable)\n");
    }

    g_pWeatherEffectGateByte = ResolveWeatherEffectGateByte(tick);
    if (g_pWeatherEffectGateByte) {
        CW_AOB_VERBOSE_LOG("[AOB] WeatherEffectGateByte = %p\n", g_pWeatherEffectGateByte);
    } else {
        Log("[W] WeatherEffectGateByte not found (thunder bridge will stay passive)\n");
    }
    g_pNativeLightningScheduler = reinterpret_cast<NativeLightningScheduler_fn>(addrNativeLightningScheduler);

    bool processWindFallbackUsed = false;
    bool windPackFallbackUsed = false;
    bool envManagerValidated = false;
    bool nullSentinelValidated = false;
    auto EC=[&](ptrdiff_t off,const char*n)->uintptr_t{
        uintptr_t site=tick+off;
        if(*reinterpret_cast<uint8_t*>(site)!=0xE8){
            CW_AOB_VERBOSE_LOG("[AOB] %s: Tick+0x%X is 0x%02X, using fallback resolver\n",n,(uint32_t)off,
                *reinterpret_cast<uint8_t*>(site));return 0;}
        uintptr_t t=ReadCall(site);
        CW_AOB_VERBOSE_LOG("[AOB] %s = %p (Tick+0x%X)\n",n,(void*)t,(uint32_t)off);
        return t;};

    uintptr_t addrProcessRain  = EC(is201WeatherTick ? 0x04B : 0x0AF,"ProcessRainState");
    uintptr_t addrGetSnow      = EC(is201WeatherTick ? 0x36F : 0x418,"GetSnowIntensity");
    uintptr_t addrEffectiveWind = ResolveEffectiveWindTarget(tick);
    uintptr_t addrGetDust      = ResolveDustIntensityTarget(tick);
    // In 2.01 the first component helper owns the native rain/snow/dust sound
    // and effect state formerly reached by the later ProcessWind call.
    uintptr_t addrProcessWind  = is201WeatherTick ? addrProcessRain : EC(0x0FE,"ProcessWindState");
    addrProcessWind = PromoteToFunctionStart(addrProcessWind, "ProcessWindState");
    if (!addrGetSnow) {
        addrGetSnow = ScanModule(
            "48 8B 51 58 4C 8B D1 48 85 D2 B9 40 00 00 00 48 8D 42 18 48 0F 44 C1 41 80 7A 31 00 4C 8B 08 4D 8D 81 68 01 00 00"
        );
        if (!addrGetSnow) {
            addrGetSnow = ScanModule(
                "48 8B 51 50 4C 8B D1 48 85 D2 B9 40 00 00 00 48 8D 42 18 48 0F 44 C1 41 80 7A 31 00 4C 8B 08 4D 8D 81 68 01 00 00"
            );
        }
        if (!addrGetSnow) {
            addrGetSnow = ScanModule(
                "48 8B 51 50 4C 8B D1 48 85 D2 B9 40 00 00 00 48 8D 42 18 48 0F 44 C1 41 80 7A 31 00 4C 8B 08 4D 8D 81 50 01 00 00"
            );
        }
        if (addrGetSnow) {
            CW_AOB_VERBOSE_LOG("[AOB] GetSnowIntensity(sig) = %p\n", (void*)addrGetSnow);
        }
    }
    if (addrGetDust) {
        CW_AOB_VERBOSE_LOG("[AOB] GetDustIntensity = %p\n", (void*)addrGetDust);
    }
    if (!addrProcessWind) {
        processWindFallbackUsed = true;
        // Fallback signature for FUN_143475680 family:
        // env->weatherState->GetDustIntensity; then reads [self+0xD0].
        addrProcessWind = ScanModule(
            "48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 50 40 48 8B 88 D8 0E 00 00 E8 ?? ?? ?? ?? 8B 8B D0 00 00 00"
        );
        if (!addrProcessWind) {
            addrProcessWind = ScanModule(
                "48 89 5C 24 10 56 48 83 EC 40 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 50 40 48 8B 88 E0 0E 00 00 E8 ?? ?? ?? ?? 8B 8B D0 00 00 00"
            );
        }
        if (addrProcessWind) {
            addrProcessWind = PromoteToFunctionStart(addrProcessWind, "ProcessWindState");
            CW_AOB_VERBOSE_LOG("[AOB] ProcessWindState(sig) = %p\n", (void*)addrProcessWind);
        } else {
            Log("[W] ProcessWindState not found (No Wind may be limited)\n");
        }
    }
    uintptr_t addrPlayWeatherSoundEvent = ResolveWeatherSoundEventPlayer(addrProcessWind);
    if (addrPlayWeatherSoundEvent) {
        CW_AOB_VERBOSE_LOG("[AOB] PlayWeatherSoundEvent = %p\n", (void*)addrPlayWeatherSoundEvent);
    }
    g_pPlayWeatherSoundEvent = reinterpret_cast<PlayWeatherSoundEvent_fn>(addrPlayWeatherSoundEvent);

    uintptr_t addrAkLoadBankById = ResolveAkLoadBankById();
    if (addrAkLoadBankById) {
        CW_AOB_VERBOSE_LOG("[AOB] AK::LoadBankById = %p\n", (void*)addrAkLoadBankById);
    } else {
        Log("[W] AK::LoadBankById not found (thunder audio bank direct preload unavailable)\n");
    }
    g_pAkLoadBankById = reinterpret_cast<AkLoadBankById_fn>(addrAkLoadBankById);

    uintptr_t addrAkPostEventById = ResolveAkPostEventById();
    if (addrAkPostEventById) {
        CW_AOB_VERBOSE_LOG("[AOB] AK::PostEventById = %p\n", (void*)addrAkPostEventById);
    } else {
        Log("[W] AK::PostEventById not found (thunder audio direct post unavailable)\n");
    }
    g_pAkPostEventById = reinterpret_cast<AkPostEventById_fn>(addrAkPostEventById);
    if (!addrPlayWeatherSoundEvent && addrAkPostEventById) {
        CW_AOB_VERBOSE_LOG("[AOB] thunder audio route = AK::PostEventById (legacy weather wrapper absent)\n");
    } else if (!addrPlayWeatherSoundEvent && !addrAkPostEventById) {
        Log("[W] Thunder audio event player unavailable\n");
    }

    uintptr_t addrActivate     = EC(is201WeatherTick ? 0x159 : 0x2AA,"ActivateEffect");
    uintptr_t addrSetIntensity = EC(is201WeatherTick ? 0x17C : 0x2CC,"SetIntensity");
    uintptr_t addrDeactivate   = ResolveDeactivateEffect(tick);
    if (!addrActivate) {
        addrActivate = ScanModule(
            "4C 8B DC 49 89 5B 08 49 89 6B 10 49 89 73 18 57 48 83 EC 40 49 8B F1 48 8B F9 49 8B 00 4C 8B 10"
        );
        if (addrActivate) {
            CW_AOB_VERBOSE_LOG("[AOB] ActivateEffect(sig) = %p\n", (void*)addrActivate);
        }
    }
    if (!addrSetIntensity) {
        addrSetIntensity = ScanModule(
            "89 54 24 10 53 48 83 EC 30 83 79 0C 00 48 8B D9 C5 F8 29 74 24 20"
        );
        if (addrSetIntensity) {
            CW_AOB_VERBOSE_LOG("[AOB] SetIntensity(sig) = %p\n", (void*)addrSetIntensity);
        }
    }
    uintptr_t addrWindPack = 0;
    uintptr_t addrCloudPack = ResolveCloudPackByCallPair(rain, addrEffectiveWind);
    if (!addrCloudPack) {
        addrCloudPack = ScanModule(
            "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 4D 8B D9 4C 8B C3 48 8B FA 48 8B F1 E8 ?? ?? ?? ?? 48 8B CE F3 0F 11 03 E8"
        );
    }
    if (addrCloudPack) {
        uintptr_t cRainSite = 0, cWindSite = 0;
        FindDirectCallToTargetInRange(addrCloudPack, 0x80, rain, &cRainSite);
        if (cRainSite) FindDirectCallToTargetInRange(cRainSite + 5, 0x40, addrEffectiveWind, &cWindSite);
        uintptr_t cRain = cRainSite ? ReadCall(cRainSite) : 0;
        uintptr_t cWind = cWindSite ? ReadCall(cWindSite) : 0;
        CW_AOB_VERBOSE_LOG("[AOB] CloudPack = %p\n", (void*)addrCloudPack);
        if (!cRain || cRain != rain || !cWind || cWind != addrEffectiveWind) {
            Log("[W] CloudPack call validation mismatch rain=%p/%p wind=%p/%p\n",
                (void*)cRain, (void*)rain, (void*)cWind, (void*)addrEffectiveWind);
        }

        // Resolve FUN_1432b8540 (wind constant pack) from caller of CloudPack.
        uintptr_t cpX[64] = {};
        size_t nCp = FindCallsitesTo(addrCloudPack, cpX, 64);
        for (size_t i = 0; i < nCp && !addrWindPack; ++i) {
            uintptr_t cpCall = cpX[i];
            uintptr_t cpFn = FindFunctionStartViaUnwind(cpCall);
            if (!cpFn) continue;
            uintptr_t scanStart = cpCall + 5;
            uintptr_t scanEnd = min(cpFn + 0x300, scanStart + 0x100);
            for (uintptr_t a = scanStart; a + 5 <= scanEnd; ++a) {
                if (*reinterpret_cast<uint8_t*>(a) != 0xE8) continue;
                uintptr_t t = ReadCall(a);
                if (!t || t == addrCloudPack) continue;
                uint8_t wb[7] = {};
                if (!ReadBytesSafe(t, wb, sizeof(wb))) continue;
                if (LooksLikeWindPack(t)) {
                    addrWindPack = t;
                    break;
                }
            }
        }
    } else {
        Log("[W] CloudPack not found (cloud speed may be limited)\n");
    }
    if (!addrWindPack) {
        windPackFallbackUsed = true;
        addrWindPack = ScanModule(
            "48 83 EC 18 48 8B 01 49 8B C9 48 85 C0 49 8B D2 B9 40 00 00 00 4C 8D 40 18 4C 0F 44 C1"
        );
        if (!addrWindPack) {
            addrWindPack = ScanModule(
                "48 89 5C 24 08 57 48 83 EC 30 48 8B 01 48 8B D9 48 85 C0 48 8B FA B9 40 00 00 00 4C 8D 40 18 4C 0F 44 C1"
            );
        }
        if (!addrWindPack) {
            addrWindPack = ScanModule(
                "48 89 5C 24 08 57 48 83 EC 20 48 8B 01 48 8B D9 48 85 C0 48 8B FA B9 40 00 00 00 4C 8D 40 18 4C 0F 44 C1"
            );
        }
    }
    if (addrWindPack) {
        CW_AOB_VERBOSE_LOG("[AOB] WindPack = %p\n", (void*)addrWindPack);
    } else {
        Log("[W] WindPack not found (cloud speed pack override limited)\n");
    }
    uintptr_t addrSceneFrameUpdate = 0;
    uintptr_t addrSceneAtmosphereFrame = 0;
    g_sceneFrameSourceOffset = 0;
    g_sceneFrameOwnerOffset = 0;
    if (addrWindPack) {
        uintptr_t windPackXrefs[8] = {};
        size_t nWindPackXrefs = FindCallsitesTo(addrWindPack, windPackXrefs, 8);
        for (size_t i = 0; i < nWindPackXrefs && !addrSceneFrameUpdate; ++i) {
            uintptr_t atmosphereFrame = FindFunctionStartViaUnwind(windPackXrefs[i]);
            if (!atmosphereFrame) continue;

            uintptr_t frameXrefs[32] = {};
            size_t nFrameXrefs = FindCallsitesTo(atmosphereFrame, frameXrefs, 32);
            for (size_t j = 0; j < nFrameXrefs && !addrSceneFrameUpdate; ++j) {
                uintptr_t candidate = FindFunctionStartViaUnwind(frameXrefs[j]);
                if (!candidate || candidate == atmosphereFrame) continue;
                if (!FindDirectCallToTargetInRange(candidate, 0x280, atmosphereFrame, nullptr)) continue;
                if (DiscoverSceneFrameLayout(candidate)) {
                    addrSceneFrameUpdate = candidate;
                    addrSceneAtmosphereFrame = atmosphereFrame;
                }
            }
        }
    }
    if (!addrSceneFrameUpdate) {
        addrSceneFrameUpdate = ScanModule(
            "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 70 B8 01 00 00 00 48 8B FA 2B 81 DC 02 00 00 48 8B D9"
        );
    }
    if (!addrSceneFrameUpdate) {
        addrSceneFrameUpdate = ScanModule(
            "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 70 B8 01 00 00 00 48 8B FA 2B 81 EC 02 00 00 48 8B D9"
        );
    }
    if (!addrSceneFrameUpdate) {
        // 2.0.0 keeps the scene constant-buffer copy but changed the frame prologue.
        // Resolve the enclosing function from the verified primary-scene copy instead.
        const uintptr_t sceneCopySite = ScanModule(
            "48 8B 8B ?? ?? ?? ?? 41 B8 ?? ?? 00 00 "
            "48 8B 93 ?? ?? ?? ?? 48 8B 49 60 E8 ?? ?? ?? ?? "
            "48 8B 8B ?? ?? ?? ?? 48 8D 93 ?? ?? ?? ?? 41 B8"
        );
        if (sceneCopySite) {
            const uintptr_t candidate = FindFunctionStartViaUnwind(sceneCopySite);
            if (candidate && DiscoverSceneFrameLayout(candidate)) {
                addrSceneFrameUpdate = candidate;
            }
        }
    }
    if (addrDeactivate) {
        CW_AOB_VERBOSE_LOG("[AOB] DeactivateEffect = %p\n", (void*)addrDeactivate);
    } else {
        Log("[W] DeactivateEffect not found (weather particle release may be delayed)\n");
    }
    if (addrSceneFrameUpdate && !DiscoverSceneFrameLayout(addrSceneFrameUpdate)) {
        Log("[W] SceneFrameUpdate layout validation failed\n");
        addrSceneFrameUpdate = 0;
    }
    if (addrSceneFrameUpdate) {
        CW_AOB_VERBOSE_LOG("[AOB] SceneFrameUpdate = %p\n", (void*)addrSceneFrameUpdate);
    } else {
        Log("[W] SceneFrameUpdate not found (celestial direction override unavailable)\n");
    }
    // The 2.01 component uses the same environment global but dispatches it
    // through vtable slot 0x60 instead of 0x40.
    uintptr_t envSite = tick + (is201WeatherTick ? 0x0B8 : 0x0B4);
    if(*reinterpret_cast<uint8_t*>(envSite)==0x48){
        g_pEnvManager=reinterpret_cast<uintptr_t*>(ReadRIP7(envSite));
        envManagerValidated = IsReadableAddress(reinterpret_cast<uintptr_t>(g_pEnvManager), sizeof(uintptr_t));
        CW_AOB_VERBOSE_LOG("[AOB] g_EnvManagerPtr = %p\n",(void*)g_pEnvManager);}
    if(!envManagerValidated){
        uintptr_t envGlobalSite = ScanModule(
            "48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 50 40 48 8B 88 F0 0E 00 00"
        );
        if(!envGlobalSite){
            envGlobalSite = ScanModule(
            "48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 50 40 48 8B 88 D8 0E 00 00"
            );
        }
        if(!envGlobalSite){
            envGlobalSite = ScanModule(
                "48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 50 40 48 8B 88 E0 0E 00 00"
            );
        }
        if(!envGlobalSite){
            envGlobalSite = ScanModule(
                "48 8B 0D ?? ?? ?? ?? 48 8B 01 FF 50 60 48 8B 88 E0 0E 00 00"
            );
        }
        if(envGlobalSite){
            g_pEnvManager=reinterpret_cast<uintptr_t*>(ReadRIP7(envGlobalSite));
            envManagerValidated = IsReadableAddress(reinterpret_cast<uintptr_t>(g_pEnvManager), sizeof(uintptr_t));
            CW_AOB_VERBOSE_LOG("[AOB] g_EnvManagerPtr(sig) = %p\n",(void*)g_pEnvManager);
        }}

    // g_NullSentinel from ProcessRainState
    if(addrProcessRain)
        for(int off=0;off<256;off++){
            auto*b=reinterpret_cast<uint8_t*>(addrProcessRain+off);
            if(b[0]==0x39&&b[1]==0x05){
                int32_t d=*reinterpret_cast<int32_t*>(b+2);
                g_pNullSentinel=reinterpret_cast<int*>(addrProcessRain+off+6+d);
                int sentinelValue = 0;
                nullSentinelValidated = IsReadableAddress(reinterpret_cast<uintptr_t>(g_pNullSentinel), sizeof(int));
                if (nullSentinelValidated) {
                    nullSentinelValidated = TryReadIntSafe(g_pNullSentinel, &sentinelValue);
                }
                CW_AOB_VERBOSE_LOG("[AOB] g_NullSentinel = %p (=0x%08X)\n",
                    (void*)g_pNullSentinel,(uint32_t)(g_pNullSentinel? sentinelValue:0));
                break;}}
    if(!nullSentinelValidated){
        // The 2.01 activation helper compares each handle at [self+0xFC]
        // against the shared sentinel loaded immediately before that compare.
        if (addrActivate) {
            for (int off = 0; off < 0x80; ++off) {
                auto* b = reinterpret_cast<uint8_t*>(addrActivate + off);
                if (b[0] == 0x8B && b[1] == 0x05 &&
                    b[6] == 0x39 && b[7] == 0x84 && b[8] == 0x99 &&
                    *reinterpret_cast<uint32_t*>(b + 9) == 0xFC) {
                    g_pNullSentinel = reinterpret_cast<int*>(ReadRIP6(addrActivate + off));
                    int sentinelValue = 0;
                    nullSentinelValidated = IsReadableAddress(reinterpret_cast<uintptr_t>(g_pNullSentinel), sizeof(int)) &&
                        TryReadIntSafe(g_pNullSentinel, &sentinelValue);
                    CW_AOB_VERBOSE_LOG("[AOB] g_NullSentinel(activation) = %p (=0x%08X)\n",
                        (void*)g_pNullSentinel, (uint32_t)(g_pNullSentinel ? sentinelValue : 0));
                    break;
                }
            }
        }
    }
    if(!nullSentinelValidated){
        uintptr_t nullSite = ScanModule(
            "8B 05 ?? ?? ?? ?? 48 8B F9 39 01"
        );
        if(nullSite){
            g_pNullSentinel=reinterpret_cast<int*>(ReadRIP6(nullSite));
            int sentinelValue = 0;
            nullSentinelValidated = IsReadableAddress(reinterpret_cast<uintptr_t>(g_pNullSentinel), sizeof(int));
            if(nullSentinelValidated){
                nullSentinelValidated = TryReadIntSafe(g_pNullSentinel, &sentinelValue);
            }
            CW_AOB_VERBOSE_LOG("[AOB] g_NullSentinel(sig) = %p (=0x%08X)\n",
                (void*)g_pNullSentinel,(uint32_t)(g_pNullSentinel? sentinelValue:0));
        }}

    // Time control runtime layout
    const bool timeReady = DiscoverTimeLayoutAOB();
    const bool nativeToastReady = ResolveNativeToastBridgeAOB();
    uintptr_t addrMinimapRegionLabels = ScanModule(
        "66 44 89 44 24 18 66 89 54 24 10 55 53 56 57 41 56 "
        "48 8D AC 24 80 FD FF FF 48 81 EC 80 03 00 00 "
        "41 0F B7 F8 0F B7 DA 4C 8B F1 BE FF FF 00 00"
    );
    if (!addrMinimapRegionLabels) {
        // 2.01.00: same area/sub-area label routine with one additional saved register.
        addrMinimapRegionLabels = ScanModule(
            "66 44 89 44 24 18 66 89 54 24 10 55 53 56 57 41 54 41 56 41 57 "
            "48 8D AC 24 80 FD FF FF 48 81 EC 80 03 00 00 "
            "41 0F B7 F8 0F B7 DA 4C 8B F9 41 BE FF FF 00 00"
        );
    }
    if (!addrMinimapRegionLabels) {
        // DLC 1.0.0.3392: the ids are no longer spilled to the home area.
        addrMinimapRegionLabels = ScanModule(
            "48 89 5C 24 08 48 89 74 24 18 55 57 41 54 41 56 41 57 "
            "48 8D AC 24 80 FD FF FF 48 81 EC 80 03 00 00 "
            "41 0F B7 F8 0F B7 DA 4C 8B F9 44 8B E3 41 BE FF FF 00 00"
        );
    }
    if (!addrMinimapRegionLabels) {
        // 1.0.0.3840 (2.06.00): area/sub-area ids arrive in ebx/edi and the
        // 0xFFFF sentinel is in r12d; the two compares are reordered.
        addrMinimapRegionLabels = ScanModule(
            "48 89 5C 24 08 48 89 74 24 18 55 57 41 54 41 56 41 57 "
            "48 8D AC 24 80 FD FF FF 48 81 EC 80 03 00 00 "
            "41 0F B7 D8 0F B7 FA 4C 8B F9 41 BC FF FF 00 00 "
            "41 3B FC 0F 85 ?? ?? ?? ?? 66 41 3B DC 0F 85 ?? ?? ?? ??"
        );
    }
    uintptr_t addrMinimapGameTimeUpdate = ScanModule(
        "48 89 5C 24 ?? 48 89 4C 24 ?? 55 56 57 41 54 41 55 41 56 41 57 "
        "48 8D AC 24 ?? ?? FF FF 48 81 EC ?? 03 00 00 4C 8B F9 "
        "48 83 B9 ?? 03 00 00 00 0F 84"
    );
    if (!addrMinimapGameTimeUpdate) {
        // 2.01.00: anchor the minimap clock handler on its UI field guard and
        // event payload access (eventContext + 0x18), not its moving frame size.
        addrMinimapGameTimeUpdate = ScanModule(
            "48 89 5C 24 ?? 48 89 4C 24 ?? 55 56 57 41 54 41 55 41 56 41 57 "
            "48 8D AC 24 ?? ?? FF FF 48 81 EC ?? 03 00 00 "
            "48 83 B9 C0 03 00 00 00 0F 84 ?? ?? 00 00 "
            "C5 FA 10 99 ?? 05 00 00 48 8B 42 18 44 8B 40 04"
        );
    }
    if (!addrMinimapGameTimeUpdate) {
        // DLC 1.0.0.3392: the UI fields moved by 0x20 and the hour lands in ecx.
        addrMinimapGameTimeUpdate = ScanModule(
            "48 89 5C 24 ?? 48 89 4C 24 ?? 55 56 57 41 54 41 55 41 56 41 57 "
            "48 8D AC 24 ?? ?? FF FF 48 81 EC ?? 03 00 00 "
            "48 83 B9 E0 03 00 00 00 0F 84 ?? ?? 00 00 "
            "4C 8D 81 ?? 05 00 00 C4 C1 7A 10 18 48 8B 42 18 8B 48 04"
        );
    }
    uintptr_t addrGameTimeGetter = 0;
    uintptr_t addrGameFieldInfoResolver = 0;
#if !defined(CW_WIND_ONLY)
    addrGameTimeGetter = ScanModule(
        "48 89 5C 24 10 57 48 83 EC 60 48 8B 01 48 8B FA "
        "48 8D 54 24 70 48 8B D9 FF 50 60 B8 FF FF 00 00"
    );
    if (!addrGameTimeGetter) {
        addrGameTimeGetter = ScanModule(
        "48 89 5C 24 10 57 48 83 EC 60 48 8B 01 48 8B FA "
        "48 8D 54 24 70 48 8B D9 FF 50 50 B8 FF FF 00 00"
        );
    }
    if (!addrGameTimeGetter) {
        addrGameTimeGetter = ScanModule(
            "48 89 5C 24 10 57 48 83 EC 60 48 8B 01 48 8B FA "
            "48 8D 54 24 70 48 8B D9 FF 50 58 B8 FF FF 00 00"
        );
    }
    if (!addrGameTimeGetter) {
        // DLC 1.0.0.3392: the area id goes to the field-info resolver by value (edx).
        addrGameTimeGetter = ScanModule(
            "48 89 5C 24 10 57 48 83 EC 60 48 8B 01 48 8B FA "
            "48 8D 54 24 70 48 8B D9 FF 50 60 0F B7 54 24 70 81 FA FF FF 00 00"
        );
        g_gameFieldInfoResolverById = addrGameTimeGetter != 0;
    }
    if (addrGameTimeGetter) {
        addrGameFieldInfoResolver = ReadFirstDirectCallInRange(addrGameTimeGetter, 0x20, 0x50);
    }
    if (!addrGameFieldInfoResolver) {
        addrGameFieldInfoResolver = ScanModule(
            "48 89 5C 24 ?? 48 89 6C 24 ?? 56 57 41 56 48 83 EC ?? "
            "0F B7 39 48 8B 1D ?? ?? ?? ?? 3B 7B ??"
        );
    }
    if (addrGameTimeGetter &&
        (!DiscoverGameClockLayout(addrGameTimeGetter) || !DiscoverGameClockCommitPath())) {
        addrGameTimeGetter = 0;
        addrGameFieldInfoResolver = 0;
    }
#endif
    if (addrMinimapRegionLabels) {
        CW_AOB_VERBOSE_LOG("[AOB] MinimapRegionLabels = %p\n", (void*)addrMinimapRegionLabels);
    } else {
        Log("[W] MinimapRegionLabels not found (game HUD region ID resolver disabled)\n");
    }
    if (addrMinimapGameTimeUpdate) {
        CW_AOB_VERBOSE_LOG("[AOB] MinimapGameTimeUpdate = %p\n", (void*)addrMinimapGameTimeUpdate);
    } else {
        Log("[W] MinimapGameTimeUpdate not found (game HUD time source disabled)\n");
    }
    if (addrGameTimeGetter) {
        CW_AOB_VERBOSE_LOG("[AOB] GameTimeGetter = %p\n", (void*)addrGameTimeGetter);
    } else {
        Log("[W] GameTimeGetter not found (real in-game time controls disabled)\n");
    }
    if (addrGameFieldInfoResolver) {
        CW_AOB_VERBOSE_LOG("[AOB] GameFieldInfoResolver = %p\n", (void*)addrGameFieldInfoResolver);
    } else {
        Log("[W] GameFieldInfoResolver not found (native time writeback disabled)\n");
    }

    g_pActivateEffect = reinterpret_cast<ActivateEffect_fn>(addrActivate);
    g_pDeactivateEffect = reinterpret_cast<DeactivateEffect_fn>(addrDeactivate);
    g_pSetIntensity   = reinterpret_cast<SetIntensity_fn>  (addrSetIntensity);
    g_pGameFieldInfoResolver = reinterpret_cast<GameFieldInfoResolver_fn>(addrGameFieldInfoResolver);
#if !defined(CW_WIND_ONLY)
    g_pOrigGetRainIntensity = reinterpret_cast<GetWeatherIntensity_fn>(rain);
#endif
    if (EnableWeatherTickHook()) {
        InstallHook((void*)tick,(void*)&Hooked_WeatherTick,
                    (void**)&g_pOriginalTick,"WeatherTick",false);
        if (!g_pOriginalTick) {
            InstallWeatherTickVtableHook(tick);
        }
    } else {
#if defined(CW_WIND_ONLY)
        Log("[AOB] Wind Only build: WeatherTick hook not installed\n");
#else
        Log("[W] WeatherTick hook disabled for stability\n");
#endif
    }

    if (EnableIntensityHooks()) {
#if !defined(CW_WIND_ONLY)
        if (addrWeatherCompose) {
            InstallHook((void*)addrWeatherCompose, (void*)&Hooked_WeatherCompose,
                        (void**)&g_pOrigWeatherCompose, "WeatherCompose", false);
#if defined(CW_DEV_BUILD)
            InstallDevCompositorDetour(g_devCompositor, g_devCompositorCallsite);
#endif
        }
#if !defined(CW_WIND_ONLY)
        // The water table is only touched when this reader of it still has the known shape:
        // container slot +0x30, _cascadeSize1 at +0x88 (null fallback 0xB0).
        g_waterTableReady.store(false);
        if (g_pOrigWeatherCompose && g_weatherTableSlotOffset == 0x20) {
            size_t matches = 0;
            const uintptr_t waterSite = ScanModuleUnique(
                "48 8B 41 60 48 8D 48 30 41 B8 58 00 00 00 48 85 C0 49 0F 44 C8 "
                "48 8B 01 48 8D 88 88 00 00 00 BA B0 00 00 00",
                matches);
            g_waterTableReady.store(waterSite != 0);
            if (!waterSite) Log("[W] water table layout not confirmed (matches=%zu); Water tab disabled\n", matches);
        }
#endif
#endif
        if(addrGetDust)
            InstallHook((void*)addrGetDust,(void*)&Hooked_GetDustIntensity,
                        (void**)&g_pOrigGetDustIntensity,"GetDustIntensity",false);
    }
    if (EnableWindHooks() || EnableSceneFrameHook()) {
        if(EnableSceneFrameHook() && addrSceneFrameUpdate)
            InstallHook((void*)addrSceneFrameUpdate,(void*)&Hooked_SceneFrameUpdate,
                        (void**)&g_pOrigSceneFrameUpdate,"SceneFrameUpdate",false);
    }
    if (EnableRegionHook()) {
        if(addrMinimapRegionLabels)
            InstallHook((void*)addrMinimapRegionLabels,(void*)&Hooked_MinimapRegionLabels,
                        (void**)&g_pOrigMinimapRegionLabels,"MinimapRegionLabels",false);
        if(addrMinimapGameTimeUpdate)
            InstallHook((void*)addrMinimapGameTimeUpdate,(void*)&Hooked_MinimapGameTimeUpdate,
                        (void**)&g_pOrigMinimapGameTimeUpdate,"MinimapGameTimeUpdate",false);
    }
    if (EnableGameTimeHooks() && addrGameTimeGetter) {
        InstallHook((void*)addrGameTimeGetter, (void*)&Hooked_GameTimeGetter,
                    (void**)&g_pOrigGameTimeGetter, "GameTimeGetter", false);
    }
    if (!DevLaunchOptionIsFullProfile()) {
#if defined(CW_DEV_BUILD)
        Log("[dev] Hook isolation active: option=%s tick=%d intensity=%d wind=%d sceneFrame=%d region=%d\n",
            DevLaunchOptionName(g_devLaunchOption.load()),
            EnableWeatherTickHook() ? 1 : 0,
            EnableIntensityHooks() ? 1 : 0,
            EnableWindHooks() ? 1 : 0,
            EnableSceneFrameHook() ? 1 : 0,
            EnableRegionHook() ? 1 : 0);
#else
        Log("[W] Gameplay hooks isolation active\n");
#endif
    }
    const bool weatherTickReady = tick && g_pOriginalTick;
    SetAobTargetHealth(AobTargetId::WeatherTick,
        weatherTickReady ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        tick,
        !weatherTickReady ? "required hook missing"
            : (g_pWeatherTickVtableSlot ? "vtable hook installed" : "direct hook installed"));

    const bool weatherComposeReady = addrWeatherCompose && g_pOrigWeatherCompose;
    SetAobTargetHealth(AobTargetId::WeatherCompose,
        weatherComposeReady ? RuntimeHealthState::Ready : RuntimeHealthState::Degraded,
        addrWeatherCompose,
        weatherComposeReady ? "finalized weather-table hook installed" : "weather-table override unavailable");

    SetAobTargetHealth(AobTargetId::GetRainIntensity,
        (rain && g_pOrigGetRainIntensity)
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        rain,
        !(rain && g_pOrigGetRainIntensity) ? "native getter unavailable"
            : "resolved as thunder scheduler helper; no detour installed");

    SetAobTargetHealth(AobTargetId::GetSnowIntensity,
        addrGetSnow
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        addrGetSnow,
        !addrGetSnow ? "native accessor unresolved"
            : "resolved; finalized weather-table path active");

    SetAobTargetHealth(AobTargetId::GetDustIntensity,
        (addrGetDust && g_pOrigGetDustIntensity)
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        addrGetDust,
        !(addrGetDust && g_pOrigGetDustIntensity) ? "unresolved or hook failed"
            : "hook installed");

    const bool processWindResolved = addrProcessWind != 0;
    SetAobTargetHealth(AobTargetId::ProcessWindState,
        processWindResolved
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        addrProcessWind,
        !processWindResolved ? "native weather-audio function unresolved"
            : (processWindFallbackUsed ? "signature-resolved; no detour required"
                                       : "resolved; no detour required"));

    SetAobTargetHealth(AobTargetId::ActivateEffect,
        addrActivate
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        addrActivate,
        !addrActivate ? "Tick+0x2AA unresolved"
            : "resolved");

    SetAobTargetHealth(AobTargetId::SetIntensity,
        addrSetIntensity
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        addrSetIntensity,
        !addrSetIntensity ? "Tick+0x2CC unresolved"
            : "resolved");

    const bool windPackResolved = addrWindPack != 0;
    SetAobTargetHealth(AobTargetId::WindPack,
        windPackResolved
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        addrWindPack,
        !windPackResolved ? "native atmosphere packer unresolved"
            : "resolved as atmosphere-layout anchor; no detour installed");

    const bool sceneFrameInstalled = addrSceneFrameUpdate && g_pOrigSceneFrameUpdate;
    SetAobTargetHealth(AobTargetId::SceneFrameUpdate,
        sceneFrameInstalled
            ? RuntimeHealthState::Ready
            : RuntimeHealthState::Disabled,
        addrSceneFrameUpdate,
        !sceneFrameInstalled ? "scene constant buffer hook unavailable"
            : "hook installed");

    SetAobTargetHealth(AobTargetId::EnvManagerPtr,
        envManagerValidated ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        reinterpret_cast<uintptr_t>(g_pEnvManager),
        envManagerValidated ? "RIP global pointer storage validated" : "global pointer storage unresolved");

    SetAobTargetHealth(AobTargetId::NullSentinel,
        nullSentinelValidated ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        reinterpret_cast<uintptr_t>(g_pNullSentinel),
        nullSentinelValidated ? "sentinel pointer validated" : "sentinel pointer unresolved");

    SetAobTargetHealth(AobTargetId::TimeStores,
        timeReady ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        g_addrTimeLowerHandler,
        timeReady ? "lower/upper limit stores resolved" : "time lower/upper stores unresolved");

    SetAobTargetHealth(AobTargetId::TimeDebugHandler,
        !timeReady ? RuntimeHealthState::Disabled
            : RuntimeHealthState::Ready,
        g_addrTimeDebugHandler,
        !timeReady ? "time debug handler unresolved"
            : (g_addrTimeDebugHandler ? "debug handler + vtable offsets ready" : "default vtable offsets active"));

    SetAobTargetHealth(AobTargetId::NativeToast,
        nativeToastReady ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        g_pNativeToastShowAlert
            ? reinterpret_cast<uintptr_t>(g_pNativeToastShowAlert)
            : reinterpret_cast<uintptr_t>(g_pNativeToastRootGlobal),
        nativeToastReady ? "native toast bridge ready" : "native toast bridge unavailable");

    const bool minimapRegionInstalled = addrMinimapRegionLabels && g_pOrigMinimapRegionLabels;
    SetAobTargetHealth(AobTargetId::MinimapRegionLabels,
        minimapRegionInstalled ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        addrMinimapRegionLabels,
        minimapRegionInstalled ? "game HUD region ID hook installed" : "game HUD region ID hook unavailable");

    const bool minimapGameTimeInstalled = addrMinimapGameTimeUpdate && g_pOrigMinimapGameTimeUpdate;
    SetAobTargetHealth(AobTargetId::MinimapGameTimeUpdate,
        minimapGameTimeInstalled ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        addrMinimapGameTimeUpdate,
        minimapGameTimeInstalled ? "game HUD time hook installed" : "game HUD time hook unavailable");

    const bool gameTimeGetterInstalled = addrGameTimeGetter && g_pOrigGameTimeGetter;
    SetAobTargetHealth(AobTargetId::GameTimeGetter,
        gameTimeGetterInstalled ? RuntimeHealthState::Ready : RuntimeHealthState::Disabled,
        addrGameTimeGetter,
        gameTimeGetterInstalled ? "real game time getter hook installed" : "real game time getter unavailable");

    RecomputeRuntimeHealthSummary();
    LogRuntimeHealthSummary();
    return true;
}


