#include <process/Process.hpp>

#include <cstdio>
#include <sstream>
#include <utils/Time.hpp>

std::string Process::sanitizeOrGenerateName(uint32_t id, std::string name)
{
    if (name.empty())
    {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "process%02u", id);
        return std::string(buf);
    }
    if (name.length() > kMaxNameLength)
    {
        return name.substr(0, kMaxNameLength);
    }
    return name;
}

Process::Process(uint32_t id, std::string name, uint32_t instructionCount, uint64_t memorySize)
    : id_(id),
      name_(sanitizeOrGenerateName(id, std::move(name))),
      createdAt_(formatTimestamp(std::chrono::system_clock::now())),
      memorySize_(memorySize)
{
    const uint64_t count = (instructionCount == 0) ? 10 : instructionCount;
    instructions_ = InstructionGenerator::generateRandomInstructions(count, count, name_, memorySize_);
    totalInstructions_ = InstructionGenerator::countTotalInstructions(instructions_);
}

Process::Process(uint32_t id, std::string name, uint64_t minIns, uint64_t maxIns, uint64_t memorySize)
    : id_(id),
      name_(sanitizeOrGenerateName(id, std::move(name))),
      createdAt_(formatTimestamp(std::chrono::system_clock::now())),
      memorySize_(memorySize)
{
    instructions_ = InstructionGenerator::generateRandomInstructions(minIns, maxIns, name_, memorySize_);
    totalInstructions_ = InstructionGenerator::countTotalInstructions(instructions_);
}

Process::Process(uint32_t id, std::string name, std::vector<Instruction> instructions, uint64_t memorySize)
    : id_(id),
      name_(sanitizeOrGenerateName(id, std::move(name))),
      createdAt_(formatTimestamp(std::chrono::system_clock::now())),
      instructions_(std::move(instructions)),
      memorySize_(memorySize)
{
    if (instructions_.empty())
    {
        instructions_.push_back(Instruction::makePrint());
    }
    totalInstructions_ = InstructionGenerator::countTotalInstructions(instructions_);
}

Process::~Process() = default;

void Process::markRunning(int core)
{
    core_.store(core);
    state_.store(ProcessState::Running);
    if (startedAt_.empty())
        startedAt_ = formatTimestamp(std::chrono::system_clock::now());
}

// ---------------------------------------------------------------------------
// Symbol Table Delegation
// ---------------------------------------------------------------------------

void Process::declareVariable(const std::string& var, int64_t value) { symbolTable_.declare(var, value); }
uint16_t Process::readVariable(const std::string& var) { return symbolTable_.read(var); }
void Process::writeVariable(const std::string& var, int64_t value) { symbolTable_.write(var, value); }
void Process::storeVariable(const std::string& var, int64_t value) { symbolTable_.write(var, value); }
uint16_t Process::fetchVariable(const std::string& var) { return symbolTable_.read(var); }
bool Process::hasVariable(const std::string& var) const { return symbolTable_.has(var); }
std::unordered_map<std::string, uint16_t> Process::getSymbolTableSnapshot() const { return symbolTable_.snapshot(); }

uint16_t Process::resolveOperand(const Operand& op)
{
    if (op.isVariable)
        return fetchVariable(op.varName);
    return SymbolTable::clamp(op.literalValue);
}

// ---------------------------------------------------------------------------
// Logging Delegation
// ---------------------------------------------------------------------------

std::string Process::generateLogLine(int core, const std::string& message, std::chrono::system_clock::time_point tp) const
{
    return ProcessLogBuffer::formatLogLine(name_, core, message, tp);
}

void Process::appendLog(const std::string& logLine) { logBuffer_.append(logLine); }
std::vector<std::string> Process::getLogs() const { return logBuffer_.getLogs(); }
size_t Process::logCount() const { return logBuffer_.size(); }
void Process::clearLogs() { logBuffer_.clear(); }
size_t Process::maxLogCapacity() const { return logBuffer_.capacity(); }
void Process::setMaxLogCapacity(size_t cap) { logBuffer_.setCapacity(cap); }

// ---------------------------------------------------------------------------
// Sleep Management
// ---------------------------------------------------------------------------

