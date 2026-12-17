#pragma once
#include "../sources/content_source.h"
#include "../sources/window_source.h"
#include <d3d11.h>
#include <windows.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <cstring>

namespace pts {

enum class ScreenKind {
    GPS = 0,
    Dashboard,
    Custom
};

struct ScreenSlot {
    int id = 0;
    std::string name;
    ScreenKind kind = ScreenKind::GPS;

    std::string originalTexturePath = "/vehicle/truck/share/gps.tobj";
    std::string overrideTexturePath = "/home/PrismTextureStreamer/gps.tobj";

    uint32_t fingerprintWidth = 64;
    uint32_t fingerprintHeight = 2048;

    uint32_t targetWidth = 1024;
    uint32_t targetHeight = 512;
    bool flipVertical = false;
    bool enabled = true;

    std::string processName;
    uint32_t fps = 30;

    uint32_t redirectedCount = 0;
    ID3D11Texture2D* liveTexture = nullptr;
    ID3D11DeviceContext* immediateContext = nullptr;

    std::shared_ptr<IContentSource> source;
    uint64_t lastFrameIndex = 0;
};

class ScreenManager {
public:
    static ScreenManager& Get() {
        static ScreenManager instance;
        return instance;
    }

    void SetConfigPath(std::string path) { m_configPath = std::move(path); }
    const std::string& GetConfigPath() const { return m_configPath; }

    std::mutex& Mutex() { return m_mutex; }
    std::vector<ScreenSlot>& Screens() { return m_screens; }

    int AddScreen(const ScreenSlot& slot, bool save = true) {
        int assignedId = 0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            ScreenSlot s = slot;
            s.id = ++m_nextId;
            assignedId = s.id;
            m_screens.push_back(std::move(s));
        }
        if (save) SaveConfig();
        return assignedId;
    }

