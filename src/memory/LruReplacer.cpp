#include <memory/LruReplacer.hpp>

LruReplacer::LruReplacer(size_t numFrames)
    : iterators_(numFrames),
      inLru_(numFrames, false)
{
}

void LruReplacer::touch(uint32_t frameIndex)
{
    if (frameIndex >= inLru_.size())
    {
        return;
    }

    if (inLru_[frameIndex])
    {
        lruList_.erase(iterators_[frameIndex]);
    }
    lruList_.push_front(frameIndex);
    iterators_[frameIndex] = lruList_.begin();
    inLru_[frameIndex] = true;
}

void LruReplacer::remove(uint32_t frameIndex)
{
    if (frameIndex >= inLru_.size())
    {
        return;
    }

    if (inLru_[frameIndex])
    {
        lruList_.erase(iterators_[frameIndex]);
        inLru_[frameIndex] = false;
    }
}

bool LruReplacer::popVictim(uint32_t& outFrameIndex)
{
    if (lruList_.empty())
    {
        return false;
    }

    outFrameIndex = lruList_.back();
    lruList_.pop_back();
    inLru_[outFrameIndex] = false;
    return true;
}