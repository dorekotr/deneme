#include "pattern_scanner.h"
#include <windows.h>
#include <psapi.h>
#include <sstream>
#include <cstring>

namespace pts::prism {

static std::vector<int> ParseIdaPattern(const std::string& pattern) {
    std::vector<int> bytes;
    std::istringstream iss(pattern);
    std::string token;
    while (iss >> token) {
        if (token == "?" || token == "??") {
            bytes.push_back(-1);
        } else {
            bytes.push_back(static_cast<int>(std::strtoul(token.c_str(), nullptr, 16)));
        }
    }
    return bytes;
}

uintptr_t FindPattern(const char* moduleName, const std::string& idaPattern) {
    if (idaPattern.empty()) return 0;

    HMODULE hMod = moduleName ? GetModuleHandleA(moduleName) : GetModuleHandleA(nullptr);
    if (!hMod) return 0;

    MODULEINFO modInfo{};
    if (!GetModuleInformation(GetCurrentProcess(), hMod, &modInfo, sizeof(modInfo))) {
        return 0;
    }

    auto* base = static_cast<const uint8_t*>(modInfo.lpBaseOfDll);
    size_t size = modInfo.SizeOfImage;
    auto patternBytes = ParseIdaPattern(idaPattern);
    if (patternBytes.empty() || patternBytes.size() > size) return 0;

    for (size_t i = 0; i <= size - patternBytes.size(); ++i) {
        bool found = true;
        for (size_t j = 0; j < patternBytes.size(); ++j) {
            if (patternBytes[j] != -1 && base[i + j] != static_cast<uint8_t>(patternBytes[j])) {
                found = false;
                break;
            }
        }
        if (found) {
            return reinterpret_cast<uintptr_t>(base + i);
        }
    }
    return 0;
}

bool PatchBytes(uintptr_t address, const std::vector<uint8_t>& bytes, std::vector<uint8_t>* outOriginal) {
    if (!address || bytes.empty()) return false;

    DWORD oldProtect = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(address), bytes.size(), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }

    if (outOriginal) {
        outOriginal->resize(bytes.size());
        std::memcpy(outOriginal->data(), reinterpret_cast<const void*>(address), bytes.size());
    }

    std::memcpy(reinterpret_cast<void*>(address), bytes.data(), bytes.size());
    VirtualProtect(reinterpret_cast<void*>(address), bytes.size(), oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.size());
    return true;
}

} // namespace pts::prism
