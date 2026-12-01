#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <vector>

class LruReplacer {
public:
    explicit LruReplacer(size_t numFrames);

    void touch(uint32_t frameIndex);
    void remove(uint32_t frameIndex);
    bool popVictim(uint32_t& outFrameIndex);

    bool empty() const { return lruList_.empty(); }
    size_t size() const { return lruList_.size(); }

private:
    std::list<uint32_t> lruList_;
    std::vector<std::list<uint32_t>::iterator> iterators_;
    std::vector<bool> inLru_;
};