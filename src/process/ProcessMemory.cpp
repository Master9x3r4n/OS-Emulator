#include <process/ProcessMemory.hpp>

#include <sstream>
#include <utils/Time.hpp>

ProcessMemory::ProcessMemory(std::string processName, uint64_t memorySize)
    : processName_(std::move(processName)),
      memorySize_(memorySize)
{
}

void ProcessMemory::setMemoryManager(std::shared_ptr<MemoryManager> mm, SymbolTable& symbolTable)
{
    memoryManager_ = std::move(mm);
    if (memoryManager_)
    {
        if (!memoryManager_->hasProcess(processName_))
        {
            memoryManager_->allocateProcess(processName_, memorySize_);
        }
        pageTable_ = memoryManager_->getPageTable(processName_);
    }
    else
    {
        pageTable_.reset();
    }
    symbolTable.bindMemory(memoryManager_, processName_);
}

bool ProcessMemory::isValidAddress(uint64_t address) const
{
    return address < memorySize_ && (memorySize_ - address) >= sizeof(uint16_t);
}

bool ProcessMemory::readUint16(uint64_t address, uint16_t& outValue)
{
    if (!isValidAddress(address))
    {
        return false;
    }

    if (memoryManager_)
    {
        return memoryManager_->readUint16(processName_, address, outValue);
    }

    const uint8_t lowByte = fallbackMemory_.count(address) ? fallbackMemory_[address] : 0;
    const uint8_t highByte = fallbackMemory_.count(address + 1) ? fallbackMemory_[address + 1] : 0;
    outValue = static_cast<uint16_t>(lowByte) | (static_cast<uint16_t>(highByte) << 8);
    return true;
}

