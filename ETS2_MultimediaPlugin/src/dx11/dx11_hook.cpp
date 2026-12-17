#include "dx11_hook.h"
#include "screen_manager.h"
#include "../ui/multimedia_overlay.h"
#include "../prism/prism_hooks.h"
#include <d3d11.h>
#include <dxgi.h>
#include <MinHook.h>
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <mutex>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace pts::dx11 {

using PresentFn = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using CreateTexture2DFn = HRESULT(__stdcall*)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);
using SetCursorPosFn = BOOL(WINAPI*)(int, int);
using GetRawInputDataFn = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using DiGetDeviceStateFn = HRESULT(__stdcall*)(IDirectInputDevice8A*, DWORD, LPVOID);
using DiGetDeviceDataFn = HRESULT(__stdcall*)(IDirectInputDevice8A*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);

static PresentFn g_origPresent = nullptr;
static ResizeBuffersFn g_origResizeBuffers = nullptr;
static CreateTexture2DFn g_origCreateTexture2D = nullptr;
static SetCursorPosFn g_origSetCursorPos = nullptr;
static GetRawInputDataFn g_origGetRawInputData = nullptr;
static DiGetDeviceStateFn g_origDiGetDeviceState = nullptr;
static DiGetDeviceDataFn g_origDiGetDeviceData = nullptr;

static void* g_presentAddr = nullptr;
static void* g_resizeAddr = nullptr;
static void* g_createTexAddr = nullptr;
static void* g_setCursorPosAddr = nullptr;
static void* g_getRawInputDataAddr = nullptr;
static void* g_diGetDeviceStateAddr = nullptr;
static void* g_diGetDeviceDataAddr = nullptr;

static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static HWND g_hwnd = nullptr;
static WNDPROC g_origWndProc = nullptr;
static bool g_imguiInitialized = false;
static std::atomic<bool> g_menuOpen{ false };

static int g_toggleVk = VK_F8;
static bool g_requireCtrl = true;
static std::atomic<uint64_t> g_texCreateCalls{ 0 };
static std::atomic<uint64_t> g_texMatchedCount{ 0 };
static std::mutex g_dxDbgMutex;
static std::string g_lastFpInfo;

static BOOL WINAPI HookedSetCursorPos(int X, int Y) {
    if (g_menuOpen.load()) {
        return TRUE; // Menü açıkken oyunun imleci ortaya kilitlemesini engelle
    }
    return g_origSetCursorPos ? g_origSetCursorPos(X, Y) : FALSE;
}

static UINT WINAPI HookedGetRawInputData(HRAWINPUT hRawInput, UINT uiCommand, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader) {
    UINT ret = g_origGetRawInputData ? g_origGetRawInputData(hRawInput, uiCommand, pData, pcbSize, cbSizeHeader) : (UINT)-1;
    if (g_menuOpen.load() && ret != (UINT)-1 && pData && uiCommand == RID_INPUT) {
        auto* raw = static_cast<RAWINPUT*>(pData);
        if (raw->header.dwType == RIM_TYPEMOUSE) {
            raw->data.mouse.lLastX = 0;
            raw->data.mouse.lLastY = 0;
            raw->data.mouse.usButtonFlags = 0;
            raw->data.mouse.usButtonData = 0;
        }
    }
    return ret;
}

static HRESULT __stdcall HookedDiGetDeviceState(IDirectInputDevice8A* dev, DWORD cbData, LPVOID lpvData) {
    HRESULT hr = g_origDiGetDeviceState ? g_origDiGetDeviceState(dev, cbData, lpvData) : E_FAIL;
    if (SUCCEEDED(hr) && g_menuOpen.load() && lpvData) {
        // Sadece fare durumunu (DIMOUSESTATE=16, DIMOUSESTATE2=20) sıfırla; direksiyon/klavyeye dokunma
        if (cbData == sizeof(DIMOUSESTATE) || cbData == sizeof(DIMOUSESTATE2)) {
            std::memset(lpvData, 0, cbData);
        }
    }
    return hr;
}

static bool IsDiMouseDevice(IDirectInputDevice8A* dev) {
    if (!dev) return false;
    DIDEVICEINSTANCEA info{};
    info.dwSize = sizeof(info);
    if (SUCCEEDED(dev->GetDeviceInfo(&info))) {
        return (GET_DIDEVICE_TYPE(info.dwDevType) == DI8DEVTYPE_MOUSE);
    }
    return false;
}

