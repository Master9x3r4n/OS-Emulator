#include <memory/MemoryManager.hpp>
#include <memory/PageSerializer.hpp>

MemoryManager::MemoryManager(uint64_t maxOverallMem, uint64_t memPerFrame,
                             std::shared_ptr<BackingStore> backingStore)
    : maxOverallMem_(maxOverallMem),
      memPerFrame_(memPerFrame),
      totalFrames_(memPerFrame == 0 ? 0 : (maxOverallMem / memPerFrame)),
      backingStore_(std::move(backingStore)),
      framePool_(totalFrames_, memPerFrame_),
      replacer_(totalFrames_)
{
    if (!backingStore_)
    {
        backingStore_ = std::make_shared<BackingStore>();
    }
}

MemoryManager::MemoryManager(const Config& config,
                             std::shared_ptr<BackingStore> backingStore)
    : MemoryManager(config.maxOverallMem, config.memPerFrame, std::move(backingStore))
{
}

void MemoryManager::releaseProcessStateLocked(const std::string& processName)
{
    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end())
    {
        return;
    }

    auto& pt = ptIt->second;
    for (size_t i = 0; i < pt->numPages(); ++i)
    {
        auto& entry = pt->getEntry(i);
        if (entry.valid && entry.frameNumber >= 0)
        {
            const uint32_t f = static_cast<uint32_t>(entry.frameNumber);
            replacer_.remove(f);
            framePool_.releaseFrame(f);

            entry.valid = false;
            entry.frameNumber = -1;
        }
    }

    pageTables_.erase(ptIt);
    processMemorySize_.erase(processName);
}

bool MemoryManager::allocateProcess(const std::string& processName, uint64_t memorySize)
{
    if (processName.empty())
    {
        return false;
    }

    std::lock_guard<std::mutex> lk(mtx_);

    releaseProcessStateLocked(processName);

    // Clear any stale backing store pages from a previous unreleased run
    if (backingStore_ && backingStore_->pageCountForProcess(processName) > 0)
    {
        backingStore_->discardProcess(processName);
    }

    const size_t pagesNeeded = PageTable::calculatePagesNeeded(memorySize, memPerFrame_);
    pageTables_[processName] = std::make_shared<PageTable>(pagesNeeded);
    processMemorySize_[processName] = memorySize;
    return true;
}

bool MemoryManager::releaseProcess(const std::string& processName)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (pageTables_.find(processName) == pageTables_.end())
    {
        return false;
    }

    releaseProcessStateLocked(processName);

    if (backingStore_)
    {
        backingStore_->discardProcess(processName);
    }
    return true;
}

uint32_t MemoryManager::evictLruLocked()
{
    uint32_t victim = 0;
    if (!replacer_.popVictim(victim))
    {
        return 0;
    }

    const auto& victimFrame = framePool_.frame(victim);
    const std::string victimProc = victimFrame.processName;
    const uint32_t victimPage = victimFrame.pageNumber;

    if (backingStore_)
    {
        const std::string serialized = PageSerializer::serialize(victimFrame.data);
        backingStore_->storePage(victimProc, victimPage, serialized);
    }

    auto ptIt = pageTables_.find(victimProc);
    if (ptIt != pageTables_.end() && victimPage < ptIt->second->numPages())
    {
        ptIt->second->getEntry(victimPage).valid = false;
        ptIt->second->getEntry(victimPage).frameNumber = -1;
    }

    ++pagedOutCounter_;
    return victim;
}

MemoryManager::AccessResult MemoryManager::accessLocked(const std::string& processName, uint64_t address)
{
    if (totalFrames_ == 0 || memPerFrame_ == 0)
    {
        return AccessResult::InvalidAddress;
    }

    auto szIt = processMemorySize_.find(processName);
    if (szIt == processMemorySize_.end() || address >= szIt->second)
    {
        return AccessResult::InvalidAddress;
    }

    const uint32_t pageNumber = static_cast<uint32_t>(address / memPerFrame_);
    return accessPageLocked(processName, pageNumber);
}

