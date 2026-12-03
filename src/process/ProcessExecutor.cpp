#include <process/ProcessExecutor.hpp>

#include <process/Process.hpp>
#include <process/ProcessLogBuffer.hpp>
#include <process/ProcessMemory.hpp>
#include <process/SymbolTable.hpp>

ProcessExecutor::ProcessExecutor(std::vector<Instruction> instructions)
    : instructions_(std::move(instructions))
{
    if (instructions_.empty())
    {
        instructions_.push_back(Instruction::makePrint());
    }
    totalInstructions_ = InstructionGenerator::countTotalInstructions(instructions_);
}

const Instruction* ProcessExecutor::fetch(uint32_t line) const
{
    if (line < instructions_.size())
        return &instructions_[line];
    return nullptr;
}

const Instruction* ProcessExecutor::fetchInstruction() const
{
    if (!loopStack_.empty())
    {
        const auto& top = loopStack_.back();
        if (top.instructions && top.pc < top.instructions->size())
            return &top.instructions->at(top.pc);
        return nullptr;
    }
    return fetch(static_cast<uint32_t>(pc_));
}

void ProcessExecutor::advanceInstructionPointer()
{
    if (!loopStack_.empty())
    {
        auto& top = loopStack_.back();
        ++top.pc;
        if (top.pc >= top.instructions->size())
        {
            ++top.currentRepeat;
            top.pc = 0;
            if (top.currentRepeat >= top.totalRepeats)
            {
                loopStack_.pop_back();
                advanceInstructionPointer();
            }
        }
    }
    else
    {
        ++pc_;
    }
}

void ProcessExecutor::resetExecPhase(ProcessMemory& memory)
{
    execPhase_ = ExecPhase::None;
    memory.resetByteProgress();
    pendingOp1_ = 0;
    pendingOp2_ = 0;
    pendingTargetVal_ = 0;
}

bool ProcessExecutor::consumeFaultStallTick()
{
    if (faultStallRemaining_ > 0)
    {
        --faultStallRemaining_;
        return true;
    }
    return false;
}

