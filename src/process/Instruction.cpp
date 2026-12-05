/**
 * This submodule contains process related helper functions 
 * and factory methods for the process instructions
 * 
 * This code was only modularized after ya'll made the process.cpp a god class ;-;
 * - Stephy
*/

#include <process/Instruction.hpp>
#include <process/InstructionGenerator.hpp>

#include <cctype>
#include <cstdint>
#include <limits>
#include <sstream>

Operand Operand::fromVariable(std::string name)
{
    Operand op;
    op.isVariable = true;
    op.varName = std::move(name);
    return op;
}

Operand Operand::fromValue(uint16_t val)
{
    Operand op;
    op.isVariable = false;
    op.literalValue = val;
    return op;
}

Instruction Instruction::makePrint(std::string msg, std::string var)
{
    Instruction inst;
    inst.type = InstructionType::Print;
    inst.message = std::move(msg);
    inst.printVar = std::move(var);
    return inst;
}

Instruction Instruction::makeDeclare(std::string var, uint16_t val)
{
    Instruction inst;
    inst.type = InstructionType::Declare;
    inst.declareVar = std::move(var);
    inst.declareValue = val;
    return inst;
}

Instruction Instruction::makeAdd(std::string dest, Operand op1, Operand op2)
{
    Instruction inst;
    inst.type = InstructionType::Add;
    inst.destVar = std::move(dest);
    inst.op1 = std::move(op1);
    inst.op2 = std::move(op2);
    return inst;
}

Instruction Instruction::makeSubtract(std::string dest, Operand op1, Operand op2)
{
    Instruction inst;
    inst.type = InstructionType::Subtract;
    inst.destVar = std::move(dest);
    inst.op1 = std::move(op1);
    inst.op2 = std::move(op2);
    return inst;
}

Instruction Instruction::makeSleep(uint8_t ticks)
{
    Instruction inst;
    inst.type = InstructionType::Sleep;
    inst.sleepTicks = ticks;
    return inst;
}

Instruction Instruction::makeFor(std::vector<Instruction> body, uint32_t repeats)
{
    Instruction inst;
    inst.type = InstructionType::For;
    inst.nestedInstructions = std::move(body);
    inst.repeats = repeats;
    return inst;
}

Instruction Instruction::makeInvalid()
{
    Instruction inst;
    inst.type = InstructionType::Invalid;
    return inst;
}

Instruction Instruction::makeRead(std::string var, uint64_t address)
{
    Instruction inst;
    inst.type = InstructionType::Read;
    inst.destVar = std::move(var);
    inst.memoryAddress = address;
    return inst;
}

Instruction Instruction::makeWrite(uint64_t address, Operand value)
{
    Instruction inst;
    inst.type = InstructionType::Write;
    inst.memoryAddress = address;
    inst.op1 = std::move(value);
    return inst;
}

Instruction Instruction::makeWrite(uint64_t address, uint16_t value)
{
    return makeWrite(address, Operand::fromValue(value));
}

namespace {

std::string trimCopy(const std::string& s)
{
    const size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) {
        return "";
    }
    const size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

bool isValidIdentifier(const std::string& s)
{
    if (s.empty()) {
        return false;
    }
    if (!std::isalpha(static_cast<unsigned char>(s[0])) && s[0] != '_') {
        return false;
    }
    for (size_t i = 1; i < s.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(s[i]);
        if (!std::isalnum(ch) && ch != '_') {
            return false;
        }
    }
    return true;
}

bool parseUnsignedRange(const std::string& s, uint64_t minVal, uint64_t maxVal, uint64_t& out)
{
    if (s.empty()) {
        return false;
    }
    uint64_t val = 0;
    for (char c : s) {
        if (c < '0' || c > '9') {
            return false;
        }
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (val > (std::numeric_limits<uint64_t>::max() - digit) / 10) {
            return false;
        }
        val = val * 10 + digit;
    }
    if (val < minVal || val > maxVal) {
        return false;
    }
    out = val;
    return true;
}

bool parseUint16(const std::string& s, uint16_t& out)
{
    if (s.empty()) {
        return false;
    }

    bool negative = false;
    size_t idx = 0;
    if (s[0] == '-') {
        negative = true;
        idx = 1;
        if (idx >= s.size()) {
            return false;
        }
    }

    uint32_t val = 0;
    for (size_t i = idx; i < s.size(); ++i) {
        const char c = s[i];
        if (c < '0' || c > '9') {
            return false;
        }
        if (!negative && val < 65535U) {
            val = val * 10U + static_cast<uint32_t>(c - '0');
            if (val > 65535U) {
                val = 65535U;
            }
        }
    }

    out = negative ? 0 : static_cast<uint16_t>(val);
    return true;
}

bool parseHexAddress(const std::string& s, uint64_t& out)
{
    if (s.size() < 3 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) {
        return false;
    }
    uint64_t val = 0;
    for (size_t i = 2; i < s.size(); ++i) {
        const char c = s[i];
        uint64_t digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<uint64_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<uint64_t>(10 + (c - 'a'));
        } else if (c >= 'A' && c <= 'F') {
            digit = static_cast<uint64_t>(10 + (c - 'A'));
        } else {
            return false;
        }
        if (val > (std::numeric_limits<uint64_t>::max() - digit) / 16) {
            return false;
        }
        val = val * 16 + digit;
    }
    out = val;
    return true;
}

