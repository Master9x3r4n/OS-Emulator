#include <utils/Reports.hpp>

#include <cmath>
#include <map>

void GenerateReport(const Scheduler::Snapshot& snapshot, bool printOutput)
{
    // Lambda helper to stream report content to any output stream (std::cout or std::ofstream)
    auto renderReport = [&snapshot](std::ostream& outStream) {
        const int nameWidth      = 14;
        const int timestampWidth = 25;
        const int statusWidth    = 12;

        const uint32_t coresAvailable = snapshot.totalCores - snapshot.coresUsed;

        outStream << std::left
                  << "CPU utilization: " << std::lround(snapshot.utilization) << "%\n"
                  << "Cores used: "      << snapshot.coresUsed                << "\n"
                  << "Cores available: " << coresAvailable                    << "\n\n";

        outStream << "---------------------------------------------------------------------------\n";

        // Running processes (ordered by core)
        outStream << "Running processes:\n";
        for (const auto& p : snapshot.running)
        {
            outStream << std::left << std::setw(nameWidth)      << p.name
                      << std::left << std::setw(timestampWidth) << ("(" + p.startedAt + ")")
                      << std::left << std::setw(statusWidth)    << ("Core: " + std::to_string(p.core))
                      << p.executed << " / " << p.total << "\n";
        }

        // Finished processes (in order of completion)
        outStream << "\nFinished processes:\n";
        for (const auto& p : snapshot.finished)
        {
            outStream << std::left << std::setw(nameWidth)      << p.name
                      << std::left << std::setw(timestampWidth) << ("(" + p.startedAt + ")")
                      << std::left << std::setw(statusWidth)    << "Finished"
                      << p.executed << " / " << p.total << "\n";
        }

        outStream << "---------------------------------------------------------------------------\n\n";
    };

    // render output to console window
    if (!printOutput) {
        renderReport(std::cout);
    }

    if (printOutput)
    {
        std::ofstream outFile(std::string(PROJECT_DIR) + "/logs/csopesy-log.txt");
        if (outFile.is_open())
        {
            renderReport(outFile);
            std::cout << "Report generated at ./logs/csopesy-log.txt!\n";
        }
        else
        {
            std::cerr << "Error: Unable to open csopesy-log.txt for writing.\n";
        }
    }
}

void GenerateProcessSmi(const Scheduler::Snapshot& schedSnapshot,
                        const MemoryManager::MemoryStats& memStats)
{
    const long cpuUtil = std::lround(schedSnapshot.utilization);
    const long memUtil = (memStats.totalMemory == 0)
                             ? 0
                             : std::lround(100.0 * static_cast<double>(memStats.usedMemory) /
                                           static_cast<double>(memStats.totalMemory));

    std::cout << "--------------------------------------------\n"
              << "| PROCESS-SMI V01.00 Driver Version: 01.00 |\n"
              << "--------------------------------------------\n"
              << "CPU-Util: " << cpuUtil << "%\n"
              << "Memory Usage: " << memStats.usedMemory << "B / " << memStats.totalMemory << "B\n"
              << "Memory Util: " << memUtil << "%\n\n"
              << "============================================\n"
              << "Running processes and memory usage:\n"
              << "--------------------------------------------\n";

    std::map<std::string, uint64_t> activeProcMem(
        memStats.processMemory.begin(), memStats.processMemory.end());
    for (const auto& p : schedSnapshot.running)
    {
        activeProcMem.try_emplace(p.name, 0);
    }

    const int nameWidth = 15;
    for (const auto& [name, procMem] : activeProcMem)
    {
        std::cout << std::left << std::setw(nameWidth) << name << procMem << "B\n";
    }

    std::cout << "--------------------------------------------\n\n";
}

void GenerateVmstat(const Scheduler::Snapshot& schedSnapshot,
                    const MemoryManager::MemoryStats& memStats)
{
    const int numWidth = 12;

    std::cout << std::right
              << std::setw(numWidth) << memStats.totalMemory         << " bytes total memory\n"
              << std::setw(numWidth) << memStats.usedMemory          << " bytes used memory\n"
              << std::setw(numWidth) << memStats.freeMemory          << " bytes free memory\n"
              << std::setw(numWidth) << schedSnapshot.idleCpuTicks   << " idle cpu ticks\n"
              << std::setw(numWidth) << schedSnapshot.activeCpuTicks << " active cpu ticks\n"
              << std::setw(numWidth) << schedSnapshot.totalCpuTicks  << " total cpu ticks\n"
              << std::setw(numWidth) << memStats.pagedIn             << " pages paged in\n"
              << std::setw(numWidth) << memStats.pagedOut            << " pages paged out\n\n";
}
