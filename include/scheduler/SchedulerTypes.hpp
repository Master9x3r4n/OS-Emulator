#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <process/Instruction.hpp>

enum class Policy { FCFS, RoundRobin };

struct CreateProcessRequest {
    std::string name;
    uint64_t memorySize = 0; // 0 = auto-roll a power of 2 in [min-mem-per-proc, max-mem-per-proc]
    std::optional<std::vector<Instruction>> instructions;
    uint32_t instructionCount = 0; // 0 = auto-roll in [min-ins, max-ins]
};

struct ProcessInfo {
    std::string name;
    std::string startedAt;
    int core = -1;
    uint32_t executed = 0;
    uint32_t total = 0;
};

struct Snapshot {
    uint64_t cpuCycles = 0;
    uint64_t idleCpuTicks = 0;
    uint64_t activeCpuTicks = 0;
    uint64_t totalCpuTicks = 0;
    uint32_t totalCores = 0;
    uint32_t coresUsed = 0;
    double utilization = 0.0;
    std::vector<ProcessInfo> running;
    std::vector<ProcessInfo> finished;
};