bool parseOperand(const std::string& s, Operand& out)
{
    uint16_t literal = 0;
    if (parseUint16(s, literal)) {
        out = Operand::fromValue(literal);
        return true;
    }
    if (isValidIdentifier(s)) {
        out = Operand::fromVariable(s);
        return true;
    }
    return false;
}

std::vector<std::string> splitWhitespace(const std::string& s)
{
    std::vector<std::string> tokens;
    std::istringstream iss(s);
    std::string tok;
    while (iss >> tok) {
        tokens.push_back(std::move(tok));
    }
    return tokens;
}

bool splitTopLevelSemicolons(const std::string& input, std::vector<std::string>& outStatements)
{
    outStatements.clear();
    std::string current;
    bool inQuotes = false;
    bool escaped = false;
    int parenDepth = 0;
    int bracketDepth = 0;

    for (char c : input) {
        if (inQuotes) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                inQuotes = false;
            }
            current.push_back(c);
            continue;
        }

        if (c == '"') {
            inQuotes = true;
            current.push_back(c);
            continue;
        }
        if (c == '(') {
            ++parenDepth;
            current.push_back(c);
            continue;
        }
        if (c == ')') {
            if (parenDepth == 0) {
                return false;
            }
            --parenDepth;
            current.push_back(c);
            continue;
        }
        if (c == '[') {
            ++bracketDepth;
            current.push_back(c);
            continue;
        }
        if (c == ']') {
            if (bracketDepth == 0) {
                return false;
            }
            --bracketDepth;
            current.push_back(c);
            continue;
        }
        if (c == ';' && parenDepth == 0 && bracketDepth == 0) {
            outStatements.push_back(trimCopy(current));
            current.clear();
            continue;
        }

        current.push_back(c);
    }

    if (inQuotes || parenDepth != 0 || bracketDepth != 0) {
        return false;
    }

    outStatements.push_back(trimCopy(current));

    if (outStatements.size() > 1 && outStatements.back().empty()) {
        outStatements.pop_back();
    }

    if (outStatements.empty()) {
        return false;
    }

    for (const auto& stmt : outStatements) {
        if (stmt.empty()) {
            return false;
        }
    }

    return true;
}

bool parsePrintStmt(const std::string& rest, Instruction& out)
{
    if (rest.size() < 2 || rest.front() != '(' || rest.back() != ')') {
        return false;
    }

    const std::string inner = trimCopy(rest.substr(1, rest.size() - 2));
    if (inner.empty()) {
        out = Instruction::makePrint();
        return true;
    }

    if (inner.front() == '"') {
        std::string msg;
        size_t i = 1;
        bool closed = false;
        while (i < inner.size()) {
            const char c = inner[i];
            if (c == '\\' && i + 1 < inner.size()) {
                msg.push_back(inner[i + 1]);
                i += 2;
            } else if (c == '"') {
                closed = true;
                ++i;
                break;
            } else {
                msg.push_back(c);
                ++i;
            }
        }
        if (!closed) {
            return false;
        }

        const std::string tail = trimCopy(inner.substr(i));
        if (tail.empty()) {
            out = Instruction::makePrint(std::move(msg));
            return true;
        }
        if (tail.front() != '+') {
            return false;
        }
        const std::string varName = trimCopy(tail.substr(1));
        if (!isValidIdentifier(varName)) {
            return false;
        }
        out = Instruction::makePrint(std::move(msg), varName);
        return true;
    }

    if (isValidIdentifier(inner)) {
        out = Instruction::makePrint("", inner);
        return true;
    }

    return false;
}

bool parseInstructionBlock(const std::string& block, size_t currentDepth,
                           std::vector<Instruction>& outInstructions, bool enforceTopLimit);

bool parseForStmt(const std::string& rest, size_t currentDepth, Instruction& out)
{
    if (currentDepth >= InstructionGenerator::kMaxLoopDepth) {
        return false;
    }
    if (rest.size() < 2 || rest.front() != '(' || rest.back() != ')') {
        return false;
    }

    const std::string inner = trimCopy(rest.substr(1, rest.size() - 2));
    if (inner.empty() || inner.front() != '[') {
        return false;
    }

    int bracketDepth = 0;
    bool inQuotes = false;
    bool escaped = false;
    size_t closeBracketIdx = std::string::npos;

    for (size_t i = 0; i < inner.size(); ++i) {
        const char c = inner[i];
        if (inQuotes) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                inQuotes = false;
            }
            continue;
        }
        if (c == '"') {
            inQuotes = true;
        } else if (c == '[') {
            ++bracketDepth;
        } else if (c == ']') {
            --bracketDepth;
            if (bracketDepth == 0) {
                closeBracketIdx = i;
                break;
            }
        }
    }

    if (closeBracketIdx == std::string::npos) {
        return false;
    }

    const std::string bodyStr = inner.substr(1, closeBracketIdx - 1);
    const std::string afterBracket = trimCopy(inner.substr(closeBracketIdx + 1));
    if (afterBracket.empty() || afterBracket.front() != ',') {
        return false;
    }

    const std::string repeatsStr = trimCopy(afterBracket.substr(1));
    uint64_t repeats = 0;
    if (!parseUnsignedRange(repeatsStr, 1ULL, std::numeric_limits<uint32_t>::max(), repeats)) {
        return false;
    }

    std::vector<Instruction> body;
    if (!parseInstructionBlock(bodyStr, currentDepth + 1, body, false)) {
        return false;
    }

    out = Instruction::makeFor(std::move(body), static_cast<uint32_t>(repeats));
    return true;
}

