#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace pts {

enum class SourceType {
    None = 0,
    WindowCapture
};

struct FrameData {
    std::vector<uint8_t> rgba;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t frameIndex = 0;
};

class IContentSource {
public:
    virtual ~IContentSource() = default;

    virtual SourceType GetType() const = 0;
    virtual std::string GetDisplayName() const = 0;

    virtual bool Start() = 0;
    virtual void Stop() = 0;
    virtual bool IsRunning() const = 0;

    virtual bool GetLatestFrame(FrameData& outFrame, uint64_t& lastSeenIndex) = 0;
};

} // namespace pts
