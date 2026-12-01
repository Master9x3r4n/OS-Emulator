#include <memory/FramePool.hpp>

FramePool::FramePool(uint64_t totalFrames, uint64_t frameSize)
    : frameSize_(frameSize),
      frames_(totalFrames)
{
    for (uint32_t i = 0; i < totalFrames; ++i)
    {
        frames_[i].frameNumber = i;
        frames_[i].occupied = false;
        frames_[i].data.assign(frameSize_, 0);
        freeFrames_.push_back(i);
    }
}

bool FramePool::acquireFreeFrame(uint32_t& outFrameIndex)
{
    if (freeFrames_.empty())
    {
        return false;
    }

    outFrameIndex = freeFrames_.front();
    freeFrames_.pop_front();
    return true;
}

void FramePool::releaseFrame(uint32_t frameIndex)
{
    if (frameIndex >= frames_.size())
    {
        return;
    }

    frames_[frameIndex].occupied = false;
    frames_[frameIndex].processName.clear();
    frames_[frameIndex].pageNumber = 0;
    frames_[frameIndex].data.assign(frameSize_, 0);
    freeFrames_.push_back(frameIndex);
}