bool parseSingleStatement(const std::string& stmt, size_t currentDepth, Instruction& out)
{
    size_t kwEnd = 0;
    while (kwEnd < stmt.size() && std::isalpha(static_cast<unsigned char>(stmt[kwEnd]))) {
        ++kwEnd;
    }
    if (kwEnd == 0) {
        return false;
    }

    const std::string keyword = stmt.substr(0, kwEnd);
    const std::string rest = trimCopy(stmt.substr(kwEnd));
    const bool hasSpaceAfterKw = (kwEnd < stmt.size()) &&
                                 std::isspace(static_cast<unsigned char>(stmt[kwEnd]));

    if (keyword == "PRINT") {
        return parsePrintStmt(rest, out);
    }

    if (keyword == "FOR") {
        return parseForStmt(rest, currentDepth, out);
    }

    if (keyword == "SLEEP") {
        std::string argStr;
        if (!rest.empty() && rest.front() == '(' && rest.back() == ')') {
            argStr = trimCopy(rest.substr(1, rest.size() - 2));
        } else if (hasSpaceAfterKw) {
            const auto args = splitWhitespace(rest);
            if (args.size() != 1) {
                return false;
            }
            argStr = args[0];
        } else {
            return false;
        }

        uint64_t ticks = 0;
        if (!parseUnsignedRange(argStr, 0ULL, 255ULL, ticks)) {
            return false;
        }
        out = Instruction::makeSleep(static_cast<uint8_t>(ticks));
        return true;
    }

    if (!hasSpaceAfterKw) {
        return false;
    }

    const auto args = splitWhitespace(rest);

    if (keyword == "DECLARE") {
        if (args.size() != 2 || !isValidIdentifier(args[0])) {
            return false;
        }
        uint16_t val = 0;
        if (!parseUint16(args[1], val)) {
            return false;
        }
        out = Instruction::makeDeclare(args[0], val);
        return true;
    }

    if (keyword == "ADD" || keyword == "SUBTRACT") {
        if (args.size() != 3 || !isValidIdentifier(args[0])) {
            return false;
        }
        Operand op1;
        Operand op2;
        if (!parseOperand(args[1], op1) || !parseOperand(args[2], op2)) {
            return false;
        }
        out = (keyword == "ADD")
                  ? Instruction::makeAdd(args[0], std::move(op1), std::move(op2))
                  : Instruction::makeSubtract(args[0], std::move(op1), std::move(op2));
        return true;
    }

    if (keyword == "READ") {
        if (args.size() != 2 || !isValidIdentifier(args[0])) {
            return false;
        }
        uint64_t addr = 0;
        if (!parseHexAddress(args[1], addr)) {
            return false;
        }
        out = Instruction::makeRead(args[0], addr);
        return true;
    }

    if (keyword == "WRITE") {
        if (args.size() != 2) {
            return false;
        }
        uint64_t addr = 0;
        Operand val;
        if (!parseHexAddress(args[0], addr) || !parseOperand(args[1], val)) {
            return false;
        }
        out = Instruction::makeWrite(addr, std::move(val));
        return true;
    }

    return false;
}

bool parseInstructionBlock(const std::string& block, size_t currentDepth,
                           std::vector<Instruction>& outInstructions, bool enforceTopLimit)
{
    outInstructions.clear();

    std::vector<std::string> statements;
    if (!splitTopLevelSemicolons(block, statements)) {
        return false;
    }

    if (enforceTopLimit) {
        if (statements.size() < kMinUserInstructions ||
            statements.size() > kMaxUserInstructions) {
            return false;
        }
    } else if (statements.empty()) {
        return false;
    }

    std::vector<Instruction> parsed;
    parsed.reserve(statements.size());
    for (const auto& stmt : statements) {
        Instruction inst;
        if (!parseSingleStatement(stmt, currentDepth, inst)) {
            return false;
        }
        parsed.push_back(std::move(inst));
    }

    outInstructions = std::move(parsed);
    return true;
}

} // namespace

bool parseInstructions(const std::string& input, std::vector<Instruction>& outInstructions)
{
    return parseInstructionBlock(input, 0, outInstructions, true);
}