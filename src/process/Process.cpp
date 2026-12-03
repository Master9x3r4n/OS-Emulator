#include <process/Process.hpp>

#include <cstdio>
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
      memory_(name_, memorySize),
      executor_(InstructionGenerator::generateRandomInstructions(
          (instructionCount == 0) ? 10 : instructionCount,
          (instructionCount == 0) ? 10 : instructionCount,
          name_, memorySize))
{
}

Process::Process(uint32_t id, std::string name, uint64_t minIns, uint64_t maxIns, uint64_t memorySize)
    : id_(id),
      name_(sanitizeOrGenerateName(id, std::move(name))),
      createdAt_(formatTimestamp(std::chrono::system_clock::now())),
      memory_(name_, memorySize),
      executor_(InstructionGenerator::generateRandomInstructions(minIns, maxIns, name_, memorySize))
{
}

Process::Process(uint32_t id, std::string name, std::vector<Instruction> instructions, uint64_t memorySize)
    : id_(id),
      name_(sanitizeOrGenerateName(id, std::move(name))),
      createdAt_(formatTimestamp(std::chrono::system_clock::now())),
      memory_(name_, memorySize),
      executor_(std::move(instructions))
{
}

Process::~Process() = default;

void Process::markRunning(int core)
{
    core_.store(core);
    state_.store(ProcessState::Running);
    if (startedAt_.empty())
        startedAt_ = formatTimestamp(std::chrono::system_clock::now());
}



void Process::declareVariable(const std::string& var, int64_t value) { symbolTable_.declare(var, value); }
uint16_t Process::readVariable(const std::string& var) { return symbolTable_.read(var); }
void Process::writeVariable(const std::string& var, int64_t value) { symbolTable_.write(var, value); }
void Process::storeVariable(const std::string& var, int64_t value) { symbolTable_.write(var, value); }
uint16_t Process::fetchVariable(const std::string& var) { return symbolTable_.read(var); }
bool Process::hasVariable(const std::string& var) const { return symbolTable_.has(var); }
std::unordered_map<std::string, uint16_t> Process::getSymbolTableSnapshot() const { return symbolTable_.snapshot(); }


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


const Instruction* Process::fetch(uint32_t line) const
{
    return executor_.fetch(line);
}

const Instruction* Process::fetchInstruction() const
{
    return executor_.fetchInstruction();
}

DecodedInstruction Process::decodeInstruction(const Instruction& inst)
{
    return executor_.decodeInstruction(inst, name_, symbolTable_, memory_);
}

void Process::executeInstruction(const DecodedInstruction& decoded, const ExecutionContext& ctx)
{
    executor_.executeInstruction(decoded, ctx, memory_, symbolTable_, logBuffer_);
}

bool Process::step(uint32_t core)
{
    if (executor_.consumeFaultStallTick())
        return false;

    return executor_.stepInternal(
        *this, memory_, symbolTable_, logBuffer_, core, SchedulerSettings::kPageFaultStallTicks);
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

    if (executor_.consumeFaultStallTick())
    {
        return;
    }

    if (delayRemaining_ > 0)
    {
        --delayRemaining_;
        return;
    }

    const bool executed = executor_.stepInternal(
        *this, memory_, symbolTable_, logBuffer_, core, pageFaultStallTicks);

    if (executed && !isFinished() && state_.load() != ProcessState::Waiting)
    {
        delayRemaining_ = delayPerExec;
    }
}


void Process::setMemoryManager(std::shared_ptr<MemoryManager> mm)
{
    memory_.setMemoryManager(std::move(mm), symbolTable_);
}

bool Process::hasMemoryViolation() const { return memory_.hasViolation(); }
std::string Process::violationTime() const { return memory_.violationTime(); }
uint64_t Process::violationAddress() const { return memory_.violationAddress(); }
std::string Process::violationAddressHex() const { return memory_.violationAddressHex(); }