bool ProcessMemory::writeUint16(uint64_t address, uint16_t value)
{
    if (!isValidAddress(address))
    {
        return false;
    }

    if (memoryManager_)
    {
        return memoryManager_->writeUint16(processName_, address, value);
    }

    fallbackMemory_[address] = static_cast<uint8_t>(value & 0xFF);
    fallbackMemory_[address + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
    return true;
}

void ProcessMemory::resetByteProgress()
{
    byteIndex_ = 0;
    pendingBytes_[0] = 0;
    pendingBytes_[1] = 0;
}

ProcessMemory::StepResult ProcessMemory::stepReadVar(
    SymbolTable& symbolTable, const std::string& varName, bool stallOnFault, uint16_t& outVal)
{
    if (!memoryManager_)
    {
        outVal = symbolTable.read(varName);
        return StepResult::Done;
    }

    bool needsZeroInit = false;
    const auto slotOpt = symbolTable.resolveSlotForRead(varName, needsZeroInit);
    if (!slotOpt.has_value())
    {
        outVal = 0;
        return StepResult::Done;
    }

    const uint32_t slot = *slotOpt;
    const uint64_t baseAddr = SymbolTable::addressOfSlot(slot);

    while (byteIndex_ < 2)
    {
        if (needsZeroInit)
        {
            const auto res = memoryManager_->stepWriteByte(
                processName_, baseAddr + byteIndex_, 0, stallOnFault);
            if (res == MemoryManager::AccessResult::InvalidAddress)
            {
                triggerViolation(baseAddr + byteIndex_, std::chrono::system_clock::now());
                return StepResult::Violation;
            }
            if (res == MemoryManager::AccessResult::PageFault && stallOnFault)
            {
                return StepResult::Stalled;
            }
        }
        else
        {
            const auto res = memoryManager_->stepReadByte(
                processName_, baseAddr + byteIndex_, pendingBytes_[byteIndex_], stallOnFault);
            if (res == MemoryManager::AccessResult::InvalidAddress)
            {
                triggerViolation(baseAddr + byteIndex_, std::chrono::system_clock::now());
                return StepResult::Violation;
            }
            if (res == MemoryManager::AccessResult::PageFault && stallOnFault)
            {
                return StepResult::Stalled;
            }
        }
        ++byteIndex_;
    }

    byteIndex_ = 0;
    if (needsZeroInit)
    {
        symbolTable.commitSlot(varName, slot);
        outVal = 0;
    }
    else
    {
        outVal = static_cast<uint16_t>(pendingBytes_[0]) |
                 (static_cast<uint16_t>(pendingBytes_[1]) << 8);
    }
    return StepResult::Done;
}

ProcessMemory::StepResult ProcessMemory::stepWriteVar(
    SymbolTable& symbolTable, const std::string& varName, uint16_t value, bool stallOnFault)
{
    if (!memoryManager_)
    {
        symbolTable.write(varName, value);
        return StepResult::Done;
    }

    const auto slotOpt = symbolTable.resolveSlotForWrite(varName);
    if (!slotOpt.has_value())
    {
        return StepResult::Done;
    }

    const uint32_t slot = *slotOpt;
    const uint64_t baseAddr = SymbolTable::addressOfSlot(slot);
    const uint8_t bytes[2] = {
        static_cast<uint8_t>(value & 0xFF),
        static_cast<uint8_t>((value >> 8) & 0xFF)
    };

    while (byteIndex_ < 2)
    {
        const auto res = memoryManager_->stepWriteByte(
            processName_, baseAddr + byteIndex_, bytes[byteIndex_], stallOnFault);
        if (res == MemoryManager::AccessResult::InvalidAddress)
        {
            triggerViolation(baseAddr + byteIndex_, std::chrono::system_clock::now());
            return StepResult::Violation;
        }
        if (res == MemoryManager::AccessResult::PageFault && stallOnFault)
        {
            return StepResult::Stalled;
        }
        ++byteIndex_;
    }

    byteIndex_ = 0;
    symbolTable.commitSlot(varName, slot);
    return StepResult::Done;
}

ProcessMemory::StepResult ProcessMemory::stepReadMem(
    uint64_t address, bool stallOnFault, uint16_t& outVal, std::chrono::system_clock::time_point tp)
{
    if (!isValidAddress(address))
    {
        triggerViolation(address, tp);
        return StepResult::Violation;
    }

    if (!memoryManager_)
    {
        readUint16(address, outVal);
        return StepResult::Done;
    }

    while (byteIndex_ < 2)
    {
        const auto res = memoryManager_->stepReadByte(
            processName_, address + byteIndex_, pendingBytes_[byteIndex_], stallOnFault);
        if (res == MemoryManager::AccessResult::InvalidAddress)
        {
            triggerViolation(address + byteIndex_, tp);
            return StepResult::Violation;
        }
        if (res == MemoryManager::AccessResult::PageFault && stallOnFault)
        {
            return StepResult::Stalled;
        }
        ++byteIndex_;
    }

    byteIndex_ = 0;
    outVal = static_cast<uint16_t>(pendingBytes_[0]) |
             (static_cast<uint16_t>(pendingBytes_[1]) << 8);
    return StepResult::Done;
}

ProcessMemory::StepResult ProcessMemory::stepWriteMem(
    uint64_t address, uint16_t value, bool stallOnFault, std::chrono::system_clock::time_point tp)
{
    if (!isValidAddress(address))
    {
        triggerViolation(address, tp);
        return StepResult::Violation;
    }

    if (!memoryManager_)
    {
        writeUint16(address, value);
        return StepResult::Done;
    }

    const uint8_t bytes[2] = {
        static_cast<uint8_t>(value & 0xFF),
        static_cast<uint8_t>((value >> 8) & 0xFF)
    };

    while (byteIndex_ < 2)
    {
        const auto res = memoryManager_->stepWriteByte(
            processName_, address + byteIndex_, bytes[byteIndex_], stallOnFault);
        if (res == MemoryManager::AccessResult::InvalidAddress)
        {
            triggerViolation(address + byteIndex_, tp);
            return StepResult::Violation;
        }
        if (res == MemoryManager::AccessResult::PageFault && stallOnFault)
        {
            return StepResult::Stalled;
        }
        ++byteIndex_;
    }

    byteIndex_ = 0;
    return StepResult::Done;
}

void ProcessMemory::triggerViolation(uint64_t address, std::chrono::system_clock::time_point tp)
{
    {
        std::lock_guard<std::mutex> lk(violationMtx_);
        violationTime_ = formatTimeOfDay(tp);
        violationAddress_ = address;
    }
    hasMemoryViolation_.store(true);
}

std::string ProcessMemory::violationTime() const
{
    std::lock_guard<std::mutex> lk(violationMtx_);
    return violationTime_;
}

uint64_t ProcessMemory::violationAddress() const
{
    std::lock_guard<std::mutex> lk(violationMtx_);
    return violationAddress_;
}

std::string ProcessMemory::violationAddressHex() const
{
    std::lock_guard<std::mutex> lk(violationMtx_);
    std::ostringstream oss;
    oss << "0x" << std::hex << violationAddress_;
    return oss.str();
}