static HRESULT __stdcall HookedDiGetDeviceData(IDirectInputDevice8A* dev, DWORD cbObjectData, LPDIDEVICEOBJECTDATA rgdod, LPDWORD pdwInOut, DWORD dwFlags) {
    HRESULT hr = g_origDiGetDeviceData ? g_origDiGetDeviceData(dev, cbObjectData, rgdod, pdwInOut, dwFlags) : E_FAIL;
    if (SUCCEEDED(hr) && g_menuOpen.load() && pdwInOut && IsDiMouseDevice(dev)) {
        *pdwInOut = 0;
    }
    return hr;
}

static void HookDirectInput8() {
    HMODULE hDi = GetModuleHandleA("dinput8.dll");
    if (!hDi) hDi = LoadLibraryA("dinput8.dll");
    if (!hDi) return;

    using DirectInput8CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    auto pCreate = reinterpret_cast<DirectInput8CreateFn>(GetProcAddress(hDi, "DirectInput8Create"));
    if (!pCreate) return;

    // IID_IDirectInput8A = {BF798030-483A-4DA2-AA99-5D64ED369700}
    static const GUID iidDi8A = { 0xBF798030, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
    // GUID_SysMouse = {6F1D2B60-D5A0-11CF-BFC7-444553540000}
    static const GUID guidMouse = { 0x6F1D2B60, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } };

    IDirectInput8A* di = nullptr;
    if (SUCCEEDED(pCreate(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, iidDi8A, reinterpret_cast<void**>(&di), nullptr)) && di) {
        IDirectInputDevice8A* mouseDev = nullptr;
        if (SUCCEEDED(di->CreateDevice(guidMouse, &mouseDev, nullptr)) && mouseDev) {
            void** vtable = *reinterpret_cast<void***>(mouseDev);
            g_diGetDeviceStateAddr = vtable[9];
            g_diGetDeviceDataAddr = vtable[10];

            if (MH_CreateHook(g_diGetDeviceStateAddr, reinterpret_cast<void*>(&HookedDiGetDeviceState), reinterpret_cast<void**>(&g_origDiGetDeviceState)) == MH_OK) {
                MH_EnableHook(g_diGetDeviceStateAddr);
            }
            if (MH_CreateHook(g_diGetDeviceDataAddr, reinterpret_cast<void*>(&HookedDiGetDeviceData), reinterpret_cast<void**>(&g_origDiGetDeviceData)) == MH_OK) {
                MH_EnableHook(g_diGetDeviceDataAddr);
            }
            mouseDev->Release();
        }
        di->Release();
    }
}

static void CreateRenderTarget(IDXGISwapChain* swapChain) {
    if (!g_device || g_rtv) return;
    ID3D11Texture2D* backBuffer = nullptr;
    if (SUCCEEDED(swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer))) && backBuffer) {
        g_device->CreateRenderTargetView(backBuffer, nullptr, &g_rtv);
        backBuffer->Release();
    }
}

static void CleanupRenderTarget() {
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

static LRESULT __stdcall HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN && wParam == static_cast<WPARAM>(g_toggleVk)) {
        bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        if (!g_requireCtrl || ctrlDown) {
            bool nextState = !g_menuOpen.load();
            g_menuOpen.store(nextState);
            if (nextState) {
                ClipCursor(nullptr);
            }
            return 0;
        }
    }

    if (g_menuOpen.load()) {
        ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);

        switch (msg) {
            case WM_SETCURSOR:
                SetCursor(nullptr); // ImGui MouseDrawCursor cift imlec olmasin
                return TRUE;
            case WM_MOUSEMOVE:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_MOUSEWHEEL:
            case WM_CHAR:
                return TRUE; // Menü açıkken fare/yazı girdisini oyuna iletme
            case WM_INPUT:
                return DefWindowProcA(hWnd, msg, wParam, lParam);
            case WM_KEYDOWN:
            case WM_KEYUP:
                if (ImGui::GetIO().WantCaptureKeyboard) return TRUE;
                break;
            default:
                break;
        }
    }

    return CallWindowProcA(g_origWndProc, hWnd, msg, wParam, lParam);
}

