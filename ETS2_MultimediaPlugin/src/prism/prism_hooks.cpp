#include "prism_hooks.h"
#include "prism_types.h"
#include "pattern_scanner.h"
#include "../dx11/screen_manager.h"
#include <MinHook.h>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <set>
#include <string_view>
#include <vector>

namespace pts::prism {

static constexpr const char* DEFAULT_QUEUE_PATTERN    = "48 8D 68 ?? 48 81 EC ?? ?? ?? ?? 48 8B F9 4C";
static constexpr const char* DEFAULT_GPS_PATTERN      = "49 8B 96 ?? ?? ?? ?? 48 85 D2 0F 84 ?? ?? ?? ?? 4D 8B 86";
static constexpr const char* DEFAULT_DASH_PATTERN     = "4C 8D 3D ?? ?? ?? ?? 48 85 D2 0F 84";
static constexpr const char* DEFAULT_CUSTOM_PATTERN   = "49 3B F6 74 78 45 84 E4 4D 0F 45 FD";
static constexpr const char* DEFAULT_EXEC_CMD_PATTERN = "40 53 48 81 EC 40 ?? ?? ?? 48 8B D9 83 FA FF";

using MemserverQueueProcFn = char(__fastcall*)(uint8_t* memserver);
using ExecuteCommandFn = char(__fastcall*)(const char** cmd, int arg);

static MemserverQueueProcFn g_origQueueProc = nullptr;
static ExecuteCommandFn g_executeCommand = nullptr;
static uintptr_t g_queueProcAddr = 0;
static bool g_queueHooked = false;

static uintptr_t g_gpsPatchAddr = 0;
static std::vector<uint8_t> g_gpsOrigBytes;

static uintptr_t g_dashPatchAddr = 0;
static std::vector<uint8_t> g_dashOrigBytes;

static uintptr_t g_customPatchAddr = 0;
static std::vector<uint8_t> g_customOrigBytes;

static std::atomic<uint64_t> g_queueCalls{ 0 };
static std::atomic<uint64_t> g_queueItemsSeen{ 0 };
static std::mutex g_debugMutex;
static std::vector<std::string> g_recentPaths;

static void RecordPath(const std::string& p) {
    std::lock_guard<std::mutex> lock(g_debugMutex);
    if (!g_recentPaths.empty() && g_recentPaths.back() == p) return;
    g_recentPaths.push_back(p);
    if (g_recentPaths.size() > 6) {
        g_recentPaths.erase(g_recentPaths.begin());
    }
}


static std::set<std::string> g_seenVehiclePaths;
static std::string g_pathLogFile;

static std::string ToLowerStr(std::string v) {
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return v;
}

static bool WildMatchI(const char* p, const char* s) {
    const char* star = nullptr;
    const char* ss = s;
    while (*s) {
        if (*p == '*') { star = p++; ss = s; }
        else if (std::tolower(static_cast<unsigned char>(*p)) == std::tolower(static_cast<unsigned char>(*s))) { ++p; ++s; }
        else if (star) { p = star + 1; s = ++ss; }
        else return false;
    }
    while (*p == '*') ++p;
    return *p == '\0';
}

bool PathMatchesPattern(const std::string& patterns, const std::string& path) {
    size_t start = 0;
    while (start <= patterns.size()) {
        size_t end = patterns.find('|', start);
        if (end == std::string::npos) end = patterns.size();
        std::string one = patterns.substr(start, end - start);
        if (!one.empty() && WildMatchI(one.c_str(), path.c_str())) return true;
        start = end + 1;
    }
    return false;
}

void SetPathLogFile(const std::string& path) {
    std::lock_guard<std::mutex> lock(g_debugMutex);
    g_pathLogFile = path;
}

static FILE* g_pathLogHandle = nullptr;
static unsigned g_pathLogPending = 0;

static void NoteVehiclePath(const std::string& p) {
    // Not: /vehicle/ disinda kalan yollar da (ekran dokulari baska klasorde olabilir) kaydedilir.
    std::lock_guard<std::mutex> lock(g_debugMutex);
    if (g_seenVehiclePaths.size() > 40000) return;
    if (!g_seenVehiclePaths.insert(p).second) return;
    if (!g_pathLogFile.empty() && !g_pathLogHandle) {
        g_pathLogHandle = std::fopen(g_pathLogFile.c_str(), "w");
    }
    if (g_pathLogHandle) {
        std::fprintf(g_pathLogHandle, "%s\n", p.c_str());
        if (++g_pathLogPending >= 50) { std::fflush(g_pathLogHandle); g_pathLogPending = 0; }
    }
}

std::vector<std::string> GetSeenVehiclePaths(const std::string& filter) {
    std::vector<std::string> keys;
    {
        std::string cur;
        for (char c : ToLowerStr(filter)) {
            if (c == ' ' || c == ',' || c == ';') { if (!cur.empty()) keys.push_back(cur); cur.clear(); }
            else cur.push_back(c);
        }
        if (!cur.empty()) keys.push_back(cur);
    }
    std::vector<std::string> out;
    std::lock_guard<std::mutex> lock(g_debugMutex);
    if (g_pathLogHandle) { std::fflush(g_pathLogHandle); g_pathLogPending = 0; }
    for (const auto& p : g_seenVehiclePaths) {
        if (keys.empty()) { out.push_back(p); continue; }
        std::string lp = ToLowerStr(p);
        for (const auto& k : keys) {
            if (lp.find(k) != std::string::npos) { out.push_back(p); break; }
        }
    }
    return out;
}

static char __fastcall HookedMemserverQueueProcessor(uint8_t* memserver) {
    g_queueCalls.fetch_add(1, std::memory_order_relaxed);

    if (memserver) {
        auto* first_node = *reinterpret_cast<list_node_t<mem_tobj_t>**>(memserver + 0x170);
        void* fake_node = reinterpret_cast<void*>(memserver + 0x180);

        if (first_node && first_node != fake_node) {
            list_node_t<mem_tobj_t>* target = first_node;
            std::lock_guard<std::mutex> lock(ScreenManager::Get().Mutex());

            while (target && target != fake_node) {
                mem_tobj_t* tobj = target->m_item;
                if (tobj && tobj->m_file_path.m_string) {
                    g_queueItemsSeen.fetch_add(1, std::memory_order_relaxed);
                    std::string_view currentPath(tobj->m_file_path.m_string);
                    RecordPath(std::string(currentPath));
                    NoteVehiclePath(std::string(currentPath));

                    for (auto& screen : ScreenManager::Get().Screens()) {
                        if (!screen.enabled) continue;

                        if (PathMatchesPattern(screen.originalTexturePath, std::string(currentPath))) {
                            tobj->m_file_path.allocate(screen.overrideTexturePath.size() + 1);
                            std::memcpy(tobj->m_file_path.m_string, screen.overrideTexturePath.data(), screen.overrideTexturePath.size());
                            tobj->m_file_path.m_string[screen.overrideTexturePath.size()] = '\0';
                            tobj->m_file_path.m_size = static_cast<uint32_t>(screen.overrideTexturePath.size());
                            screen.redirectedCount++;
                            break;
                        }
                    }
                }
                target = target->m_next;
            }
        }
    }

    return g_origQueueProc ? g_origQueueProc(memserver) : 0;
}

bool InitializePrismHooks(const PatternConfig& cfg) {
    std::string queuePat = cfg.memserverQueuePattern.empty() ? DEFAULT_QUEUE_PATTERN : cfg.memserverQueuePattern;
    std::string gpsPat   = cfg.gpsRenderCheckPattern.empty() ? DEFAULT_GPS_PATTERN : cfg.gpsRenderCheckPattern;
    std::string dashPat  = cfg.dashboardRenderCheckPattern.empty() ? DEFAULT_DASH_PATTERN : cfg.dashboardRenderCheckPattern;
    std::string custPat  = cfg.customRenderCheckPattern.empty() ? DEFAULT_CUSTOM_PATTERN : cfg.customRenderCheckPattern;
    std::string execPat  = cfg.executeCommandPattern.empty() ? DEFAULT_EXEC_CMD_PATTERN : cfg.executeCommandPattern;

    uintptr_t foundQueue = FindPattern(nullptr, queuePat);
    if (foundQueue > 19) {
        g_queueProcAddr = foundQueue - 19;
        if (MH_CreateHook(reinterpret_cast<void*>(g_queueProcAddr),
                          reinterpret_cast<void*>(&HookedMemserverQueueProcessor),
                          reinterpret_cast<void**>(&g_origQueueProc)) == MH_OK) {
            if (MH_EnableHook(reinterpret_cast<void*>(g_queueProcAddr)) == MH_OK) {
                g_queueHooked = true;
            }
        }
    }

    if (uintptr_t gpsFound = FindPattern(nullptr, gpsPat)) {
        g_gpsPatchAddr = gpsFound + 10;
    }
    if (uintptr_t dashFound = FindPattern(nullptr, dashPat)) {
        g_dashPatchAddr = dashFound + 10;
    }
    if (uintptr_t custFound = FindPattern(nullptr, custPat)) {
        g_customPatchAddr = custFound + 3;
    }
    if (uintptr_t execFound = FindPattern(nullptr, execPat)) {
        g_executeCommand = reinterpret_cast<ExecuteCommandFn>(execFound);
    }

    return g_queueHooked;
}

void ShutdownPrismHooks() {
    {
        std::lock_guard<std::mutex> lock(g_debugMutex);
        if (g_pathLogHandle) { std::fclose(g_pathLogHandle); g_pathLogHandle = nullptr; }
    }
    SetForceGpsRender(false);
    SetForceDashboardRender(false);
    SetForceCustomRender(false);
    g_executeCommand = nullptr;

    if (g_queueProcAddr) {
        MH_DisableHook(reinterpret_cast<void*>(g_queueProcAddr));
        MH_RemoveHook(reinterpret_cast<void*>(g_queueProcAddr));
        g_queueProcAddr = 0;
        g_queueHooked = false;
    }
}

static void ToggleNearJePatch(uintptr_t addr, std::vector<uint8_t>& origBytes, bool enable) {
    if (!addr) return;
    if (enable) {
        if (origBytes.empty()) {
            PatchBytes(addr, { 0x90, 0xE9 }, &origBytes);
        }
    } else if (!origBytes.empty()) {
        PatchBytes(addr, origBytes, nullptr);
        origBytes.clear();
    }
}

static void ToggleShortJePatch(uintptr_t addr, std::vector<uint8_t>& origBytes, bool enable) {
    if (!addr) return;
    if (enable) {
        if (origBytes.empty()) {
            PatchBytes(addr, { 0xEB }, &origBytes);
        }
    } else if (!origBytes.empty()) {
        PatchBytes(addr, origBytes, nullptr);
        origBytes.clear();
    }
}

void SetForceGpsRender(bool force) {
    ToggleNearJePatch(g_gpsPatchAddr, g_gpsOrigBytes, force);
}

void SetForceDashboardRender(bool force) {
    ToggleNearJePatch(g_dashPatchAddr, g_dashOrigBytes, force);
}

void SetForceCustomRender(bool force) {
    ToggleShortJePatch(g_customPatchAddr, g_customOrigBytes, force);
}

bool ExecuteConsoleCommand(const char* cmd) {
    if (!g_executeCommand || !cmd || !*cmd) return false;
    const char* strPtr = cmd;
    g_executeCommand(&strPtr, -1);
    return true;
}

PrismDebugInfo GetDebugInfo() {
    PrismDebugInfo info;
    info.queueHooked = g_queueHooked;
    info.gpsFound = (g_gpsPatchAddr != 0);
    info.dashFound = (g_dashPatchAddr != 0);
    info.customFound = (g_customPatchAddr != 0);
    info.execCmdFound = (g_executeCommand != nullptr);
    info.queueCalls = g_queueCalls.load(std::memory_order_relaxed);
    info.queueItemsSeen = g_queueItemsSeen.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(g_debugMutex);
        info.recentPaths = g_recentPaths;
    }
    return info;
}

} // namespace pts::prism