MemoryManager::AccessResult MemoryManager::accessPageLocked(const std::string& processName, uint32_t pageNumber)
{
    if (totalFrames_ == 0 || memPerFrame_ == 0)
    {
        return AccessResult::InvalidAddress;
    }

    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end())
    {
        return AccessResult::InvalidAddress;
    }

    auto& pt = ptIt->second;
    if (pageNumber >= pt->numPages())
    {
        return AccessResult::InvalidAddress;
    }

    auto& entry = pt->getEntry(pageNumber);
    if (entry.valid && entry.frameNumber >= 0)
    {
        replacer_.touch(static_cast<uint32_t>(entry.frameNumber));
        return AccessResult::Hit;
    }

    // Page Fault: obtain a free frame or evict LRU
    uint32_t frameIndex = 0;
    if (!framePool_.acquireFreeFrame(frameIndex))
    {
        frameIndex = evictLruLocked();
    }

    // Load from BackingStore or zero-fill
    auto& targetFrame = framePool_.frame(frameIndex);
    std::string content;
    if (backingStore_ && backingStore_->loadPage(processName, pageNumber, content))
    {
        targetFrame.data = PageSerializer::deserialize(content, memPerFrame_);
    }
    else
    {
        targetFrame.data.assign(memPerFrame_, 0);
    }

    targetFrame.occupied = true;
    targetFrame.processName = processName;
    targetFrame.pageNumber = pageNumber;

    entry.valid = true;
    entry.frameNumber = static_cast<int32_t>(frameIndex);

    replacer_.touch(frameIndex);
    ++pagedInCounter_;
    return AccessResult::PageFault;
}

MemoryManager::AccessResult MemoryManager::access(const std::string& processName, uint64_t address)
{
    std::lock_guard<std::mutex> lk(mtx_);
    return accessLocked(processName, address);
}

MemoryManager::AccessResult MemoryManager::accessPage(const std::string& processName, uint32_t pageNumber)
{
    std::lock_guard<std::mutex> lk(mtx_);
    return accessPageLocked(processName, pageNumber);
}

bool MemoryManager::isResident(const std::string& processName, uint32_t pageNumber) const
{
    std::lock_guard<std::mutex> lk(mtx_);
    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end() || pageNumber >= ptIt->second->numPages())
    {
        return false;
    }
    return ptIt->second->getEntry(pageNumber).valid;
}

bool MemoryManager::isPageFault(const std::string& processName, uint64_t address) const
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (memPerFrame_ == 0) return true;

    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end()) return true;

    auto szIt = processMemorySize_.find(processName);
    const uint64_t memorySize = (szIt != processMemorySize_.end()) ? szIt->second : 0;
    if (address >= memorySize) return true;

    const uint32_t pageNumber = static_cast<uint32_t>(address / memPerFrame_);
    if (pageNumber >= ptIt->second->numPages()) return true;

    return !ptIt->second->getEntry(pageNumber).valid;
}

bool MemoryManager::canAccessUint16Locked(const std::string& processName, uint64_t address) const
{
    if (totalFrames_ == 0 || memPerFrame_ == 0)
    {
        return false;
    }

    auto szIt = processMemorySize_.find(processName);
    if (szIt == processMemorySize_.end())
    {
        return false;
    }

    const uint64_t memorySize = szIt->second;
    return address < memorySize && (memorySize - address) >= sizeof(uint16_t);
}

bool MemoryManager::writeByteLocked(const std::string& processName, uint64_t address, uint8_t value)
{
    if (accessLocked(processName, address).isInvalid())
    {
        return false;
    }

    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end())
    {
        return false;
    }

    const uint32_t page = static_cast<uint32_t>(address / memPerFrame_);
    const uint32_t offset = static_cast<uint32_t>(address % memPerFrame_);
    const int32_t frameIdx = ptIt->second->getEntry(page).frameNumber;
    if (frameIdx < 0 || !framePool_.isValidFrame(static_cast<uint32_t>(frameIdx)))
    {
        return false;
    }

    framePool_.frame(static_cast<uint32_t>(frameIdx)).data[offset] = value;
    return true;
}

bool MemoryManager::readByteLocked(const std::string& processName, uint64_t address, uint8_t& outByte)
{
    if (accessLocked(processName, address).isInvalid())
    {
        return false;
    }

    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end())
    {
        return false;
    }

    const uint32_t page = static_cast<uint32_t>(address / memPerFrame_);
    const uint32_t offset = static_cast<uint32_t>(address % memPerFrame_);
    const int32_t frameIdx = ptIt->second->getEntry(page).frameNumber;
    if (frameIdx < 0 || !framePool_.isValidFrame(static_cast<uint32_t>(frameIdx)))
    {
        return false;
    }

    outByte = framePool_.frame(static_cast<uint32_t>(frameIdx)).data[offset];
    return true;
}

bool MemoryManager::writeUint16(const std::string& processName, uint64_t address, uint16_t value)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (!canAccessUint16Locked(processName, address))
    {
        return false;
    }

    const uint8_t lowByte = static_cast<uint8_t>(value & 0xFF);
    const uint8_t highByte = static_cast<uint8_t>((value >> 8) & 0xFF);

    return writeByteLocked(processName, address, lowByte) &&
           writeByteLocked(processName, address + 1, highByte);
}

