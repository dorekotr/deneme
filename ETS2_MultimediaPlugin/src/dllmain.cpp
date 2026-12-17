#include "scssdk_minimal.h"
#include "prism/prism_hooks.h"
#include "dx11/dx11_hook.h"
#include "dx11/screen_manager.h"
#include <MinHook.h>
#include <windows.h>
#include <string>

static HMODULE g_hModule = nullptr;

static std::string GetIniString(const std::string& iniPath, const char* section, const char* key, const char* defVal) {
    char buf[1024]{};
    GetPrivateProfileStringA(section, key, defVal, buf, sizeof(buf), iniPath.c_str());
    return std::string(buf);
}

static std::string GetPluginDirectory() {
    char path[MAX_PATH]{};
    GetModuleFileNameA(g_hModule, path, MAX_PATH);
    std::string full(path);
    auto pos = full.find_last_of("\\/");
    return (pos == std::string::npos) ? "." : full.substr(0, pos);
}

extern "C" {

__declspec(dllexport) SCSAPI_RESULT SCSAPI_CALL scs_telemetry_init(
    const scs_u32_t version,
    const scs_telemetry_init_params_t* const params
) {
    if (version != SCS_TELEMETRY_VERSION_1_00 && version != SCS_TELEMETRY_VERSION_1_01) {
        return SCS_RESULT_generic_error;
    }

    if (MH_Initialize() != MH_OK) {
        return SCS_RESULT_generic_error;
    }

    std::string pluginDir = GetPluginDirectory();
    std::string iniPath = pluginDir + "\\patterns.ini";
    std::string screensPath = pluginDir + "\\screens.ini";

    pts::ScreenManager::Get().SetConfigPath(screensPath);

    pts::prism::PatternConfig cfg;
    cfg.memserverQueuePattern = GetIniString(iniPath, "Patterns", "memserver_texture_queue_processor", "");
    cfg.gpsRenderCheckPattern = GetIniString(iniPath, "Patterns", "gps_render_check", "");
    cfg.dashboardRenderCheckPattern = GetIniString(iniPath, "Patterns", "dashboard_render_check", "");
    cfg.customRenderCheckPattern = GetIniString(iniPath, "Patterns", "custom_screen_render_check", "");
    cfg.executeCommandPattern = GetIniString(iniPath, "Patterns", "execute_command", "");

    int toggleVk = GetPrivateProfileIntA("Plugin", "toggle_hotkey_vk", VK_F8, iniPath.c_str());
    bool requireCtrl = GetPrivateProfileIntA("Plugin", "require_ctrl", 1, iniPath.c_str()) != 0;

    pts::prism::SetPathLogFile(pluginDir + "\\tobj_paths.log");
    pts::prism::InitializePrismHooks(cfg);
    pts::ScreenManager::Get().LoadConfig();

    {
        std::lock_guard<std::mutex> lock(pts::ScreenManager::Get().Mutex());
        for (const auto& s : pts::ScreenManager::Get().Screens()) {
            if (s.kind == pts::ScreenKind::GPS) pts::prism::SetForceGpsRender(true);
            else if (s.kind == pts::ScreenKind::Dashboard) pts::prism::SetForceDashboardRender(true);
            else pts::prism::SetForceCustomRender(true);
        }
    }

    pts::dx11::InitializeDX11Hooks(toggleVk, requireCtrl);

    return SCS_RESULT_ok;
}

__declspec(dllexport) void SCSAPI_CALL scs_telemetry_shutdown(void) {
    pts::dx11::ShutdownDX11Hooks();
    pts::prism::ShutdownPrismHooks();
    pts::ScreenManager::Get().Shutdown();
    MH_Uninitialize();
}

} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        g_hModule = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}
