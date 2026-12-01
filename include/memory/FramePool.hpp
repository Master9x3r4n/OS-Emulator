#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

class FramePool {
public:
    struct Frame {
        uint32_t frameNumber = 0;
        bool occupied = false;
        std::string processName;
        uint32_t pageNumber = 0;
        std::vector<uint8_t> data;
    };

    FramePool(uint64_t totalFrames, uint64_t frameSize);

    bool hasFreeFrame() const { return !freeFrames_.empty(); }
    bool acquireFreeFrame(uint32_t& outFrameIndex);
    void releaseFrame(uint32_t frameIndex);

    Frame& frame(uint32_t frameIndex) { return frames_[frameIndex]; }
    const Frame& frame(uint32_t frameIndex) const { return frames_[frameIndex]; }
    const std::vector<Frame>& frames() const { return frames_; }

    bool isValidFrame(uint32_t frameIndex) const { return frameIndex < frames_.size(); }

    uint64_t totalFrames() const { return frames_.size(); }
    uint64_t freeCount() const { return freeFrames_.size(); }
    uint64_t usedCount() const { return frames_.size() - freeFrames_.size(); }
    uint64_t frameSize() const { return frameSize_; }

private:
    uint64_t frameSize_;
    std::vector<Frame> frames_;
    std::deque<uint32_t> freeFrames_;
};