void Process::putToSleep(uint8_t ticks)
{
    sleepTicksRemaining_.store(ticks);
    state_.store(ProcessState::Waiting);
}

void Process::tickSleep()
{
    if (state_.load() != ProcessState::Waiting)
        return;

    uint32_t current = sleepTicksRemaining_.load();
    if (current > 0)
    {
        if (sleepTicksRemaining_.fetch_sub(1) == 1)
        {
            state_.store(ProcessState::Ready);
        }
    }
    else
    {
        state_.store(ProcessState::Ready);
    }
}

// ---------------------------------------------------------------------------
// Pipeline: Fetch, Decode, Execute
// ---------------------------------------------------------------------------

const Instruction* Process::fetch(uint32_t line) const
{
    if (line < instructions_.size())
        return &instructions_[line];
    return nullptr;
}

const Instruction* Process::fetchInstruction() const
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

DecodedInstruction Process::decodeInstruction(const Instruction& inst)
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
            text = "Hello world from " + name_ + "!";
        }
        else if (!inst.printVar.empty())
        {
            const uint16_t v = fetchVariable(inst.printVar);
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
        const int64_t a = resolveOperand(inst.op1);
        const int64_t b = resolveOperand(inst.op2);
        dec.computedValue = SymbolTable::clamp(a + b);
        break;
    }
    case InstructionType::Subtract: {
        dec.targetVar = inst.destVar;
        const int64_t a = resolveOperand(inst.op1);
        const int64_t b = resolveOperand(inst.op2);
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
        if (isValidMemoryAddress(inst.memoryAddress))
        {
            dec.computedValue = resolveOperand(inst.op1);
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

void Process::executeInstruction(const DecodedInstruction& decoded, const ExecutionContext& ctx)
{
    switch (decoded.type)
    {
    case InstructionType::Print:    handlePrint(decoded, ctx);    break;
    case InstructionType::Declare:  handleDeclare(decoded, ctx);  break;
    case InstructionType::Add:      handleAdd(decoded, ctx);      break;
    case InstructionType::Subtract: handleSubtract(decoded, ctx); break;
    case InstructionType::Sleep:    handleSleep(decoded, ctx);    break;
    case InstructionType::For:      handleFor(decoded, ctx);      break;
    case InstructionType::Read:     handleRead(decoded, ctx);     break;
    case InstructionType::Write:    handleWrite(decoded, ctx);    break;
    default:                        handleInvalid(decoded, ctx);  break;
    }
}

void Process::handlePrint(const DecodedInstruction& decoded, const ExecutionContext& ctx)
{
    const std::string line = generateLogLine(ctx.core, decoded.printOutput, ctx.timestamp);
    appendLog(line);
}

void Process::handleDeclare(const DecodedInstruction& decoded, const ExecutionContext& /*ctx*/)
{
    declareVariable(decoded.targetVar, decoded.computedValue);
}

void Process::handleAdd(const DecodedInstruction& decoded, const ExecutionContext& /*ctx*/)
{
    writeVariable(decoded.targetVar, decoded.computedValue);
}

void Process::handleSubtract(const DecodedInstruction& decoded, const ExecutionContext& /*ctx*/)
{
    writeVariable(decoded.targetVar, decoded.computedValue);
}

void Process::handleSleep(const DecodedInstruction& decoded, const ExecutionContext& /*ctx*/)
{
    putToSleep(decoded.sleepTicks);
}

void Process::handleFor(const DecodedInstruction& decoded, const ExecutionContext& /*ctx*/)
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

void Process::handleInvalid(const DecodedInstruction& /*decoded*/, const ExecutionContext& /*ctx*/)
{
}

void Process::advanceInstructionPointer()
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

void Process::resetExecPhase()
{
    execPhase_ = ExecPhase::None;
    byteIndex_ = 0;
    pendingBytes_[0] = 0;
    pendingBytes_[1] = 0;
    pendingOp1_ = 0;
    pendingOp2_ = 0;
    pendingTargetVal_ = 0;
}

Process::StepResult Process::stepReadVar(const std::string& varName, bool stallOnFault, uint16_t& outVal)
{
    if (!memoryManager_)
    {
        outVal = symbolTable_.read(varName);
        return StepResult::Done;
    }

    bool needsZeroInit = false;
    const auto slotOpt = symbolTable_.resolveSlotForRead(varName, needsZeroInit);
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
                name_, baseAddr + byteIndex_, 0, stallOnFault);
            if (res == MemoryManager::AccessResult::InvalidAddress)
            {
                triggerMemoryViolation(baseAddr + byteIndex_, std::chrono::system_clock::now());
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
                name_, baseAddr + byteIndex_, pendingBytes_[byteIndex_], stallOnFault);
            if (res == MemoryManager::AccessResult::InvalidAddress)
            {
                triggerMemoryViolation(baseAddr + byteIndex_, std::chrono::system_clock::now());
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
        symbolTable_.commitSlot(varName, slot);
        outVal = 0;
    }
    else
    {
        outVal = static_cast<uint16_t>(pendingBytes_[0]) |
                 (static_cast<uint16_t>(pendingBytes_[1]) << 8);
    }
    return StepResult::Done;
}

Process::StepResult Process::stepWriteVar(const std::string& varName, uint16_t value, bool stallOnFault)
{
    if (!memoryManager_)
    {
        symbolTable_.write(varName, value);
        return StepResult::Done;
    }

    const auto slotOpt = symbolTable_.resolveSlotForWrite(varName);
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
            name_, baseAddr + byteIndex_, bytes[byteIndex_], stallOnFault);
        if (res == MemoryManager::AccessResult::InvalidAddress)
        {
            triggerMemoryViolation(baseAddr + byteIndex_, std::chrono::system_clock::now());
            return StepResult::Violation;
        }
        if (res == MemoryManager::AccessResult::PageFault && stallOnFault)
        {
            return StepResult::Stalled;
        }
        ++byteIndex_;
    }

    byteIndex_ = 0;
    symbolTable_.commitSlot(varName, slot);
    return StepResult::Done;
}