bool ProcessExecutor::stepInternal(
    Process& process, ProcessMemory& memory, SymbolTable& symbolTable,
    ProcessLogBuffer& logBuffer, uint32_t core, uint64_t pageFaultStallTicks)
{
    if (process.isFinished())
        return false;

    const bool stallOnFault = (pageFaultStallTicks > 0);

    while (true)
    {
        if (loopStack_.empty() && pc_ >= instructions_.size())
        {
            process.setState(ProcessState::Finished);
            return false;
        }

        const Instruction* inst = fetchInstruction();
        if (!inst)
        {
            process.setState(ProcessState::Finished);
            return false;
        }

        const auto now = std::chrono::system_clock::now();

        switch (inst->type)
        {
        case InstructionType::For: {
            const bool canEnter = loopStack_.size() < InstructionGenerator::kMaxLoopDepth
                                  && inst->repeats > 0
                                  && !inst->nestedInstructions.empty();
            if (!canEnter)
            {
                advanceInstructionPointer();
            }
            else
            {
                LoopFrame frame;
                frame.instructions = &inst->nestedInstructions;
                frame.totalRepeats = inst->repeats;
                frame.currentRepeat = 0;
                frame.pc = 0;
                loopStack_.push_back(frame);
            }
            continue;
        }

        case InstructionType::Sleep: {
            process.putToSleep(inst->sleepTicks);
            break;
        }

        case InstructionType::Print: {
            std::string text = inst->message;
            if (text.empty() && inst->printVar.empty())
            {
                text = "Hello world from " + process.name() + "!";
            }
            else if (!inst->printVar.empty())
            {
                if (execPhase_ == ExecPhase::None)
                    execPhase_ = ExecPhase::Op1;

                const auto sr = memory.stepReadVar(symbolTable, inst->printVar, stallOnFault, pendingOp1_);
                if (sr == ProcessMemory::StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == ProcessMemory::StepResult::Violation)
                {
                    process.setState(ProcessState::Finished);
                    resetExecPhase(memory);
                    return false;
                }
                text += std::to_string(pendingOp1_);
            }
            logBuffer.append(ProcessLogBuffer::formatLogLine(process.name(), core, text, now));
            break;
        }

        case InstructionType::Declare: {
            if (execPhase_ == ExecPhase::None)
                execPhase_ = ExecPhase::Target;

            const auto sr = memory.stepWriteVar(
                symbolTable, inst->declareVar, SymbolTable::clamp(inst->declareValue), stallOnFault);
            if (sr == ProcessMemory::StepResult::Stalled)
            {
                faultStallRemaining_ = pageFaultStallTicks - 1;
                return false;
            }
            if (sr == ProcessMemory::StepResult::Violation)
            {
                process.setState(ProcessState::Finished);
                resetExecPhase(memory);
                return false;
            }
            break;
        }

        case InstructionType::Add:
        case InstructionType::Subtract: {
            if (execPhase_ == ExecPhase::None)
                execPhase_ = ExecPhase::Op1;

            if (execPhase_ == ExecPhase::Op1)
            {
                if (inst->op1.isVariable)
                {
                    const auto sr = memory.stepReadVar(symbolTable, inst->op1.varName, stallOnFault, pendingOp1_);
                    if (sr == ProcessMemory::StepResult::Stalled)
                    {
                        faultStallRemaining_ = pageFaultStallTicks - 1;
                        return false;
                    }
                    if (sr == ProcessMemory::StepResult::Violation)
                    {
                        process.setState(ProcessState::Finished);
                        resetExecPhase(memory);
                        return false;
                    }
                }
                else
                {
                    pendingOp1_ = SymbolTable::clamp(inst->op1.literalValue);
                }
                execPhase_ = ExecPhase::Op2;
            }

            if (execPhase_ == ExecPhase::Op2)
            {
                if (inst->op2.isVariable)
                {
                    const auto sr = memory.stepReadVar(symbolTable, inst->op2.varName, stallOnFault, pendingOp2_);
                    if (sr == ProcessMemory::StepResult::Stalled)
                    {
                        faultStallRemaining_ = pageFaultStallTicks - 1;
                        return false;
                    }
                    if (sr == ProcessMemory::StepResult::Violation)
                    {
                        process.setState(ProcessState::Finished);
                        resetExecPhase(memory);
                        return false;
                    }
                }
                else
                {
                    pendingOp2_ = SymbolTable::clamp(inst->op2.literalValue);
                }

                const int64_t a = pendingOp1_;
                const int64_t b = pendingOp2_;
                pendingTargetVal_ = SymbolTable::clamp(
                    inst->type == InstructionType::Add ? (a + b) : (a - b));
                execPhase_ = ExecPhase::Target;
            }

            if (execPhase_ == ExecPhase::Target)
            {
                const auto sr = memory.stepWriteVar(symbolTable, inst->destVar, pendingTargetVal_, stallOnFault);
                if (sr == ProcessMemory::StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == ProcessMemory::StepResult::Violation)
                {
                    process.setState(ProcessState::Finished);
                    resetExecPhase(memory);
                    return false;
                }
            }
            break;
        }

        case InstructionType::Read: {
            if (execPhase_ == ExecPhase::None)
                execPhase_ = ExecPhase::ReadMem;

            if (execPhase_ == ExecPhase::ReadMem)
            {
                const auto sr = memory.stepReadMem(inst->memoryAddress, stallOnFault, pendingTargetVal_, now);
                if (sr == ProcessMemory::StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == ProcessMemory::StepResult::Violation)
                {
                    process.setState(ProcessState::Finished);
                    resetExecPhase(memory);
                    return false;
                }
                execPhase_ = ExecPhase::Target;
            }

            if (execPhase_ == ExecPhase::Target)
            {
                const auto sr = memory.stepWriteVar(symbolTable, inst->destVar, pendingTargetVal_, stallOnFault);
                if (sr == ProcessMemory::StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == ProcessMemory::StepResult::Violation)
                {
                    process.setState(ProcessState::Finished);
                    resetExecPhase(memory);
                    return false;
                }
            }
            break;
        }

        case InstructionType::Write: {
            if (!memory.isValidAddress(inst->memoryAddress))
            {
                memory.triggerViolation(inst->memoryAddress, now);
                process.setState(ProcessState::Finished);
                resetExecPhase(memory);
                return false;
            }

            if (execPhase_ == ExecPhase::None)
                execPhase_ = ExecPhase::Op1;

            if (execPhase_ == ExecPhase::Op1)
            {
                if (inst->op1.isVariable)
                {
                    const auto sr = memory.stepReadVar(symbolTable, inst->op1.varName, stallOnFault, pendingTargetVal_);
                    if (sr == ProcessMemory::StepResult::Stalled)
                    {
                        faultStallRemaining_ = pageFaultStallTicks - 1;
                        return false;
                    }
                    if (sr == ProcessMemory::StepResult::Violation)
                    {
                        process.setState(ProcessState::Finished);
                        resetExecPhase(memory);
                        return false;
                    }
                }
                else
                {
                    pendingTargetVal_ = SymbolTable::clamp(inst->op1.literalValue);
                }
                execPhase_ = ExecPhase::WriteMem;
            }

            if (execPhase_ == ExecPhase::WriteMem)
            {
                const auto sr = memory.stepWriteMem(inst->memoryAddress, pendingTargetVal_, stallOnFault, now);
                if (sr == ProcessMemory::StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == ProcessMemory::StepResult::Violation)
                {
                    process.setState(ProcessState::Finished);
                    resetExecPhase(memory);
                    return false;
                }
            }
            break;
        }

        default:
            break;
        }

        resetExecPhase(memory);
        process.executed_.fetch_add(1);
        advanceInstructionPointer();

        if (loopStack_.empty() && pc_ >= instructions_.size())
        {
            process.setState(ProcessState::Finished);
        }

        return true;
    }
}

