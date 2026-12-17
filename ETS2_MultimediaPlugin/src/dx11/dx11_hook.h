#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

namespace pts::dx11 {

struct Dx11DebugInfo {
    uint64_t texCreateCalls = 0;
    uint64_t texMatchedCount = 0;
    std::string lastFpInfo;
};

bool InitializeDX11Hooks(int toggleVk = VK_F8, bool requireCtrl = true);
void ShutdownDX11Hooks();
Dx11DebugInfo GetDebugInfo();

} // namespace pts::dx11