Process::StepResult Process::stepReadMem(
    uint64_t address, bool stallOnFault, uint16_t& outVal, std::chrono::system_clock::time_point tp)
{
    if (!isValidMemoryAddress(address))
    {
        triggerMemoryViolation(address, tp);
        return StepResult::Violation;
    }

    if (!memoryManager_)
    {
        readMemoryUint16(address, outVal);
        return StepResult::Done;
    }

    while (byteIndex_ < 2)
    {
        const auto res = memoryManager_->stepReadByte(
            name_, address + byteIndex_, pendingBytes_[byteIndex_], stallOnFault);
        if (res == MemoryManager::AccessResult::InvalidAddress)
        {
            triggerMemoryViolation(address + byteIndex_, tp);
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

Process::StepResult Process::stepWriteMem(
    uint64_t address, uint16_t value, bool stallOnFault, std::chrono::system_clock::time_point tp)
{
    if (!isValidMemoryAddress(address))
    {
        triggerMemoryViolation(address, tp);
        return StepResult::Violation;
    }

    if (!memoryManager_)
    {
        writeMemoryUint16(address, value);
        return StepResult::Done;
    }

    const uint8_t bytes[2] = {
        static_cast<uint8_t>(value & 0xFF),
        static_cast<uint8_t>((value >> 8) & 0xFF)
    };

    while (byteIndex_ < 2)
    {
        const auto res = memoryManager_->stepWriteByte(
            name_, address + byteIndex_, bytes[byteIndex_], stallOnFault);
        if (res == MemoryManager::AccessResult::InvalidAddress)
        {
            triggerMemoryViolation(address + byteIndex_, tp);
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

bool Process::stepInternal(uint32_t core, uint64_t pageFaultStallTicks)
{
    if (isFinished())
        return false;

    const bool stallOnFault = (pageFaultStallTicks > 0);

    while (true)
    {
        if (loopStack_.empty() && pc_ >= instructions_.size())
        {
            state_.store(ProcessState::Finished);
            return false;
        }

        const Instruction* inst = fetchInstruction();
        if (!inst)
        {
            state_.store(ProcessState::Finished);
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
            putToSleep(inst->sleepTicks);
            break;
        }

        case InstructionType::Print: {
            std::string text = inst->message;
            if (text.empty() && inst->printVar.empty())
            {
                text = "Hello world from " + name_ + "!";
            }
            else if (!inst->printVar.empty())
            {
                if (execPhase_ == ExecPhase::None)
                    execPhase_ = ExecPhase::Op1;

                const StepResult sr = stepReadVar(inst->printVar, stallOnFault, pendingOp1_);
                if (sr == StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == StepResult::Violation)
                {
                    resetExecPhase();
                    return false;
                }
                text += std::to_string(pendingOp1_);
            }
            appendLog(generateLogLine(core, text, now));
            break;
        }

        case InstructionType::Declare: {
            if (execPhase_ == ExecPhase::None)
                execPhase_ = ExecPhase::Target;

            const StepResult sr = stepWriteVar(
                inst->declareVar, SymbolTable::clamp(inst->declareValue), stallOnFault);
            if (sr == StepResult::Stalled)
            {
                faultStallRemaining_ = pageFaultStallTicks - 1;
                return false;
            }
            if (sr == StepResult::Violation)
            {
                resetExecPhase();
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
                    const StepResult sr = stepReadVar(inst->op1.varName, stallOnFault, pendingOp1_);
                    if (sr == StepResult::Stalled)
                    {
                        faultStallRemaining_ = pageFaultStallTicks - 1;
                        return false;
                    }
                    if (sr == StepResult::Violation)
                    {
                        resetExecPhase();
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
                    const StepResult sr = stepReadVar(inst->op2.varName, stallOnFault, pendingOp2_);
                    if (sr == StepResult::Stalled)
                    {
                        faultStallRemaining_ = pageFaultStallTicks - 1;
                        return false;
                    }
                    if (sr == StepResult::Violation)
                    {
                        resetExecPhase();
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
                const StepResult sr = stepWriteVar(inst->destVar, pendingTargetVal_, stallOnFault);
                if (sr == StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == StepResult::Violation)
                {
                    resetExecPhase();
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
                const StepResult sr = stepReadMem(inst->memoryAddress, stallOnFault, pendingTargetVal_, now);
                if (sr == StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == StepResult::Violation)
                {
                    resetExecPhase();
                    return false;
                }
                execPhase_ = ExecPhase::Target;
            }

            if (execPhase_ == ExecPhase::Target)
            {
                const StepResult sr = stepWriteVar(inst->destVar, pendingTargetVal_, stallOnFault);
                if (sr == StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == StepResult::Violation)
                {
                    resetExecPhase();
                    return false;
                }
            }
            break;
        }

        case InstructionType::Write: {
            if (!isValidMemoryAddress(inst->memoryAddress))
            {
                triggerMemoryViolation(inst->memoryAddress, now);
                resetExecPhase();
                return false;
            }

            if (execPhase_ == ExecPhase::None)
                execPhase_ = ExecPhase::Op1;

            if (execPhase_ == ExecPhase::Op1)
            {
                if (inst->op1.isVariable)
                {
                    const StepResult sr = stepReadVar(inst->op1.varName, stallOnFault, pendingTargetVal_);
                    if (sr == StepResult::Stalled)
                    {
                        faultStallRemaining_ = pageFaultStallTicks - 1;
                        return false;
                    }
                    if (sr == StepResult::Violation)
                    {
                        resetExecPhase();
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
                const StepResult sr = stepWriteMem(inst->memoryAddress, pendingTargetVal_, stallOnFault, now);
                if (sr == StepResult::Stalled)
                {
                    faultStallRemaining_ = pageFaultStallTicks - 1;
                    return false;
                }
                if (sr == StepResult::Violation)
                {
                    resetExecPhase();
                    return false;
                }
            }
            break;
        }

        default:
            break;
        }

        resetExecPhase();
        executed_.fetch_add(1);
        advanceInstructionPointer();

        if (loopStack_.empty() && pc_ >= instructions_.size())
        {
            state_.store(ProcessState::Finished);
        }

        return true;
    }
}

bool Process::step(uint32_t core)
{
    if (faultStallRemaining_ > 0)
    {
        --faultStallRemaining_;
        return false;
    }
    return stepInternal(core, SchedulerSettings::kPageFaultStallTicks);
}

void Process::executeNext(uint32_t core, uint64_t delayPerExec, uint64_t pageFaultStallTicks)
{
    if (isFinished())
    {
        state_.store(ProcessState::Finished);
        return;
    }

    if (state_.load() == ProcessState::Waiting)
    {
        return;
    }

    if (faultStallRemaining_ > 0)
    {
        --faultStallRemaining_;
        return;
    }

    if (delayRemaining_ > 0)
    {
        --delayRemaining_;
        return;
    }

    const bool executed = stepInternal(core, pageFaultStallTicks);

    if (executed && !isFinished() && state_.load() != ProcessState::Waiting)
    {
        delayRemaining_ = delayPerExec;
    }
}

void Process::setMemoryManager(std::shared_ptr<MemoryManager> mm)
{
    memoryManager_ = std::move(mm);
    if (memoryManager_)
    {
        if (!memoryManager_->hasProcess(name_))
        {
            memoryManager_->allocateProcess(name_, memorySize_);
        }
        pageTable_ = memoryManager_->getPageTable(name_);
    }
    else
    {
        pageTable_.reset();
    }
    symbolTable_.bindMemory(memoryManager_, name_);
}

bool Process::hasMemoryViolation() const
{
    return hasMemoryViolation_.load();
}

std::string Process::violationTime() const
{
    std::lock_guard<std::mutex> lk(violationMtx_);
    return violationTime_;
}

uint64_t Process::violationAddress() const
{
    std::lock_guard<std::mutex> lk(violationMtx_);
    return violationAddress_;
}

std::string Process::violationAddressHex() const
{
    std::lock_guard<std::mutex> lk(violationMtx_);
    std::ostringstream oss;
    oss << "0x" << std::hex << violationAddress_;
    return oss.str();
}

bool Process::isValidMemoryAddress(uint64_t address) const
{
    return address < memorySize_ && (memorySize_ - address) >= sizeof(uint16_t);
}

bool Process::readMemoryUint16(uint64_t address, uint16_t& outValue)
{
    if (!isValidMemoryAddress(address))
    {
        return false;
    }

    if (memoryManager_)
    {
        return memoryManager_->readUint16(name_, address, outValue);
    }

    const uint8_t lowByte = fallbackMemory_.count(address) ? fallbackMemory_[address] : 0;
    const uint8_t highByte = fallbackMemory_.count(address + 1) ? fallbackMemory_[address + 1] : 0;
    outValue = static_cast<uint16_t>(lowByte) | (static_cast<uint16_t>(highByte) << 8);
    return true;
}

bool Process::writeMemoryUint16(uint64_t address, uint16_t value)
{
    if (!isValidMemoryAddress(address))
    {
        return false;
    }

    if (memoryManager_)
    {
        return memoryManager_->writeUint16(name_, address, value);
    }

    fallbackMemory_[address] = static_cast<uint8_t>(value & 0xFF);
    fallbackMemory_[address + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
    return true;
}

void Process::triggerMemoryViolation(uint64_t address, std::chrono::system_clock::time_point tp)
{
    {
        std::lock_guard<std::mutex> lk(violationMtx_);
        violationTime_ = formatTimeOfDay(tp);
        violationAddress_ = address;
    }
    hasMemoryViolation_.store(true);
    state_.store(ProcessState::Finished);
}

void Process::handleRead(const DecodedInstruction& decoded, const ExecutionContext& ctx)
{
    uint16_t value = 0;
    if (!readMemoryUint16(decoded.memoryAddress, value))
    {
        triggerMemoryViolation(decoded.memoryAddress, ctx.timestamp);
        return;
    }
    writeVariable(decoded.targetVar, value);
}

void Process::handleWrite(const DecodedInstruction& decoded, const ExecutionContext& ctx)
{
    if (!writeMemoryUint16(decoded.memoryAddress, decoded.computedValue))
    {
        triggerMemoryViolation(decoded.memoryAddress, ctx.timestamp);
    }
}