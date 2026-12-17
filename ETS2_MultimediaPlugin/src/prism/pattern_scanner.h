#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace pts::prism {

uintptr_t FindPattern(const char* moduleName, const std::string& idaPattern);
bool PatchBytes(uintptr_t address, const std::vector<uint8_t>& bytes, std::vector<uint8_t>* outOriginal = nullptr);

} // namespace pts::prism
