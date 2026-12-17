#pragma once
#include "content_source.h"
#include <windows.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

namespace pts {

struct WindowInfo {
    HWND hwnd = nullptr;
    std::string title;
    std::string processName;
};

class WindowSource : public IContentSource {
public:
    WindowSource(HWND targetHwnd, std::string processName, uint32_t targetFps = 30);
    ~WindowSource() override;

    static std::vector<WindowInfo> EnumerateRunningWindows();
    static HWND FindWindowByProcess(const std::string& processName);

    SourceType GetType() const override { return SourceType::WindowCapture; }
    std::string GetDisplayName() const override { return "Pencere: " + m_processName; }
    const std::string& ProcessName() const { return m_processName; }
    uint32_t TargetFps() const { return m_targetFps; }

    bool Start() override;
    void Stop() override;
    bool IsRunning() const override { return m_running.load(); }

    bool GetLatestFrame(FrameData& outFrame, uint64_t& lastSeenIndex) override;

private:
    void CaptureLoop();

    HWND m_hwnd;
    std::string m_processName;
    uint32_t m_targetFps;

    std::atomic<bool> m_running{ false };
    std::thread m_worker;
    std::mutex m_frameMutex;
    FrameData m_latestFrame;
};

} // namespace pts
