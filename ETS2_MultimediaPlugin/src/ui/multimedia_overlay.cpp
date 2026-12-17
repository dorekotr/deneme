#include "multimedia_overlay.h"
#include "../dx11/screen_manager.h"
#include "../sources/window_source.h"
#include "../prism/prism_hooks.h"
#include "../dx11/dx11_hook.h"
#include <imgui.h>
#include <windows.h>
#include <atomic>
#include <vector>
#include <string>
#include <cstring>

namespace pts::ui {

static std::atomic<bool> g_pendingApply{ false };

bool ConsumePendingApply() {
    return g_pendingApply.exchange(false);
}

void RenderMultimediaOverlay(bool* pOpen) {
    ImGui::SetNextWindowSize(ImVec2(660, 520), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("ETS 2 Ekran Yayincisi (1.62.4.2s) - Ctrl+F8", pOpen)) {
        ImGui::End();
        return;
    }

    static int selectedKind = 0;
    static char origTobj[512] = "/vehicle/truck/share/gps.tobj";
    static char overrideTobj[512] = "/home/PrismTextureStreamer/gps.tobj";
    static int fpW = 64;
    static int fpH = 2048;
    static int targetW = 1024;
    static int targetH = 512;
    static int targetFps = 30;
    static bool flipY = false;
    static bool hasUnappliedChanges = false;
    static std::string applyStatus;

    const char* kindItems[] = { "GPS Ekrani (/vehicle/truck/share/gps.tobj)", "Dashboard Ekrani", "Ozel Ekran (.tobj)" };
    if (ImGui::Combo("Ekran Tipi", &selectedKind, kindItems, IM_ARRAYSIZE(kindItems))) {
        if (selectedKind == 0) {
            std::strncpy(origTobj, "/vehicle/truck/share/gps.tobj", sizeof(origTobj) - 1);
            std::strncpy(overrideTobj, "/home/PrismTextureStreamer/gps.tobj", sizeof(overrideTobj) - 1);
            fpW = 64;
            fpH = 2048;
        } else if (selectedKind == 1) {
            std::strncpy(origTobj, "/vehicle/truck/share/dashboard.tobj", sizeof(origTobj) - 1);
            std::strncpy(overrideTobj, "/home/PrismTextureStreamer/dashboard.tobj", sizeof(overrideTobj) - 1);
            fpW = 2048;
            fpH = 64;
        }
    }

    if (selectedKind == 2) {
        ImGui::InputText("Orijinal .tobj (birden fazla: | ile, * joker)", origTobj, sizeof(origTobj));
    }
    ImGui::InputText("Override .tobj", overrideTobj, sizeof(overrideTobj));

    ImGui::InputInt("Parmak Izi Genislik (64 / 2048)", &fpW);
    ImGui::InputInt("Parmak Izi Yukseklik (2048 / 64)", &fpH);
    ImGui::InputInt("Hedef Genislik", &targetW);
    ImGui::InputInt("Hedef Yukseklik", &targetH);
    ImGui::SliderInt("FPS", &targetFps, 10, 60);
    ImGui::Checkbox("Dikey Cevir (Flip Y)", &flipY);

    ImGui::Separator();
    ImGui::Text("Pencere Secimi (YouTube / Spotify / Tarayici)");

    static std::vector<WindowInfo> cachedWindows;
    static int selectedWinIdx = -1;

    if (ImGui::Button("Pencereleri Yenile")) {
        cachedWindows = WindowSource::EnumerateRunningWindows();
        selectedWinIdx = cachedWindows.empty() ? -1 : 0;
    }

    if (!cachedWindows.empty()) {
        std::string preview = (selectedWinIdx >= 0 && selectedWinIdx < (int)cachedWindows.size())
            ? (cachedWindows[selectedWinIdx].processName + " - " + cachedWindows[selectedWinIdx].title)
            : "Pencere sec...";
        if (ImGui::BeginCombo("Pencere", preview.c_str())) {
            for (int i = 0; i < (int)cachedWindows.size(); ++i) {
                std::string label = cachedWindows[i].processName + " - " + cachedWindows[i].title;
                bool isSelected = (selectedWinIdx == i);
                if (ImGui::Selectable(label.c_str(), isSelected)) {
                    selectedWinIdx = i;
                }
                if (isSelected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
    }

    if (ImGui::Button("Ekrani Ekle ve Baslat")) {
        if (selectedWinIdx >= 0 && selectedWinIdx < (int)cachedWindows.size()) {
            ScreenSlot slot;
            slot.kind = static_cast<ScreenKind>(selectedKind);
            slot.name = kindItems[selectedKind];
            slot.originalTexturePath = origTobj;
            slot.overrideTexturePath = overrideTobj;
            slot.fingerprintWidth = static_cast<uint32_t>(fpW > 0 ? fpW : 64);
            slot.fingerprintHeight = static_cast<uint32_t>(fpH > 0 ? fpH : 2048);
            slot.targetWidth = static_cast<uint32_t>(targetW > 64 ? targetW : 512);
            slot.targetHeight = static_cast<uint32_t>(targetH > 64 ? targetH : 256);
            slot.flipVertical = flipY;

            const auto& w = cachedWindows[selectedWinIdx];
            slot.processName = w.processName;
            slot.fps = static_cast<uint32_t>(targetFps);
            auto src = std::make_shared<WindowSource>(w.hwnd, w.processName, slot.fps);
            src->Start();
            slot.source = src;

            bool wasExisting = false;
            ScreenManager::Get().AttachOrAddScreen(slot, wasExisting);
            if (slot.kind == ScreenKind::GPS) prism::SetForceGpsRender(true);
            else if (slot.kind == ScreenKind::Dashboard) prism::SetForceDashboardRender(true);
            else prism::SetForceCustomRender(true);

            if (wasExisting) {
                hasUnappliedChanges = false;
                applyStatus = "Mevcut GPS/ekran dokusuna anlik baglandi!";
            } else {
                hasUnappliedChanges = true;
                applyStatus.clear();
            }
        }
    }

    ImGui::SameLine();
    if (hasUnappliedChanges) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.55f, 0.22f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.68f, 0.28f, 1.0f));
    }
    if (ImGui::Button("Apply (Son Kayittan Yukle)")) {
        ScreenManager::Get().SaveConfig();
        {
            std::lock_guard<std::mutex> lock(ScreenManager::Get().Mutex());
            for (auto& s : ScreenManager::Get().Screens()) {
                s.lastFrameIndex = 0;
            }
        }
        if (prism::GetDebugInfo().execCmdFound) {
            g_pendingApply.store(true);
            hasUnappliedChanges = false;
            applyStatus = "Uygulaniyor (son kayittan yeniden yukleme tetiklendi)...";
            if (pOpen) *pOpen = false;
        } else {
            applyStatus = "Hata: execute_command imzasi bulunamadi.";
        }
    }
    if (hasUnappliedChanges) {
        ImGui::PopStyleColor(2);
    }

    if (hasUnappliedChanges) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "Degisiklikler screens.ini dosyasina kaydedildi. Tek tikla uygulamak icin Apply'a basin.");
    } else if (!applyStatus.empty()) {
        ImGui::TextWrapped("%s", applyStatus.c_str());
    }

    ImGui::Separator();
    ImGui::Text("Yol Kesfi (diger kamyonlarin ekran dokulari)");
    ImGui::TextWrapped("Diger kamyona gecip Apply yaptiktan sonra o kamyonun ekran .tobj yolunu burada bulun. Tum yuklenen doku yollari tobj_paths.log dosyasina da yazilir.");
    static char pathFilter[128] = "gps screen display dash monitor cluster navi info";
    static std::vector<std::string> seen;
    static bool seenInit = false;
    bool refreshSeen = !seenInit;
    if (ImGui::InputText("Filtre (bosluk ile)", pathFilter, sizeof(pathFilter))) refreshSeen = true;
    ImGui::SameLine();
    if (ImGui::Button("Listeyi Yenile")) refreshSeen = true;
    if (refreshSeen) {
        seen = prism::GetSeenVehiclePaths(pathFilter);
        seenInit = true;
    }
    {
        ImGui::Text("Bulunan: %d", static_cast<int>(seen.size()));
        std::string addToGps, addToDash;
        ImGui::BeginChild("seenpaths", ImVec2(0, 130), ImGuiChildFlags_Borders);
        int shown = 0;
        for (const auto& sp : seen) {
            if (++shown > 300) break;
            ImGui::PushID(shown);
            if (ImGui::SmallButton("GPS")) addToGps = sp;
            ImGui::SameLine();
            if (ImGui::SmallButton("Dash")) addToDash = sp;
            ImGui::SameLine();
            ImGui::TextUnformatted(sp.c_str());
            ImGui::PopID();
        }
        ImGui::EndChild();

        auto addPath = [&](ScreenKind kind, const std::string& path) {
            bool added = false;
            {
                std::lock_guard<std::mutex> lock(ScreenManager::Get().Mutex());
                for (auto& sl : ScreenManager::Get().Screens()) {
                    if (sl.kind != kind) continue;
                    if (!prism::PathMatchesPattern(sl.originalTexturePath, path)) {
                        sl.originalTexturePath += "|" + path;
                    }
                    added = true;
                    break;
                }
            }
            if (added) {
                ScreenManager::Get().SaveConfig();
                hasUnappliedChanges = true;
                applyStatus = "Yol eklendi: " + path;
            } else {
                applyStatus = "Once bu tipte bir ekran ekleyin (Ekrani Ekle ve Baslat).";
            }
        };
        if (!addToGps.empty()) addPath(ScreenKind::GPS, addToGps);
        if (!addToDash.empty()) addPath(ScreenKind::Dashboard, addToDash);
    }

    ImGui::Separator();
    ImGui::Text("Aktif Ekranlar");

    int removeId = -1;
    bool swappedWindow = false;
    {
        std::lock_guard<std::mutex> lock(ScreenManager::Get().Mutex());
        for (auto& s : ScreenManager::Get().Screens()) {
            ImGui::PushID(s.id);
            ImGui::TextWrapped("[%d] %s -> %s (%ux%u) | Yonlendirme: %u | Doku: %s",
                s.id,
                s.name.c_str(),
                s.source ? s.source->GetDisplayName().c_str() : "Yok",
                s.targetWidth,
                s.targetHeight,
                s.redirectedCount,
                s.liveTexture ? "Yakalandi" : "Bekleniyor"
            );

            if (selectedWinIdx >= 0 && selectedWinIdx < (int)cachedWindows.size()) {
                if (ImGui::Button("Secili Pencereyi Anlik Ata")) {
                    const auto& w = cachedWindows[selectedWinIdx];
                    if (s.source) s.source->Stop();
                    s.processName = w.processName;
                    s.fps = static_cast<uint32_t>(targetFps);
                    s.flipVertical = flipY;
                    auto newSrc = std::make_shared<WindowSource>(w.hwnd, w.processName, s.fps);
                    newSrc->Start();
                    s.source = newSrc;
                    s.lastFrameIndex = 0;
                    swappedWindow = true;
                }
                ImGui::SameLine();
            }

            if (ImGui::Button("Kaldir")) {
                removeId = s.id;
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }

    if (swappedWindow) {
        ScreenManager::Get().SaveConfig();
    }

    if (removeId != -1) {
        ScreenManager::Get().RemoveScreen(removeId);
        bool hasGps = false, hasDash = false, hasCust = false;
        {
            std::lock_guard<std::mutex> lock(ScreenManager::Get().Mutex());
            for (const auto& s : ScreenManager::Get().Screens()) {
                if (s.kind == ScreenKind::GPS) hasGps = true;
                else if (s.kind == ScreenKind::Dashboard) hasDash = true;
                else hasCust = true;
            }
        }
        prism::SetForceGpsRender(hasGps);
        prism::SetForceDashboardRender(hasDash);
        prism::SetForceCustomRender(hasCust);
        hasUnappliedChanges = true;
    }

    ImGui::Separator();
    auto dbg = prism::GetDebugInfo();
    ImGui::Text("Tani: Kuyruk=%s | GPS=%s | Cmd=%s | Cagri=%llu | Oge=%llu",
        dbg.queueHooked ? "OK" : "YOK",
        dbg.gpsFound ? "OK" : "YOK",
        dbg.execCmdFound ? "OK" : "YOK",
        static_cast<unsigned long long>(dbg.queueCalls),
        static_cast<unsigned long long>(dbg.queueItemsSeen)
    );
    auto dxDbg = dx11::GetDebugInfo();
    ImGui::Text("Tex: Cagri=%llu | Eslesme=%llu | Son=%s",
        static_cast<unsigned long long>(dxDbg.texCreateCalls),
        static_cast<unsigned long long>(dxDbg.texMatchedCount),
        dxDbg.lastFpInfo.empty() ? "yok" : dxDbg.lastFpInfo.c_str()
    );
    for (const auto& rp : dbg.recentPaths) {
        ImGui::TextWrapped("  tobj: %s", rp.c_str());
    }

    ImGui::End();
}

} // namespace pts::ui
