#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace pts::prism {

struct PatternConfig {
    std::string memserverQueuePattern;
    std::string gpsRenderCheckPattern;
    std::string dashboardRenderCheckPattern;
    std::string customRenderCheckPattern;
    std::string executeCommandPattern;
};

struct PrismDebugInfo {
    bool queueHooked = false;
    bool gpsFound = false;
    bool dashFound = false;
    bool customFound = false;
    bool execCmdFound = false;
    uint64_t queueCalls = 0;
    uint64_t queueItemsSeen = 0;
    std::vector<std::string> recentPaths;
};

bool InitializePrismHooks(const PatternConfig& cfg);
void ShutdownPrismHooks();

void SetForceGpsRender(bool force);
void SetForceDashboardRender(bool force);
void SetForceCustomRender(bool force);

bool ExecuteConsoleCommand(const char* cmd);

PrismDebugInfo GetDebugInfo();

// Birden fazla yol '|' ile ayrilabilir, '*' joker karakter desteklenir (buyuk/kucuk harf duyarsiz).
bool PathMatchesPattern(const std::string& patterns, const std::string& path);

// Oyunun yukledigi /vehicle/ altindaki .tobj yollarini tobj_paths.log dosyasina yazar ve bellekte tutar.
void SetPathLogFile(const std::string& path);
// filter: bosluk ile ayrilmis anahtar kelimeler (herhangi biri gecerse listelenir, bos = hepsi)
std::vector<std::string> GetSeenVehiclePaths(const std::string& filter);

} // namespace pts::prism