static HRESULT __stdcall HookedCreateTexture2D(
    ID3D11Device* device,
    const D3D11_TEXTURE2D_DESC* pDesc,
    const D3D11_SUBRESOURCE_DATA* pInitialData,
    ID3D11Texture2D** ppTexture2D
) {
    g_texCreateCalls.fetch_add(1, std::memory_order_relaxed);
    if (pDesc && ((pDesc->Width == 64 && pDesc->Height == 2048) || (pDesc->Width == 2048 && pDesc->Height == 64))) {
        char buf[160]{};
        std::snprintf(buf, sizeof(buf), "%ux%u fmt=%u mips=%u arr=%u bind=%u",
            pDesc->Width, pDesc->Height, static_cast<unsigned>(pDesc->Format),
            pDesc->MipLevels, pDesc->ArraySize, pDesc->BindFlags);
        std::lock_guard<std::mutex> dlock(g_dxDbgMutex);
        g_lastFpInfo = buf;
    }

    std::lock_guard<std::mutex> lock(ScreenManager::Get().Mutex());
    ScreenSlot* matched = ScreenManager::Get().MatchFingerprint(pDesc);
    if (matched && pDesc) {
        g_texMatchedCount.fetch_add(1, std::memory_order_relaxed);
        D3D11_TEXTURE2D_DESC modifiedDesc = *pDesc;
        modifiedDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        modifiedDesc.Usage = D3D11_USAGE_DYNAMIC;
        modifiedDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        modifiedDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        modifiedDesc.MipLevels = 1;
        modifiedDesc.MiscFlags = 0;
        modifiedDesc.Width = matched->targetWidth;
        modifiedDesc.Height = matched->targetHeight;

        HRESULT hr = g_origCreateTexture2D(device, &modifiedDesc, nullptr, ppTexture2D);
        if (SUCCEEDED(hr) && ppTexture2D && *ppTexture2D) {
            if (matched->liveTexture) matched->liveTexture->Release();
            if (matched->immediateContext) matched->immediateContext->Release();

            matched->liveTexture = *ppTexture2D;
            matched->liveTexture->AddRef();
            device->GetImmediateContext(&matched->immediateContext);
            matched->lastFrameIndex = 0; // Yeni doku olustugunda ilk kareyi hemen yukle
        }
        return hr;
    }

    return g_origCreateTexture2D(device, pDesc, pInitialData, ppTexture2D);
}

static HRESULT __stdcall HookedPresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags) {
    if (!g_imguiInitialized) {
        if (SUCCEEDED(swapChain->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&g_device))) && g_device) {
            g_device->GetImmediateContext(&g_context);
            DXGI_SWAP_CHAIN_DESC sd{};
            swapChain->GetDesc(&sd);
            g_hwnd = sd.OutputWindow;

            CreateRenderTarget(swapChain);
            g_origWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HookedWndProc)));

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            ImGui::StyleColorsDark();

            ImGui_ImplWin32_Init(g_hwnd);
            ImGui_ImplDX11_Init(g_device, g_context);

            if (!g_createTexAddr) {
                void** deviceVtable = *reinterpret_cast<void***>(g_device);
                g_createTexAddr = deviceVtable[5];
                if (MH_CreateHook(g_createTexAddr, reinterpret_cast<void*>(&HookedCreateTexture2D), reinterpret_cast<void**>(&g_origCreateTexture2D)) == MH_OK) {
                    MH_EnableHook(g_createTexAddr);
                }
            }

            g_imguiInitialized = true;
        }
    }

    ScreenManager::Get().UpdateAllTextures();

    if (g_imguiInitialized) {
        bool menuOpen = g_menuOpen.load();
        ImGui::GetIO().MouseDrawCursor = menuOpen;

        if (menuOpen) {
            ClipCursor(nullptr); // Oyun her karede imleci kisitlasa bile serbest birak
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            bool open = menuOpen;
            ui::RenderMultimediaOverlay(&open);
            g_menuOpen.store(open);

            ImGui::Render();
            if (g_rtv && g_context) {
                g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            }
        }
    }

    HRESULT hr = g_origPresent(swapChain, syncInterval, flags);

    if (ui::ConsumePendingApply()) {
        prism::ExecuteConsoleCommand("game");
    }

    return hr;
}

static HRESULT __stdcall HookedResizeBuffers(IDXGISwapChain* swapChain, UINT bufferCount, UINT width, UINT height, DXGI_FORMAT newFormat, UINT swapChainFlags) {
    CleanupRenderTarget();
    HRESULT hr = g_origResizeBuffers(swapChain, bufferCount, width, height, newFormat, swapChainFlags);
    CreateRenderTarget(swapChain);
    return hr;
}

