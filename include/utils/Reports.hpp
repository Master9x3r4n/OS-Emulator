#pragma once

#include <iostream>
#include <fstream>
#include <iomanip>
#include <string>

#include <memory/MemoryManager.hpp>
#include <scheduler/Scheduler.hpp>

// prints the CPU utilization report (output to report-util if true)
void GenerateReport(const Scheduler::Snapshot& snapshot, bool printOutput = false);

// prints the process-smi summary.
void GenerateProcessSmi(const Scheduler::Snapshot& schedSnapshot,
                        const MemoryManager::MemoryStats& memStats);

// Prints the vmstat summary.
void GenerateVmstat(const Scheduler::Snapshot& schedSnapshot,
                    const MemoryManager::MemoryStats& memStats);