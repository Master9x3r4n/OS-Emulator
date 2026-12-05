# OS-Emulator
Operating System Emulator made using C++ that emulates a Command-Line Interface (CLI) and a Process Scheduler. The shell reference is based on a general Linux/Windows powershell/Windows command line. The process multiplexer is referenced from the Linux `screen` command and its behavior.


## Developers
- Claro, Stephen
- Infante, Gabriel
- Omandac, Karl
- Placer, John


## Features
- Menu Console
- screen command support
- scheduler
- CPU util report
- OS system congifguration
- process simulation with process instructions


## Requirements
- A C++17 compiler (g++, clang, or MSVC)
- CMake 3.16 or newer
- A terminal that understands ANSI escape codes (Windows Terminal or PowerShell 7 on Windows)

## Entry File:
- src/main.cpp (function: main)

## Build
 
From the repo root:
 
```
cmake -S . -B build
cmake --build build
```
 
- Visual Studio: add `--config Release` to the second command.
- MinGW: use `cmake -S . -B build -G "MinGW Makefiles"` for the first command.


## Run
 
| Platform | Command |
|---|---|
| Linux / macOS / MinGW | `./build/OS_Emulator` |
| Windows (Visual Studio) | `build\Release\OS_Emulator.exe` |
 
The path to `config/config.txt` is baked in at build time, so the program can be launched from any directory. `report-util` writes `csopesy-log.txt` to the directory it was launched from.
 

## Commands
 
`initialize` must be run first to access other commands. See `help` for the list of available commands.
 
| Command | Description |
|---|---|
| `initialize` | Read `config/config.txt`, start the scheduler, memory manager, and CPU worker threads |
| `help` | Display the list of commands |
| `clear` | Clear the console |
| `exit` | Stop the scheduler, join all threads and shut down |
| `screen -ls` | Show CPU utilization, cores used/available, and running and finished processes |
| `report-util` | Same report as `screen -ls`, also saved to `logs/csopesy-log.txt` |
| `screen -s <name> <memory_size>` | Create a new process (`[64, 65536]` bytes, power of 2) and attach to its screen |
| `screen -c <name> <memory_size> "<instructions>"` | Create a process with 1–50 semicolon-separated instructions and attach to its screen |
| `screen -r <name>` | Attach to a running process (or view memory access violation details) |
| `scheduler-start` | Continuously generate dummy processes |
| `scheduler-stop` | Stop generating dummy processes |
| `process-smi` | Show CPU utilization, memory usage, and active process memory usage |
| `vmstat` | Show detailed memory, CPU tick, and page-in/page-out statistics |


## Configuration
 
`config/config.txt` is space-separated, one `key value` per line:
 
```
num-cpu 4
scheduler "rr"
quantum-cycles 5
batch-process-freq 2
min-ins 100
max-ins 200
delay-per-exec 0
max-overall-mem 16384
mem-per-frame 64
min-mem-per-proc 64
max-mem-per-proc 4096
```
 
| Parameter | Description |
|---|---|
| `num-cpu` | Number of CPU cores, 1 to 128 |
| `scheduler` | `"fcfs"` (first-come-first-serve) or `"rr"` (round robin) |
| `quantum-cycles` | Time slice per core for round robin, 1 to 2^32. Ignored by FCFS |
| `batch-process-freq` | CPU cycles between generated processes, 1 to 2^32 |
| `min-ins`, `max-ins` | Instruction count range per generated process, 1 to 2^32, with `min-ins <= max-ins` |
| `delay-per-exec` | Extra CPU cycles of busy-waiting between instructions, 0 to 2^32. 0 means one instruction per cycle |
| `max-overall-mem` | Maximum physical memory available in bytes, [64, 65536] and power of 2 |
| `mem-per-frame` | Frame/page size in bytes, [64, 65536] and power of 2 |
| `min-mem-per-proc`, `max-mem-per-proc` | Memory range per generated process in bytes, [64, 65536] and power of 2 |

 
The config is read at when running `initialize`. You may edit the config file after compilation when you rerun this command.


## Project layout
 
```
config/config.txt                      scheduler and memory parameters
include/ and src/
  main.cpp                             command loop and dispatch
  config/Config                        config.txt parsing and validation
  memory/BackingStore                  text file backing store (logs/csopesy-backing-store.txt)
  memory/FramePool                     physical frame allocation and release
  memory/LruReplacer                   LRU page replacement tracking
  memory/MemoryManager                 demand paging and virtual memory access
  memory/PageSerializer                page serialization for backing store
  memory/PageTable.hpp                 per-process page table entries
  process/Process                      process state, lifecycle, and execution facade
  process/Instruction                  instruction representation and screen -c parser
  process/InstructionGenerator         random instruction generation (incl. READ/WRITE)
  process/ProcessExecutor              instruction fetch, decode, execute, and fault stalls
  process/ProcessLogBuffer             thread-safe per-process log buffer
  process/ProcessMemory                per-process virtual address access and violations
  process/SymbolTable.hpp              64-byte / 32-variable symbol table segment
  scheduler/Scheduler                  scheduler thread, CPU workers, FCFS and RR
  scheduler/SchedulerSettings.hpp      scheduler constants (tick length, page fault stalls)
  scheduler/SchedulerTypes.hpp         scheduler policy, request, and snapshot types
  utils/Display, Input                 banner, help and prompt handling
  utils/Reports                        screen -ls, report-util, process-smi, vmstat output
  utils/Time                           MM/DD/YYYY HH:MM:SSAM and HH:MM:SS timestamps
```