bool InitializeDX11Hooks(int toggleVk, bool requireCtrl) {
    g_toggleVk = toggleVk;
    g_requireCtrl = requireCtrl;

    MH_CreateHookApiEx(L"user32", "SetCursorPos", reinterpret_cast<void*>(&HookedSetCursorPos), reinterpret_cast<void**>(&g_origSetCursorPos), &g_setCursorPosAddr);
    if (g_setCursorPosAddr) {
        MH_EnableHook(g_setCursorPosAddr);
    }
    MH_CreateHookApiEx(L"user32", "GetRawInputData", reinterpret_cast<void*>(&HookedGetRawInputData), reinterpret_cast<void**>(&g_origGetRawInputData), &g_getRawInputDataAddr);
    if (g_getRawInputDataAddr) {
        MH_EnableHook(g_getRawInputDataAddr);
    }
    HookDirectInput8();

    WNDCLASSEXA wc{ sizeof(WNDCLASSEXA), CS_CLASSDC, DefWindowProcA, 0, 0, GetModuleHandleA(nullptr), nullptr, nullptr, nullptr, nullptr, "PTS_DummyDX11", nullptr };
    RegisterClassExA(&wc);
    HWND dummyHwnd = CreateWindowA(wc.lpszClassName, "", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = dummyHwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* dummySwap = nullptr;
    ID3D11Device* dummyDev = nullptr;
    ID3D11DeviceContext* dummyCtx = nullptr;
    D3D_FEATURE_LEVEL fl{};

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &sd, &dummySwap, &dummyDev, &fl, &dummyCtx
    );

    if (SUCCEEDED(hr) && dummySwap) {
        void** swapVtable = *reinterpret_cast<void***>(dummySwap);
        g_presentAddr = swapVtable[8];
        g_resizeAddr = swapVtable[13];

        MH_CreateHook(g_presentAddr, reinterpret_cast<void*>(&HookedPresent), reinterpret_cast<void**>(&g_origPresent));
        MH_CreateHook(g_resizeAddr, reinterpret_cast<void*>(&HookedResizeBuffers), reinterpret_cast<void**>(&g_origResizeBuffers));
        MH_EnableHook(g_presentAddr);
        MH_EnableHook(g_resizeAddr);

        // CreateTexture2D kancasini oyun ilk kareyi cizmeden ve gps.dds yuklenmeden hemen once kur
        if (dummyDev) {
            void** deviceVtable = *reinterpret_cast<void***>(dummyDev);
            g_createTexAddr = deviceVtable[5];
            if (MH_CreateHook(g_createTexAddr, reinterpret_cast<void*>(&HookedCreateTexture2D), reinterpret_cast<void**>(&g_origCreateTexture2D)) == MH_OK) {
                MH_EnableHook(g_createTexAddr);
            }
        }
    }

    if (dummyCtx) dummyCtx->Release();
    if (dummyDev) dummyDev->Release();
    if (dummySwap) dummySwap->Release();
    DestroyWindow(dummyHwnd);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);

    return g_presentAddr != nullptr;
}

void ShutdownDX11Hooks() {
    if (g_hwnd && g_origWndProc) {
        SetWindowLongPtrA(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_origWndProc));
        g_origWndProc = nullptr;
    }
    if (g_imguiInitialized) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        g_imguiInitialized = false;
    }
    CleanupRenderTarget();
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }

    if (g_setCursorPosAddr) { MH_DisableHook(g_setCursorPosAddr); MH_RemoveHook(g_setCursorPosAddr); }
    if (g_getRawInputDataAddr) { MH_DisableHook(g_getRawInputDataAddr); MH_RemoveHook(g_getRawInputDataAddr); }
    if (g_diGetDeviceStateAddr) { MH_DisableHook(g_diGetDeviceStateAddr); MH_RemoveHook(g_diGetDeviceStateAddr); }
    if (g_diGetDeviceDataAddr) { MH_DisableHook(g_diGetDeviceDataAddr); MH_RemoveHook(g_diGetDeviceDataAddr); }
    if (g_createTexAddr) { MH_DisableHook(g_createTexAddr); MH_RemoveHook(g_createTexAddr); }
    if (g_presentAddr) { MH_DisableHook(g_presentAddr); MH_RemoveHook(g_presentAddr); }
    if (g_resizeAddr) { MH_DisableHook(g_resizeAddr); MH_RemoveHook(g_resizeAddr); }
}

Dx11DebugInfo GetDebugInfo() {
    Dx11DebugInfo info;
    info.texCreateCalls = g_texCreateCalls.load(std::memory_order_relaxed);
    info.texMatchedCount = g_texMatchedCount.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> dlock(g_dxDbgMutex);
        info.lastFpInfo = g_lastFpInfo;
    }
    return info;
}

} // namespace pts::dx11