uint16_t ProcessExecutor::resolveOperand(const Operand& op, SymbolTable& symbolTable)
{
    if (op.isVariable)
        return symbolTable.read(op.varName);
    return SymbolTable::clamp(op.literalValue);
}

DecodedInstruction ProcessExecutor::decodeInstruction(
    const Instruction& inst, const std::string& procName,
    SymbolTable& symbolTable, const ProcessMemory& memory)
{
    DecodedInstruction dec;
    dec.type = inst.type;
    dec.isValid = true;

    switch (inst.type)
    {
    case InstructionType::Print: {
        std::string text = inst.message;
        if (text.empty() && inst.printVar.empty())
        {
            text = "Hello world from " + procName + "!";
        }
        else if (!inst.printVar.empty())
        {
            const uint16_t v = symbolTable.read(inst.printVar);
            text += std::to_string(v);
        }
        dec.printOutput = std::move(text);
        break;
    }
    case InstructionType::Declare: {
        dec.targetVar = inst.declareVar;
        dec.computedValue = SymbolTable::clamp(inst.declareValue);
        break;
    }
    case InstructionType::Add: {
        dec.targetVar = inst.destVar;
        const int64_t a = resolveOperand(inst.op1, symbolTable);
        const int64_t b = resolveOperand(inst.op2, symbolTable);
        dec.computedValue = SymbolTable::clamp(a + b);
        break;
    }
    case InstructionType::Subtract: {
        dec.targetVar = inst.destVar;
        const int64_t a = resolveOperand(inst.op1, symbolTable);
        const int64_t b = resolveOperand(inst.op2, symbolTable);
        dec.computedValue = SymbolTable::clamp(a - b);
        break;
    }
    case InstructionType::Sleep: {
        dec.sleepTicks = inst.sleepTicks;
        break;
    }
    case InstructionType::For: {
        dec.forBody = &inst.nestedInstructions;
        dec.forRepeats = inst.repeats;
        break;
    }
    case InstructionType::Read: {
        dec.targetVar = inst.destVar;
        dec.memoryAddress = inst.memoryAddress;
        break;
    }
    case InstructionType::Write: {
        dec.memoryAddress = inst.memoryAddress;
        if (memory.isValidAddress(inst.memoryAddress))
        {
            dec.computedValue = resolveOperand(inst.op1, symbolTable);
        }
        break;
    }
    default: {
        dec.type = InstructionType::Invalid;
        dec.isValid = false;
        break;
    }
    }
    return dec;
}

