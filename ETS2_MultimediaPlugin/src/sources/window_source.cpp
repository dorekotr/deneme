#include "window_source.h"
#include <psapi.h>
#include <algorithm>
#include <chrono>

namespace pts {

static std::string WideToUtf8Win(const std::wstring& ws) {
    if (ws.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), &out[0], len, nullptr, nullptr);
    return out;
}

std::vector<WindowInfo> WindowSource::EnumerateRunningWindows() {
    std::vector<WindowInfo> result;
    EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        if (!IsWindowVisible(hwnd)) return TRUE;
        int titleLen = GetWindowTextLengthW(hwnd);
        if (titleLen <= 0) return TRUE;

        std::wstring title(titleLen + 1, L'\0');
        GetWindowTextW(hwnd, &title[0], titleLen + 1);
        title.resize(titleLen);

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        std::string procName = "unknown.exe";
        if (HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t path[MAX_PATH]{};
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(hProc, 0, path, &size)) {
                std::wstring full(path, size);
                auto slash = full.find_last_of(L"\\/");
                procName = WideToUtf8Win(slash == std::wstring::npos ? full : full.substr(slash + 1));
            }
            CloseHandle(hProc);
        }

        auto* list = reinterpret_cast<std::vector<WindowInfo>*>(lParam);
        list->push_back({ hwnd, WideToUtf8Win(title), procName });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&result));
    return result;
}

HWND WindowSource::FindWindowByProcess(const std::string& processName) {
    if (processName.empty()) return nullptr;
    auto list = EnumerateRunningWindows();
    for (const auto& w : list) {
        if (_stricmp(w.processName.c_str(), processName.c_str()) == 0) {
            return w.hwnd;
        }
    }
    return nullptr;
}

WindowSource::WindowSource(HWND targetHwnd, std::string processName, uint32_t targetFps)
    : m_hwnd(targetHwnd), m_processName(std::move(processName)), m_targetFps(std::max<uint32_t>(1, targetFps)) {}

WindowSource::~WindowSource() {
    Stop();
}

bool WindowSource::Start() {
    if (m_running.load()) return true;
    m_running.store(true);
    m_worker = std::thread(&WindowSource::CaptureLoop, this);
    return true;
}

void WindowSource::Stop() {
    m_running.store(false);
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

bool WindowSource::GetLatestFrame(FrameData& outFrame, uint64_t& lastSeenIndex) {
    std::lock_guard<std::mutex> lock(m_frameMutex);
    if (m_latestFrame.frameIndex == 0 || m_latestFrame.frameIndex == lastSeenIndex) {
        return false;
    }
    outFrame = m_latestFrame;
    lastSeenIndex = m_latestFrame.frameIndex;
    return true;
}

void WindowSource::CaptureLoop() {
    const auto interval = std::chrono::microseconds(1000000 / m_targetFps);
    uint64_t frameCounter = 0;
    std::vector<uint8_t> bgra;

    while (m_running.load()) {
        auto start = std::chrono::steady_clock::now();

        if (!m_hwnd || !IsWindow(m_hwnd)) {
            m_hwnd = FindWindowByProcess(m_processName);
            if (!m_hwnd) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
        }

        if (IsWindow(m_hwnd) && !IsIconic(m_hwnd)) {
            RECT rc{};
            if (GetClientRect(m_hwnd, &rc)) {
                int w = rc.right - rc.left;
                int h = rc.bottom - rc.top;
                if (w > 0 && h > 0) {
                    HDC hdcWindow = GetDC(m_hwnd);
                    if (hdcWindow) {
                        HDC hdcMem = CreateCompatibleDC(hdcWindow);
                        HBITMAP hBmp = hdcMem ? CreateCompatibleBitmap(hdcWindow, w, h) : nullptr;
                        if (hdcMem && hBmp) {
                            HGDIOBJ oldObj = SelectObject(hdcMem, hBmp);

                            BOOL captured = PrintWindow(m_hwnd, hdcMem, 2);
                            if (!captured) {
                                BitBlt(hdcMem, 0, 0, w, h, hdcWindow, 0, 0, SRCCOPY);
                            }

                            BITMAPINFOHEADER bi{};
                            bi.biSize = sizeof(BITMAPINFOHEADER);
                            bi.biWidth = w;
                            bi.biHeight = -h;
                            bi.biPlanes = 1;
                            bi.biBitCount = 32;
                            bi.biCompression = BI_RGB;

                            const size_t byteCount = static_cast<size_t>(w) * h * 4;
                            bgra.resize(byteCount);
                            if (GetDIBits(hdcMem, hBmp, 0, h, bgra.data(), reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS)) {
                                std::vector<uint8_t> rgba(byteCount);
                                for (size_t i = 0; i < byteCount; i += 4) {
                                    rgba[i + 0] = bgra[i + 2];
                                    rgba[i + 1] = bgra[i + 1];
                                    rgba[i + 2] = bgra[i + 0];
                                    rgba[i + 3] = 255;
                                }
                                std::lock_guard<std::mutex> lock(m_frameMutex);
                                m_latestFrame.rgba = std::move(rgba);
                                m_latestFrame.width = static_cast<uint32_t>(w);
                                m_latestFrame.height = static_cast<uint32_t>(h);
                                m_latestFrame.frameIndex = ++frameCounter;
                            }

                            SelectObject(hdcMem, oldObj);
                        }
                        if (hBmp) DeleteObject(hBmp);
                        if (hdcMem) DeleteDC(hdcMem);
                        ReleaseDC(m_hwnd, hdcWindow);
                    }
                }
            }
        }

        auto elapsed = std::chrono::steady_clock::now() - start;
        if (elapsed < interval) {
            std::this_thread::sleep_for(interval - elapsed);
        }
    }
}

} // namespace pts
