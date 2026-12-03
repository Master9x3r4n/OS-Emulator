#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <process/Instruction.hpp>
#include <process/InstructionGenerator.hpp>

class Process;
class ProcessLogBuffer;
class ProcessMemory;
class SymbolTable;

class ProcessExecutor {
public:
    explicit ProcessExecutor(std::vector<Instruction> instructions);

    uint32_t totalInstructions() const { return totalInstructions_; }

    const Instruction* fetch(uint32_t line) const;
    const Instruction* fetchInstruction() const;

    bool consumeFaultStallTick();
    bool stepInternal(Process& process, ProcessMemory& memory, SymbolTable& symbolTable,
                      ProcessLogBuffer& logBuffer, uint32_t core, uint64_t pageFaultStallTicks);

    DecodedInstruction decodeInstruction(const Instruction& inst, const std::string& procName,
                                         SymbolTable& symbolTable, const ProcessMemory& memory);
    void executeInstruction(const DecodedInstruction& decoded, const ExecutionContext& ctx,
                            ProcessMemory& memory, SymbolTable& symbolTable,
                            ProcessLogBuffer& logBuffer);

private:
    struct LoopFrame {
        const std::vector<Instruction>* instructions = nullptr;
        uint32_t totalRepeats = 0;
        uint32_t currentRepeat = 0;
        size_t pc = 0;
    };

    enum class ExecPhase {
        None,
        Op1,
        Op2,
        Target,
        ReadMem,
        WriteMem
    };

    void advanceInstructionPointer();
    void resetExecPhase(ProcessMemory& memory);

    uint16_t resolveOperand(const Operand& op, SymbolTable& symbolTable);

    void handlePrint(const DecodedInstruction& decoded, const ExecutionContext& ctx,
                     ProcessLogBuffer& logBuffer);
    void handleDeclare(const DecodedInstruction& decoded, SymbolTable& symbolTable);
    void handleAdd(const DecodedInstruction& decoded, SymbolTable& symbolTable);
    void handleSubtract(const DecodedInstruction& decoded, SymbolTable& symbolTable);
    void handleSleep(const DecodedInstruction& decoded, Process& process);
    void handleFor(const DecodedInstruction& decoded);
    void handleRead(const DecodedInstruction& decoded, const ExecutionContext& ctx,
                    ProcessMemory& memory, SymbolTable& symbolTable);
    void handleWrite(const DecodedInstruction& decoded, const ExecutionContext& ctx,
                     ProcessMemory& memory);
    void handleInvalid();

    std::vector<Instruction> instructions_;
    uint32_t totalInstructions_ = 0;
    size_t pc_ = 0;
    std::vector<LoopFrame> loopStack_;

    uint64_t faultStallRemaining_ = 0;
    ExecPhase execPhase_ = ExecPhase::None;
    uint16_t pendingOp1_ = 0;
    uint16_t pendingOp2_ = 0;
    uint16_t pendingTargetVal_ = 0;
};