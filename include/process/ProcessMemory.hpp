#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include <memory/MemoryManager.hpp>
#include <memory/PageTable.hpp>
#include <process/SymbolTable.hpp>

class ProcessMemory {
public:
    enum class StepResult {
        Done,
        Stalled,
        Violation
    };

    ProcessMemory(std::string processName, uint64_t memorySize);

    uint64_t memorySize() const { return memorySize_; }
    void setMemorySize(uint64_t bytes) { memorySize_ = bytes; }

    std::shared_ptr<PageTable> pageTable() const { return pageTable_; }
    void setPageTable(std::shared_ptr<PageTable> pt) { pageTable_ = std::move(pt); }

    std::shared_ptr<MemoryManager> memoryManager() const { return memoryManager_; }
    void setMemoryManager(std::shared_ptr<MemoryManager> mm, SymbolTable& symbolTable);

    bool isValidAddress(uint64_t address) const;
    bool readUint16(uint64_t address, uint16_t& outValue);
    bool writeUint16(uint64_t address, uint16_t value);

    StepResult stepReadVar(SymbolTable& symbolTable, const std::string& varName,
                           bool stallOnFault, uint16_t& outVal);
    StepResult stepWriteVar(SymbolTable& symbolTable, const std::string& varName,
                            uint16_t value, bool stallOnFault);
    StepResult stepReadMem(uint64_t address, bool stallOnFault, uint16_t& outVal,
                           std::chrono::system_clock::time_point tp);
    StepResult stepWriteMem(uint64_t address, uint16_t value, bool stallOnFault,
                            std::chrono::system_clock::time_point tp);

    void resetByteProgress();

    void triggerViolation(uint64_t address, std::chrono::system_clock::time_point tp);
    bool hasViolation() const { return hasMemoryViolation_.load(); }
    std::string violationTime() const;
    uint64_t violationAddress() const;
    std::string violationAddressHex() const;

private:
    std::string processName_;
    uint64_t memorySize_ = 64;
    std::shared_ptr<PageTable> pageTable_;
    std::shared_ptr<MemoryManager> memoryManager_;

    mutable std::mutex violationMtx_;
    std::atomic<bool> hasMemoryViolation_{false};
    std::string violationTime_;
    uint64_t violationAddress_ = 0;

    // Used only if a Process is executed in unit tests without a MemoryManager attached
    std::unordered_map<uint64_t, uint8_t> fallbackMemory_;

    uint8_t byteIndex_ = 0;
    uint8_t pendingBytes_[2]{0, 0};
};