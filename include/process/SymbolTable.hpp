#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <memory/MemoryManager.hpp>

class SymbolTable {
public:
    static constexpr uint16_t kMinValue = 0;
    static constexpr uint16_t kMaxValue = 65535;
    static constexpr size_t kSegmentSizeBytes = 64;
    static constexpr size_t kVarSizeBytes = sizeof(uint16_t);
    static constexpr size_t kMaxVariables = kSegmentSizeBytes / kVarSizeBytes; // 32

    SymbolTable() = default;

    SymbolTable(std::shared_ptr<MemoryManager> memoryManager, std::string processName)
        : memoryManager_(std::move(memoryManager)),
          processName_(std::move(processName))
    {
    }

    SymbolTable(const SymbolTable& other) {
        std::lock_guard<std::mutex> lk(other.mtx_);
        memoryManager_ = other.memoryManager_;
        processName_ = other.processName_;
        slots_ = other.slots_;
        order_ = other.order_;
        fallbackValues_ = other.fallbackValues_;
    }

    SymbolTable& operator=(const SymbolTable& other) {
        if (this != &other) {
            std::scoped_lock lock(mtx_, other.mtx_);
            memoryManager_ = other.memoryManager_;
            processName_ = other.processName_;
            slots_ = other.slots_;
            order_ = other.order_;
            fallbackValues_ = other.fallbackValues_;
        }
        return *this;
    }

    void bindMemory(std::shared_ptr<MemoryManager> memoryManager, std::string processName) {
        std::lock_guard<std::mutex> lk(mtx_);
        const bool hadNoMemory = !memoryManager_;
        memoryManager_ = std::move(memoryManager);
        processName_ = std::move(processName);

        // If any variables were declared before memory was bound, sync them into memory
        if (hadNoMemory && memoryManager_ && !slots_.empty()) {
            for (const auto& [name, slot] : slots_) {
                writeSlotLocked(slot, fallbackValues_[slot]);
            }
        }
    }

    static uint16_t clamp(int64_t value) {
        if (value < static_cast<int64_t>(kMinValue))
            return kMinValue;
        if (value > static_cast<int64_t>(kMaxValue))
            return kMaxValue;
        return static_cast<uint16_t>(value);
    }

    static constexpr uint64_t addressOfSlot(uint32_t slot) {
        return static_cast<uint64_t>(slot) * kVarSizeBytes;
    }

    bool declare(const std::string& name, int64_t initialValue = 0) {
        std::lock_guard<std::mutex> lk(mtx_);
        const uint16_t clamped = clamp(initialValue);

        auto it = slots_.find(name);
        if (it != slots_.end()) {
            return writeSlotLocked(it->second, clamped);
        }

        if (slots_.size() >= kMaxVariables) {
            return false;
        }

        const uint32_t slot = static_cast<uint32_t>(slots_.size());
        if (!writeSlotLocked(slot, clamped)) {
            return false;
        }

        slots_.emplace(name, slot);
        order_.push_back(name);
        return true;
    }

    uint16_t read(const std::string& name) {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = slots_.find(name);
        if (it != slots_.end()) {
            uint16_t val = 0;
            readSlotLocked(it->second, val);
            return val;
        }

        if (slots_.size() >= kMaxVariables) {
            return 0;
        }

        const uint32_t slot = static_cast<uint32_t>(slots_.size());
        if (!writeSlotLocked(slot, 0)) {
            return 0;
        }

        slots_.emplace(name, slot);
        order_.push_back(name);
        return 0;
    }

    void write(const std::string& name, int64_t value) {
        std::lock_guard<std::mutex> lk(mtx_);
        const uint16_t clamped = clamp(value);

        auto it = slots_.find(name);
        if (it != slots_.end()) {
            writeSlotLocked(it->second, clamped);
            return;
        }

        if (slots_.size() >= kMaxVariables) {
            return;
        }

        const uint32_t slot = static_cast<uint32_t>(slots_.size());
        if (!writeSlotLocked(slot, clamped)) {
            return;
        }

        slots_.emplace(name, slot);
        order_.push_back(name);
    }

    uint16_t get(const std::string& name) { return read(name); }
    void set(const std::string& name, int64_t value) { write(name, value); }

    bool has(const std::string& name) const {
        std::lock_guard<std::mutex> lk(mtx_);
        return slots_.find(name) != slots_.end();
    }
    bool contains(const std::string& name) const { return has(name); }

    std::optional<uint32_t> slotOf(const std::string& name) const {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = slots_.find(name);
        if (it == slots_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::optional<uint64_t> addressOf(const std::string& name) const {
        auto s = slotOf(name);
        if (!s.has_value()) {
            return std::nullopt;
        }
        return addressOfSlot(*s);
    }

    std::unordered_map<std::string, uint16_t> snapshot() const {
        std::lock_guard<std::mutex> lk(mtx_);
        std::unordered_map<std::string, uint16_t> result;
        for (const auto& [name, slot] : slots_) {
            uint16_t val = 0;
            readSlotLocked(slot, val);
            result.emplace(name, val);
        }
        return result;
    }
    std::unordered_map<std::string, uint16_t> getAll() const { return snapshot(); }

    size_t size() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return slots_.size();
    }

    size_t bytesUsed() const {
        return size() * kVarSizeBytes;
    }

    bool isFull() const {
        return size() >= kMaxVariables;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(mtx_);
        slots_.clear();
        order_.clear();
        fallbackValues_.fill(0);
    }

    std::optional<uint32_t> resolveSlotForRead(const std::string& name, bool& outNeedsZeroInit) const {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = slots_.find(name);
        if (it != slots_.end()) {
            outNeedsZeroInit = false;
            return it->second;
        }
        if (slots_.size() >= kMaxVariables) {
            outNeedsZeroInit = false;
            return std::nullopt;
        }
        outNeedsZeroInit = true;
        return static_cast<uint32_t>(slots_.size());
    }

    std::optional<uint32_t> resolveSlotForWrite(const std::string& name) const {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = slots_.find(name);
        if (it != slots_.end()) {
            return it->second;
        }
        if (slots_.size() >= kMaxVariables) {
            return std::nullopt;
        }
        return static_cast<uint32_t>(slots_.size());
    }

    bool commitSlot(const std::string& name, uint32_t slot) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (slots_.find(name) != slots_.end()) {
            return true;
        }
        if (slots_.size() >= kMaxVariables || slot != slots_.size()) {
            return false;
        }
        slots_.emplace(name, slot);
        order_.push_back(name);
        return true;
    }

private:
    bool writeSlotLocked(uint32_t slot, uint16_t value) {
        if (slot >= kMaxVariables) {
            return false;
        }
        if (memoryManager_) {
            return memoryManager_->writeUint16(processName_, addressOfSlot(slot), value);
        }
        fallbackValues_[slot] = value;
        return true;
    }

    bool readSlotLocked(uint32_t slot, uint16_t& outValue) const {
        if (slot >= kMaxVariables) {
            outValue = 0;
            return false;
        }
        if (memoryManager_) {
            return memoryManager_->readUint16(processName_, addressOfSlot(slot), outValue);
        }
        outValue = fallbackValues_[slot];
        return true;
    }

    mutable std::mutex mtx_;
    std::shared_ptr<MemoryManager> memoryManager_;
    std::string processName_;
    std::unordered_map<std::string, uint32_t> slots_;
    std::vector<std::string> order_;
    std::array<uint16_t, kMaxVariables> fallbackValues_{};
};