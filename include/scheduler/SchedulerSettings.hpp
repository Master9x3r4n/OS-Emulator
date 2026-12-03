#pragma once

#include <chrono>
#include <cstdint>

// Compile-time knobs for the scheduler module. Kept in one place so the
// temporary homework behavior is easy to switch off later.
namespace SchedulerSettings {

// Wall-clock length of one CPU tick. Without this the scheduler would burn
// through every instruction in microseconds and "screen -ls" would never
// show a process mid-run.
inline constexpr std::chrono::milliseconds kTickDuration{100};

// Extra CPU ticks a process stalls on its core when a page fault occurs
// 0 means faults are handled instantly with no extra small ticks
inline constexpr uint64_t kPageFaultStallTicks = 1;

// Temporary homework-only behavior, switched off for the main project.
// kSeedTestProcesses: create test processes right after "initialize".
inline constexpr bool kSeedTestProcesses = false;
inline constexpr uint32_t kTestProcessCount = 10;
inline constexpr uint32_t kTestProcessInstructions = 100;

} // namespace SchedulerSettings