    // Aynı orijinal .tobj yoluna sahip bir slot zaten varsa (örn. açılışta zorla eklenen GPS slotu),
    // mevcut yakalanmış dokuyu koruyarak pencere kaynağını üzerine bağlar.
    bool AttachOrAddScreen(const ScreenSlot& slot, bool& outWasExisting) {
        outWasExisting = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (auto& existing : m_screens) {
                if (existing.kind == slot.kind &&
                    _stricmp(existing.originalTexturePath.c_str(), slot.originalTexturePath.c_str()) == 0) {
                    if (existing.source) existing.source->Stop();
                    existing.processName = slot.processName;
                    existing.fps = slot.fps;
                    existing.flipVertical = slot.flipVertical;
                    existing.source = slot.source;
                    existing.lastFrameIndex = 0;
                    existing.enabled = true;
                    outWasExisting = true;
                    break;
                }
            }
            if (!outWasExisting) {
                ScreenSlot s = slot;
                s.id = ++m_nextId;
                m_screens.push_back(std::move(s));
            }
        }
        SaveConfig();
        return true;
    }

    void RemoveScreen(int id) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (auto it = m_screens.begin(); it != m_screens.end(); ++it) {
                if (it->id == id) {
                    if (it->source) it->source->Stop();
                    if (it->liveTexture) it->liveTexture->Release();
                    if (it->immediateContext) it->immediateContext->Release();
                    m_screens.erase(it);
                    break;
                }
            }
        }
        SaveConfig();
    }

    void ResetTexturesForReload() {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& s : m_screens) {
            if (s.liveTexture) {
                s.liveTexture->Release();
                s.liveTexture = nullptr;
            }
            if (s.immediateContext) {
                s.immediateContext->Release();
                s.immediateContext = nullptr;
            }
            s.redirectedCount = 0;
            s.lastFrameIndex = 0;
        }
    }

    void SaveConfig() {
        if (m_configPath.empty()) return;
        std::lock_guard<std::mutex> lock(m_mutex);

        DeleteFileA(m_configPath.c_str());
        WritePrivateProfileStringA("General", "count", std::to_string(m_screens.size()).c_str(), m_configPath.c_str());

        for (size_t i = 0; i < m_screens.size(); ++i) {
            const auto& s = m_screens[i];
            std::string sec = "Screen" + std::to_string(i);
            WritePrivateProfileStringA(sec.c_str(), "kind", std::to_string(static_cast<int>(s.kind)).c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "name", s.name.c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "orig", s.originalTexturePath.c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "override", s.overrideTexturePath.c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "fp_w", std::to_string(s.fingerprintWidth).c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "fp_h", std::to_string(s.fingerprintHeight).c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "target_w", std::to_string(s.targetWidth).c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "target_h", std::to_string(s.targetHeight).c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "flip_y", s.flipVertical ? "1" : "0", m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "process", s.processName.c_str(), m_configPath.c_str());
            WritePrivateProfileStringA(sec.c_str(), "fps", std::to_string(s.fps).c_str(), m_configPath.c_str());
        }
    }

    void LoadConfig() {
        int count = m_configPath.empty() ? 0 : GetPrivateProfileIntA("General", "count", 0, m_configPath.c_str());
        bool hasGps = false;

        for (int i = 0; i < count; ++i) {
            std::string sec = "Screen" + std::to_string(i);
            char buf[512]{};

            ScreenSlot s;
            s.kind = static_cast<ScreenKind>(GetPrivateProfileIntA(sec.c_str(), "kind", 0, m_configPath.c_str()));

            GetPrivateProfileStringA(sec.c_str(), "name", "GPS Ekrani", buf, sizeof(buf), m_configPath.c_str());
            s.name = buf;

            GetPrivateProfileStringA(sec.c_str(), "orig", "/vehicle/truck/share/gps.tobj", buf, sizeof(buf), m_configPath.c_str());
            s.originalTexturePath = buf;

            GetPrivateProfileStringA(sec.c_str(), "override", "/home/PrismTextureStreamer/gps.tobj", buf, sizeof(buf), m_configPath.c_str());
            s.overrideTexturePath = buf;

            s.fingerprintWidth = GetPrivateProfileIntA(sec.c_str(), "fp_w", 64, m_configPath.c_str());
            s.fingerprintHeight = GetPrivateProfileIntA(sec.c_str(), "fp_h", 2048, m_configPath.c_str());
            s.targetWidth = GetPrivateProfileIntA(sec.c_str(), "target_w", 1024, m_configPath.c_str());
            s.targetHeight = GetPrivateProfileIntA(sec.c_str(), "target_h", 512, m_configPath.c_str());
            s.flipVertical = GetPrivateProfileIntA(sec.c_str(), "flip_y", 0, m_configPath.c_str()) != 0;

            GetPrivateProfileStringA(sec.c_str(), "process", "", buf, sizeof(buf), m_configPath.c_str());
            s.processName = buf;
            s.fps = GetPrivateProfileIntA(sec.c_str(), "fps", 30, m_configPath.c_str());

            if (!s.processName.empty()) {
                HWND hwnd = WindowSource::FindWindowByProcess(s.processName);
                auto src = std::make_shared<WindowSource>(hwnd, s.processName, s.fps);
                src->Start();
                s.source = src;
            }
            if (s.kind == ScreenKind::GPS) hasGps = true;
            AddScreen(s, false);
        }

        // İlk açılışta bile GPS dokusunun oyun tarafından zorla yönlendirilip yakalanması için
        // varsayılan GPS slotunu pencere seçilmeden önce otomatik oluştur.
        if (!hasGps) {
            ScreenSlot defGps;
            defGps.kind = ScreenKind::GPS;
            defGps.name = "GPS Ekrani (/vehicle/truck/share/gps.tobj)";
            defGps.originalTexturePath = "/vehicle/truck/share/gps.tobj";
            defGps.overrideTexturePath = "/home/PrismTextureStreamer/gps.tobj";
            defGps.fingerprintWidth = 64;
            defGps.fingerprintHeight = 2048;
            defGps.targetWidth = 1024;
            defGps.targetHeight = 512;
            AddScreen(defGps, false);
        }
    }

    ScreenSlot* MatchFingerprint(const D3D11_TEXTURE2D_DESC* desc) {
        if (!desc) return nullptr;
        for (auto& s : m_screens) {
            if (!s.enabled) continue;
            if (desc->Width == s.fingerprintWidth && desc->Height == s.fingerprintHeight) {
                return &s;
            }
        }
        return nullptr;
    }

    void UpdateAllTextures() {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& s : m_screens) {
            if (!s.enabled || !s.liveTexture || !s.immediateContext || !s.source) continue;

            FrameData frame;
            if (!s.source->GetLatestFrame(frame, s.lastFrameIndex)) continue;
            if (frame.width == 0 || frame.height == 0 || frame.rgba.empty()) continue;

            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(s.immediateContext->Map(s.liveTexture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                auto* dstBase = static_cast<uint8_t*>(mapped.pData);
                const uint32_t dstW = s.targetWidth;
                const uint32_t dstH = s.targetHeight;

                for (uint32_t y = 0; y < dstH; ++y) {
                    uint32_t srcY = (y * frame.height) / dstH;
                    if (s.flipVertical) {
                        srcY = (frame.height - 1) - srcY;
                    }
                    uint8_t* dstRow = dstBase + y * mapped.RowPitch;
                    const uint8_t* srcRow = frame.rgba.data() + static_cast<size_t>(srcY) * frame.width * 4;

                    if (frame.width == dstW) {
                        std::memcpy(dstRow, srcRow, static_cast<size_t>(dstW) * 4);
                    } else {
                        for (uint32_t x = 0; x < dstW; ++x) {
                            uint32_t srcX = (x * frame.width) / dstW;
                            std::memcpy(dstRow + x * 4, srcRow + srcX * 4, 4);
                        }
                    }
                }
                s.immediateContext->Unmap(s.liveTexture, 0);
            }
        }
    }

    void Shutdown() {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (auto& s : m_screens) {
            if (s.source) s.source->Stop();
            if (s.liveTexture) {
                s.liveTexture->Release();
                s.liveTexture = nullptr;
            }
            if (s.immediateContext) {
                s.immediateContext->Release();
                s.immediateContext = nullptr;
            }
        }
        m_screens.clear();
    }

private:
    ScreenManager() = default;
    std::string m_configPath;
    std::mutex m_mutex;
    std::vector<ScreenSlot> m_screens;
    int m_nextId = 0;
};

} // namespace pts