bool MemoryManager::readUint16(const std::string& processName, uint64_t address, uint16_t& outValue)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (!canAccessUint16Locked(processName, address))
    {
        return false;
    }

    uint8_t lowByte = 0;
    uint8_t highByte = 0;
    if (!readByteLocked(processName, address, lowByte) ||
        !readByteLocked(processName, address + 1, highByte))
    {
        return false;
    }

    outValue = static_cast<uint16_t>(lowByte) |
               (static_cast<uint16_t>(highByte) << 8);
    return true;
}

uint16_t MemoryManager::readUint16(const std::string& processName, uint64_t address)
{
    uint16_t val = 0;
    readUint16(processName, address, val);
    return val;
}

uint64_t MemoryManager::pagedIn() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return pagedInCounter_;
}

uint64_t MemoryManager::pagedOut() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return pagedOutCounter_;
}

uint64_t MemoryManager::usedFrames() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return framePool_.usedCount();
}

uint64_t MemoryManager::freeFrames() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return framePool_.freeCount();
}

uint64_t MemoryManager::usedMemory() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return framePool_.usedCount() * memPerFrame_;
}

uint64_t MemoryManager::freeMemory() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return framePool_.freeCount() * memPerFrame_;
}

std::shared_ptr<PageTable> MemoryManager::getPageTable(const std::string& processName) const
{
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = pageTables_.find(processName);
    if (it != pageTables_.end())
    {
        return it->second;
    }
    return nullptr;
}

bool MemoryManager::hasProcess(const std::string& processName) const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return pageTables_.find(processName) != pageTables_.end();
}

MemoryManager::MemoryStats MemoryManager::getStats() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    MemoryStats s;
    s.totalFrames = framePool_.totalFrames();
    s.freeFrames = framePool_.freeCount();
    s.usedFrames = framePool_.usedCount();
    s.totalMemory = maxOverallMem_;
    s.usedMemory = s.usedFrames * memPerFrame_;
    s.freeMemory = s.freeFrames * memPerFrame_;
    s.pagedIn = pagedInCounter_;
    s.pagedOut = pagedOutCounter_;

    for (const auto& frame : framePool_.frames())
    {
        if (frame.occupied && !frame.processName.empty())
        {
            s.processMemory[frame.processName] += memPerFrame_;
        }
    }

    return s;
}

void MemoryManager::getMemoryUsage(uint64_t& outUsed, uint64_t& outFree) const
{
    std::lock_guard<std::mutex> lk(mtx_);
    outUsed = framePool_.usedCount() * memPerFrame_;
    outFree = framePool_.freeCount() * memPerFrame_;
}

std::pair<uint64_t, uint64_t> MemoryManager::getMemoryUsage() const
{
    uint64_t used = 0;
    uint64_t free = 0;
    getMemoryUsage(used, free);
    return {used, free};
}

MemoryManager::AccessResult MemoryManager::stepReadByte(const std::string& processName, uint64_t address, uint8_t& outByte, bool stallOnFault) 
{
    std::lock_guard<std::mutex> lk(mtx_);
    const AccessResult res = accessLocked(processName, address);
    if (res.isInvalid())
    {
        return AccessResult::InvalidAddress;
    }
    if (res.isPageFault() && stallOnFault)
    {
        return AccessResult::PageFault;
    }

    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end())
    {
        return AccessResult::InvalidAddress;
    }

    const uint32_t page = static_cast<uint32_t>(address / memPerFrame_);
    const uint32_t offset = static_cast<uint32_t>(address % memPerFrame_);
    const int32_t frameIdx = ptIt->second->getEntry(page).frameNumber;
    if (frameIdx > 0 || !framePool_.isValidFrame(static_cast<uint32_t>(frameIdx)))
    {
        return AccessResult::InvalidAddress;
    }

    outByte = framePool_.frame(static_cast<uint32_t>(frameIdx)).data[offset];
    return res;
}

MemoryManager::AccessResult MemoryManager::stepWriteByte(const std::string& processName, uint64_t address, uint8_t value, bool stallOnFault)
{
    std::lock_guard<std::mutex> lk(mtx_);
    const AccessResult res = accessLocked(processName, address);
    if (res.isInvalid())
    {
        return AccessResult::InvalidAddress;
    }
    if (res.isPageFault() && stallOnFault)
    {
        return AccessResult::PageFault;
    }

    auto ptIt = pageTables_.find(processName);
    if (ptIt == pageTables_.end())
    {
        return AccessResult::InvalidAddress;
    }

    const uint32_t page = static_cast<uint32_t>(address / memPerFrame_);
    const uint32_t offset = static_cast<uint32_t>(address % memPerFrame_);
    const int32_t frameIdx = ptIt->second->getEntry(page).frameNumber;
    if (frameIdx < 0 || !framePool_.isValidFrame(static_cast<uint32_t>(frameIdx)))
    {
        return AccessResult::InvalidAddress;
    }

    framePool_.frame(static_cast<uint32_t>(frameIdx)).data[offset] = value;
    return res;
}