void ProcessExecutor::executeInstruction(
    const DecodedInstruction& decoded, const ExecutionContext& ctx,
    ProcessMemory& memory, SymbolTable& symbolTable, ProcessLogBuffer& logBuffer)
{
    switch (decoded.type)
    {
    case InstructionType::Print:    handlePrint(decoded, ctx, logBuffer);       break;
    case InstructionType::Declare:  handleDeclare(decoded, symbolTable);        break;
    case InstructionType::Add:      handleAdd(decoded, symbolTable);            break;
    case InstructionType::Subtract: handleSubtract(decoded, symbolTable);       break;
    case InstructionType::Sleep:    handleSleep(decoded, ctx.process);          break;
    case InstructionType::For:      handleFor(decoded);                         break;
    case InstructionType::Read:     handleRead(decoded, ctx, memory, symbolTable); break;
    case InstructionType::Write:    handleWrite(decoded, ctx, memory);          break;
    default:                        handleInvalid();                            break;
    }
}

void ProcessExecutor::handlePrint(const DecodedInstruction& decoded, const ExecutionContext& ctx,
                                  ProcessLogBuffer& logBuffer)
{
    logBuffer.append(ProcessLogBuffer::formatLogLine(ctx.process.name(), ctx.core, decoded.printOutput, ctx.timestamp));
}

void ProcessExecutor::handleDeclare(const DecodedInstruction& decoded, SymbolTable& symbolTable)
{
    symbolTable.declare(decoded.targetVar, decoded.computedValue);
}

void ProcessExecutor::handleAdd(const DecodedInstruction& decoded, SymbolTable& symbolTable)
{
    symbolTable.write(decoded.targetVar, decoded.computedValue);
}

void ProcessExecutor::handleSubtract(const DecodedInstruction& decoded, SymbolTable& symbolTable)
{
    symbolTable.write(decoded.targetVar, decoded.computedValue);
}

void ProcessExecutor::handleSleep(const DecodedInstruction& decoded, Process& process)
{
    process.putToSleep(decoded.sleepTicks);
}

void ProcessExecutor::handleFor(const DecodedInstruction& decoded)
{
    const bool canEnter = loopStack_.size() < InstructionGenerator::kMaxLoopDepth
                          && decoded.forRepeats > 0
                          && decoded.forBody
                          && !decoded.forBody->empty();

    if (!canEnter)
    {
        advanceInstructionPointer();
        return;
    }

    LoopFrame frame;
    frame.instructions = decoded.forBody;
    frame.totalRepeats = decoded.forRepeats;
    frame.currentRepeat = 0;
    frame.pc = 0;
    loopStack_.push_back(frame);
}

void ProcessExecutor::handleRead(const DecodedInstruction& decoded, const ExecutionContext& ctx,
                                 ProcessMemory& memory, SymbolTable& symbolTable)
{
    uint16_t value = 0;
    if (!memory.readUint16(decoded.memoryAddress, value))
    {
        memory.triggerViolation(decoded.memoryAddress, ctx.timestamp);
        ctx.process.setState(ProcessState::Finished);
        return;
    }
    symbolTable.write(decoded.targetVar, value);
}

void ProcessExecutor::handleWrite(const DecodedInstruction& decoded, const ExecutionContext& ctx,
                                  ProcessMemory& memory)
{
    if (!memory.writeUint16(decoded.memoryAddress, decoded.computedValue))
    {
        memory.triggerViolation(decoded.memoryAddress, ctx.timestamp);
        ctx.process.setState(ProcessState::Finished);
    }
}

void ProcessExecutor::handleInvalid()
{
}