#include "IROptimizer.hpp"

#include "IRAnalysis.hpp"
#include "IRVerifier.hpp"
#include "../NumericLiteral.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace zplus::ir {
namespace {

using zplus::semantic::Type;
using zplus::semantic::TypeKind;

void verifyOrThrow(const Module& module) {
    const auto diagnostics = verifyModule(module);
    if (diagnostics.empty()) return;
    const auto& diagnostic = diagnostics.front();
    throw std::runtime_error(
        "IR optimization rejected invalid IR (" + diagnostic.code + "): " +
        diagnostic.message);
}

bool isReference(const Value& value) {
    return value.kind == Value::Kind::Identifier ||
        (value.kind == Value::Kind::Unknown &&
         !value.name.empty() && value.name.front() == '%');
}

bool isUseOperand(const Instruction& instruction, std::size_t index) {
    const Opcode opcode = instruction.opcode();
    if (opcode == Opcode::Store) return index == 1;
    if (isCompoundAssignmentOpcode(opcode)) return index < 2;
    if (opcode == Opcode::PreInc || opcode == Opcode::PostInc ||
        opcode == Opcode::PreDec || opcode == Opcode::PostDec ||
        opcode == Opcode::Dec) {
        return index == 0;
    }
    if (opcode == Opcode::Alloc || opcode == Opcode::Freeze ||
        opcode == Opcode::Param || opcode == Opcode::ScopePush ||
        opcode == Opcode::ScopePop || opcode == Opcode::TryPush ||
        opcode == Opcode::TryPop || opcode == Opcode::Branch) {
        return false;
    }
    if (opcode == Opcode::ConditionalBranch) return index == 0;
    if (opcode == Opcode::Switch) {
        return index == 0 ||
            (index > 0 && index + 1 < instruction.operands.size() &&
             index % 2 == 1);
    }
    if (opcode == Opcode::Call || opcode == Opcode::CallIndirect ||
        opcode == Opcode::DeferPush) return index > 0;
    if (opcode == Opcode::StructNew) return index > 0;
    if (opcode == Opcode::Member || opcode == Opcode::MemberPointer || opcode == Opcode::Is) {
        return index == 0;
    }
    if (opcode == Opcode::MemberStore) return index == 0 || index == 2;
    return true;
}

bool isNumber(const Value& value, double& number) {
    if (value.kind != Value::Kind::Number) return false;
    if (value.hasNumericValue) {
        number = value.numericValue;
        return true;
    }
    return zplus::numeric::parseLiteral(value.name, number);
}

bool isBoolean(const Value& value, bool& boolean) {
    if (value.kind != Value::Kind::Boolean) return false;
    if (value.name == "true" || value.name == "True") {
        boolean = true;
        return true;
    }
    if (value.name == "false" || value.name == "False") {
        boolean = false;
        return true;
    }
    return false;
}

Value makeNumber(double number) {
    char buffer[128];
    const auto converted = std::to_chars(
        buffer, buffer + sizeof(buffer), number,
        std::chars_format::general, std::numeric_limits<double>::max_digits10);
    if (converted.ec != std::errc{}) {
        throw std::runtime_error("could not format a folded numeric literal");
    }
    Value value{
        std::string(buffer, converted.ptr),
        Value::Kind::Number
    };
    value.type = Type::number();
    value.numericValue = number;
    value.hasNumericValue = true;
    return value;
}

Value makeBoolean(bool boolean) {
    Value value{boolean ? "true" : "false", Value::Kind::Boolean};
    value.type = Type::boolean();
    return value;
}

using TypeFacts = std::unordered_map<std::string, TypeKind>;

TypeFacts collectTypeFacts(const Function& function) {
    TypeFacts types;
    for (const Parameter& parameter : function.parameters) {
        if (parameter.type.kind != TypeKind::Unknown) {
            types.insert_or_assign(parameter.name, parameter.type.kind);
        }
    }
    for (const BasicBlock& block : function.blocks) {
        for (const Instruction& instruction : block.instructions) {
            if (instruction.opcode() == Opcode::Alloc &&
                !instruction.operands.empty() &&
                instruction.operands.front().type.kind != TypeKind::Unknown) {
                types.insert_or_assign(
                    instruction.operands.front().name,
                    instruction.operands.front().type.kind);
            }
            if (instruction.hasResult() &&
                instruction.resultType.kind != TypeKind::Unknown) {
                types.insert_or_assign(
                    instruction.result, instruction.resultType.kind);
            }
        }
    }
    return types;
}

TypeKind valueType(const Value& value, const TypeFacts& types) {
    if (value.type.kind != TypeKind::Unknown) return value.type.kind;
    switch (value.kind) {
        case Value::Kind::Number: return TypeKind::Number;
        case Value::Kind::String: return TypeKind::String;
        case Value::Kind::Character: return TypeKind::Character;
        case Value::Kind::Boolean: return TypeKind::Boolean;
        case Value::Kind::Null: return TypeKind::Null;
        case Value::Kind::Identifier:
        case Value::Kind::Unknown:
            if (const auto found = types.find(value.name); found != types.end()) {
                return found->second;
            }
            return TypeKind::Unknown;
    }
    return TypeKind::Unknown;
}

bool operandsAreNumbers(
    const Instruction& instruction,
    const TypeFacts& types
) {
    return instruction.operands.size() >= 2 &&
        valueType(instruction.operands[0], types) == TypeKind::Number &&
        valueType(instruction.operands[1], types) == TypeKind::Number;
}

std::uint64_t integerMask(TypeKind type) {
    const unsigned width = zplus::semantic::integerWidthBits(type);
    return width == 64 ? std::numeric_limits<std::uint64_t>::max()
                       : (std::uint64_t{1} << width) - 1;
}

bool parseIntegerValue(const Value& value, TypeKind type, std::uint64_t& bits) {
    if (!zplus::semantic::isIntegerType(type) ||
        value.kind != Value::Kind::Number) {
        return false;
    }
    std::string_view text(value.name);
    const bool negative = !text.empty() && text.front() == '-';
    if (negative) text.remove_prefix(1);
    int base = 10;
    if (text.size() > 2 && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'X' ||
         text[1] == 'b' || text[1] == 'B')) {
        base = (text[1] == 'b' || text[1] == 'B') ? 2 : 16;
        text.remove_prefix(2);
    }
    std::uint64_t magnitude = 0;
    const auto parsed = std::from_chars(
        text.data(), text.data() + text.size(), magnitude, base);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) {
        return false;
    }
    const unsigned width = zplus::semantic::integerWidthBits(type);
    const bool signedType = zplus::semantic::isSignedIntegerType(type);
    const std::uint64_t signBit = std::uint64_t{1} << (width - 1);
    if (negative) {
        if (!signedType || magnitude > signBit) return false;
        bits = std::uint64_t{0} - magnitude;
    } else if (signedType) {
        if (magnitude >= signBit) return false;
        bits = magnitude;
    } else {
        if (magnitude > integerMask(type)) return false;
        bits = magnitude;
    }
    bits &= integerMask(type);
    return true;
}

std::int64_t signedIntegerBits(std::uint64_t bits, TypeKind type) {
    const unsigned width = zplus::semantic::integerWidthBits(type);
    bits &= integerMask(type);
    if (width == 64) return std::bit_cast<std::int64_t>(bits);
    const std::uint64_t sign = std::uint64_t{1} << (width - 1);
    return static_cast<std::int64_t>((bits ^ sign) - sign);
}

std::uint64_t promoteIntegerBits(
    std::uint64_t bits,
    TypeKind source,
    TypeKind target
) {
    const unsigned sourceWidth = zplus::semantic::integerWidthBits(source);
    if (zplus::semantic::isSignedIntegerType(source) &&
        sourceWidth < 64 &&
        (bits & (std::uint64_t{1} << (sourceWidth - 1)))) {
        bits |= ~integerMask(source);
    }
    return bits & integerMask(target);
}

Value makeIntegerValue(std::uint64_t bits, TypeKind type) {
    const std::string text = zplus::semantic::isSignedIntegerType(type)
        ? std::to_string(signedIntegerBits(bits, type))
        : std::to_string(bits & integerMask(type));
    Value value{text, Value::Kind::Number};
    value.type = Type(type);
    return value;
}

void rewriteUses(
    Instruction& instruction,
    const InstructionLiveness& liveness,
    const std::unordered_map<std::string, Value>& replacements,
    std::size_t& changed
) {
    for (std::size_t index = 0; index < instruction.operands.size(); ++index) {
        Value& operand = instruction.operands[index];
        if (!isUseOperand(instruction, index) ||
            !liveness.uses.contains(operand.name)) {
            continue;
        }
        const auto replacement = replacements.find(operand.name);
        if (replacement == replacements.end()) continue;
        Value value = replacement->second;
        if (value.type.kind == TypeKind::Unknown) {
            value.type = operand.type;
        }
        operand = std::move(value);
        ++changed;
    }
}

bool replaceWithMove(Instruction& instruction, Value value) {
    if (!instruction.hasResult()) return false;
    instruction.setOpcode(Opcode::Move);
    instruction.operands.clear();
    instruction.operands.push_back(std::move(value));
    instruction.comment.clear();
    return true;
}

bool foldInstruction(
    Instruction& instruction,
    const TypeFacts& types
) {
    if (instruction.opcode() == Opcode::Select &&
        instruction.operands.size() == 3) {
        bool condition = false;
        if (isBoolean(instruction.operands[0], condition)) {
            return replaceWithMove(
                instruction,
                instruction.operands[condition ? 1 : 2]);
        }
    }

    if (instruction.opcode() == Opcode::Not &&
        instruction.operands.size() == 1) {
        bool operand = false;
        if (isBoolean(instruction.operands.front(), operand)) {
            return replaceWithMove(instruction, makeBoolean(!operand));
        }
    }

    if ((instruction.opcode() == Opcode::Neg ||
         instruction.opcode() == Opcode::Pos) &&
        instruction.operands.size() == 1 &&
        instruction.resultType.kind == TypeKind::Number) {
        double operand = 0.0;
        if (isNumber(instruction.operands.front(), operand) &&
            std::isfinite(operand)) {
            const double result =
                instruction.opcode() == Opcode::Neg ? -operand : operand;
            if (std::isfinite(result)) {
                return replaceWithMove(instruction, makeNumber(result));
            }
        }
    }

    if (instruction.opcode() == Opcode::And || instruction.opcode() == Opcode::Or) {
        if (instruction.operands.size() != 2 ||
            instruction.resultType.kind != TypeKind::Boolean) {
            return false;
        }
        bool left = false;
        bool right = false;
        if (isBoolean(instruction.operands[0], left) &&
            isBoolean(instruction.operands[1], right)) {
            return replaceWithMove(
                instruction,
                makeBoolean(instruction.opcode() == Opcode::And
                    ? left && right
                    : left || right));
        }
    }

    if (instruction.operands.size() != 2) return false;
    const Opcode opcode = instruction.opcode();
    const TypeKind resultKind = instruction.resultType.kind;
    if (zplus::semantic::isIntegerType(resultKind)) {
        const TypeKind leftKind = valueType(instruction.operands[0], types);
        const TypeKind rightKind = valueType(instruction.operands[1], types);
        if (!zplus::semantic::isIntegerType(leftKind) ||
            !zplus::semantic::isIntegerType(rightKind)) {
            return false;
        }
        std::uint64_t left = 0;
        std::uint64_t right = 0;
        if (!parseIntegerValue(instruction.operands[0], leftKind, left) ||
            !parseIntegerValue(instruction.operands[1], rightKind, right)) {
            return false;
        }
        const auto common = zplus::semantic::commonIntegerType(
            Type(leftKind), Type(rightKind));
        if (common.kind != resultKind) return false;
        left = promoteIntegerBits(left, leftKind, resultKind);
        right = promoteIntegerBits(right, rightKind, resultKind);
        const std::uint64_t mask = integerMask(resultKind);
        const unsigned width =
            zplus::semantic::integerWidthBits(resultKind);
        std::uint64_t result = 0;
        if (opcode == Opcode::Add) result = left + right;
        else if (opcode == Opcode::Sub) result = left - right;
        else if (opcode == Opcode::Mul) result = left * right;
        else if (opcode == Opcode::BitAnd) result = left & right;
        else if (opcode == Opcode::BitOr) result = left | right;
        else if (opcode == Opcode::BitXor) result = left ^ right;
        else if (opcode == Opcode::Div || opcode == Opcode::Mod) {
            if (right == 0) return false;
            if (zplus::semantic::isSignedIntegerType(resultKind)) {
                const std::int64_t signedLeft =
                    signedIntegerBits(left, resultKind);
                const std::int64_t signedRight =
                    signedIntegerBits(right, resultKind);
                if (width == 64 &&
                    signedLeft == std::numeric_limits<std::int64_t>::min() &&
                    signedRight == -1) {
                    return false;
                }
                const std::int64_t signedResult =
                    opcode == Opcode::Div
                        ? signedLeft / signedRight
                        : signedLeft % signedRight;
                result = static_cast<std::uint64_t>(signedResult);
            } else {
                result = opcode == Opcode::Div
                    ? left / right
                    : left % right;
            }
        } else if (opcode == Opcode::ShiftLeft ||
                   opcode == Opcode::ShiftRight) {
            const bool negativeCount =
                zplus::semantic::isSignedIntegerType(rightKind) &&
                signedIntegerBits(right, rightKind) < 0;
            const std::uint64_t count =
                zplus::semantic::isSignedIntegerType(rightKind)
                    ? static_cast<std::uint64_t>(
                          std::max<std::int64_t>(
                              0, signedIntegerBits(right, rightKind)))
                    : right;
            if (negativeCount || count >= width) return false;
            if (opcode == Opcode::ShiftLeft) {
                result = left << count;
            } else if (zplus::semantic::isSignedIntegerType(resultKind)) {
                result = static_cast<std::uint64_t>(
                    signedIntegerBits(left, resultKind) >> count);
            } else {
                result = left >> count;
            }
        } else {
            return false;
        }
        return replaceWithMove(
            instruction, makeIntegerValue(result & mask, resultKind));
    }

    if (opcode == Opcode::CmpEq || opcode == Opcode::CmpNe ||
        opcode == Opcode::CmpLt || opcode == Opcode::CmpLe ||
        opcode == Opcode::CmpGt || opcode == Opcode::CmpGe) {
        const TypeKind leftKind = valueType(instruction.operands[0], types);
        const TypeKind rightKind = valueType(instruction.operands[1], types);
        if (zplus::semantic::isIntegerType(leftKind) &&
            zplus::semantic::isIntegerType(rightKind)) {
            const auto common = zplus::semantic::commonIntegerType(
                Type(leftKind), Type(rightKind));
            if (!zplus::semantic::isIntegerType(common.kind)) return false;
            std::uint64_t left = 0;
            std::uint64_t right = 0;
            if (!parseIntegerValue(
                    instruction.operands[0], leftKind, left) ||
                !parseIntegerValue(
                    instruction.operands[1], rightKind, right)) {
                return false;
            }
            left = promoteIntegerBits(left, leftKind, common.kind);
            right = promoteIntegerBits(right, rightKind, common.kind);
            bool result = false;
            if (zplus::semantic::isSignedIntegerType(common.kind)) {
                const auto signedLeft =
                    signedIntegerBits(left, common.kind);
                const auto signedRight =
                    signedIntegerBits(right, common.kind);
                if (opcode == Opcode::CmpEq) result = signedLeft == signedRight;
                else if (opcode == Opcode::CmpNe) result = signedLeft != signedRight;
                else if (opcode == Opcode::CmpLt) result = signedLeft < signedRight;
                else if (opcode == Opcode::CmpLe) result = signedLeft <= signedRight;
                else if (opcode == Opcode::CmpGt) result = signedLeft > signedRight;
                else result = signedLeft >= signedRight;
            } else {
                if (opcode == Opcode::CmpEq) result = left == right;
                else if (opcode == Opcode::CmpNe) result = left != right;
                else if (opcode == Opcode::CmpLt) result = left < right;
                else if (opcode == Opcode::CmpLe) result = left <= right;
                else if (opcode == Opcode::CmpGt) result = left > right;
                else result = left >= right;
            }
            return replaceWithMove(instruction, makeBoolean(result));
        }
    }

    if (opcode == Opcode::Add || opcode == Opcode::Sub ||
        opcode == Opcode::Mul || opcode == Opcode::Div) {
        if (instruction.resultType.kind != TypeKind::Number ||
            !operandsAreNumbers(instruction, types)) {
            return false;
        }
        double left = 0.0;
        double right = 0.0;
        if (!isNumber(instruction.operands[0], left) ||
            !isNumber(instruction.operands[1], right) ||
            !std::isfinite(left) || !std::isfinite(right) ||
            (opcode == Opcode::Div && right == 0.0)) {
            return false;
        }
        double result = 0.0;
        if (opcode == Opcode::Add) result = left + right;
        else if (opcode == Opcode::Sub) result = left - right;
        else if (opcode == Opcode::Mul) result = left * right;
        else result = left / right;
        if (!std::isfinite(result)) return false;
        return replaceWithMove(instruction, makeNumber(result));
    }

    if (isComparisonOpcode(opcode) &&
        instruction.resultType.kind == TypeKind::Boolean &&
        operandsAreNumbers(instruction, types)) {
        double left = 0.0;
        double right = 0.0;
        if (!isNumber(instruction.operands[0], left) ||
            !isNumber(instruction.operands[1], right) ||
            !std::isfinite(left) || !std::isfinite(right)) {
            return false;
        }
        bool result = false;
        if (opcode == Opcode::CmpEq) result = left == right;
        else if (opcode == Opcode::CmpNe) result = left != right;
        else if (opcode == Opcode::CmpLt) result = left < right;
        else if (opcode == Opcode::CmpLe) result = left <= right;
        else if (opcode == Opcode::CmpGt) result = left > right;
        else if (opcode == Opcode::CmpGe) result = left >= right;
        else return false;
        return replaceWithMove(instruction, makeBoolean(result));
    }

    return false;
}

bool isPureNumericExpression(
    const Instruction& instruction,
    const TypeFacts& types
) {
    return instruction.hasResult() &&
        instruction.resultType.kind == TypeKind::Number &&
        (instruction.opcode() == Opcode::Add ||
         instruction.opcode() == Opcode::Sub ||
         instruction.opcode() == Opcode::Mul) &&
        operandsAreNumbers(instruction, types);
}

bool isSafeToDiscard(
    const Instruction& instruction,
    const TypeFacts& types
) {
    if (!instruction.hasResult()) return false;
    const Opcode opcode = instruction.opcode();
    if (opcode == Opcode::Move || opcode == Opcode::Pos || opcode == Opcode::Neg) {
        return instruction.resultType.kind != TypeKind::Unknown;
    }
    if ((opcode == Opcode::Add || opcode == Opcode::Sub || opcode == Opcode::Mul) &&
        isPureNumericExpression(instruction, types)) {
        return true;
    }
    if ((opcode == Opcode::And || opcode == Opcode::Or) &&
        instruction.resultType.kind == TypeKind::Boolean &&
        instruction.operands.size() == 2 &&
        valueType(instruction.operands[0], types) == TypeKind::Boolean &&
        valueType(instruction.operands[1], types) == TypeKind::Boolean) {
        return true;
    }
    if (opcode == Opcode::Not && instruction.resultType.kind == TypeKind::Boolean &&
        instruction.operands.size() == 1 &&
        valueType(instruction.operands.front(), types) == TypeKind::Boolean) {
        return true;
    }
    if (isComparisonOpcode(opcode) &&
        instruction.resultType.kind == TypeKind::Boolean &&
        operandsAreNumbers(instruction, types)) {
        return true;
    }
    return false;
}

bool hasOnlyLocalUses(
    const FunctionLiveness& analysis,
    const std::string& name,
    std::size_t blockIndex
) {
    for (std::size_t index = 0; index < analysis.blocks.size(); ++index) {
        if (index != blockIndex && analysis.blocks[index].liveIn.contains(name)) {
            return false;
        }
        if (index != blockIndex && analysis.blocks[index].liveOut.contains(name)) {
            return false;
        }
        for (const InstructionLiveness& instruction :
             analysis.blocks[index].instructions) {
            if (index != blockIndex && instruction.uses.contains(name)) {
                return false;
            }
        }
    }
    return !analysis.blocks[blockIndex].liveOut.contains(name);
}

std::size_t eliminateUnreachableBlocksUnchecked(Module& module) {
    std::size_t removed = 0;
    for (Function& function : module.functions) {
        if (function.blocks.empty()) continue;
        std::unordered_map<std::string, std::size_t> blockIndices;
        for (std::size_t index = 0; index < function.blocks.size(); ++index) {
            blockIndices.emplace(function.blocks[index].label, index);
        }
        std::unordered_set<std::size_t> reachable;
        std::vector<std::size_t> worklist{0};
        const auto addTarget = [&](const Value& target) {
            if (const auto found = blockIndices.find(target.name);
                found != blockIndices.end()) {
                worklist.push_back(found->second);
            }
        };
        while (!worklist.empty()) {
            const std::size_t index = worklist.back();
            worklist.pop_back();
            if (!reachable.insert(index).second) continue;
            const BasicBlock& block = function.blocks[index];
            const Instruction* last = block.lastInstruction();
            if (last && last->opcode() == Opcode::Branch &&
                last->operands.size() == 1) {
                addTarget(last->operands.front());
            } else if (last && last->opcode() == Opcode::ConditionalBranch &&
                       last->operands.size() == 3) {
                addTarget(last->operands[1]);
                addTarget(last->operands[2]);
            } else if (last && last->opcode() == Opcode::Switch &&
                       last->operands.size() >= 2 &&
                       last->operands.size() % 2 == 0) {
                for (std::size_t targetIndex = 2;
                     targetIndex < last->operands.size();
                     targetIndex += 2) {
                    addTarget(last->operands[targetIndex]);
                }
                addTarget(last->operands.back());
            } else if ((!last || (last->opcode() != Opcode::Ret &&
                                  last->opcode() != Opcode::Throw)) &&
                       index + 1 < function.blocks.size()) {
                worklist.push_back(index + 1);
            }
            for (const Instruction& instruction : block.instructions) {
                if (instruction.opcode() == Opcode::TryPush &&
                    !instruction.operands.empty()) {
                    addTarget(instruction.operands.front());
                }
            }
        }

        for (std::size_t index = function.blocks.size(); index-- > 0;) {
            if (reachable.contains(index)) continue;
            function.blocks.erase(
                function.blocks.begin() + static_cast<std::ptrdiff_t>(index));
            ++removed;
        }
    }
    return removed;
}

template<typename Pass>
std::size_t runVerifiedPass(Module& module, Pass&& pass) {
    verifyOrThrow(module);
    const std::size_t changes = pass();
    if (changes != 0) verifyOrThrow(module);
    return changes;
}

} // namespace

std::size_t eliminateUnreachableBlocks(Module& module) {
    return runVerifiedPass(module, [&] {
        return eliminateUnreachableBlocksUnchecked(module);
    });
}

static std::size_t propagateConstantsUnchecked(Module& module) {
    std::size_t replacements = 0;
    for (Function& function : module.functions) {
        const FunctionLiveness analysis = analyzeLiveness(function);
        for (std::size_t blockIndex = 0;
             blockIndex < function.blocks.size();
             ++blockIndex) {
            BasicBlock& block = function.blocks[blockIndex];
            std::unordered_map<std::string, Value> constants;
            for (std::size_t instructionIndex = 0;
                 instructionIndex < block.instructions.size();
                 ++instructionIndex) {
                Instruction& instruction =
                    block.instructions[instructionIndex];
                rewriteUses(
                    instruction,
                    analysis.blocks[blockIndex].instructions[instructionIndex],
                    constants,
                    replacements);
                if (instruction.hasResult()) {
                    constants.erase(instruction.result);
                }
                if (instruction.opcode() == Opcode::Move &&
                    instruction.operands.size() == 1 &&
                    instruction.hasResult() &&
                    instruction.resultType.kind != TypeKind::Unknown) {
                    const Value& value = instruction.operands.front();
                    if (value.kind == Value::Kind::Number ||
                        value.kind == Value::Kind::Boolean ||
                        value.kind == Value::Kind::Null) {
                        Value constant = value;
                        if (constant.type.kind == TypeKind::Unknown) {
                            constant.type = instruction.resultType;
                        }
                        constants.insert_or_assign(
                            instruction.result, std::move(constant));
                    }
                }
            }
        }
    }
    return replacements;
}

std::size_t propagateConstants(Module& module) {
    return runVerifiedPass(module, [&] {
        return propagateConstantsUnchecked(module);
    });
}

static std::size_t foldConstantsUnchecked(Module& module) {
    std::size_t folded = 0;
    for (Function& function : module.functions) {
        const TypeFacts types = collectTypeFacts(function);
        for (BasicBlock& block : function.blocks) {
            for (Instruction& instruction : block.instructions) {
                if (foldInstruction(instruction, types)) ++folded;
                if (instruction.opcode() == Opcode::ConditionalBranch &&
                    instruction.operands.size() == 3) {
                    bool condition = false;
                    if (isBoolean(instruction.operands[0], condition)) {
                        Value target =
                            instruction.operands[condition ? 1 : 2];
                        instruction.setOpcode(Opcode::Branch);
                        instruction.operands.assign(1, std::move(target));
                        ++folded;
                    }
                }
            }
        }
    }
    return folded;
}

std::size_t foldConstants(Module& module) {
    return runVerifiedPass(module, [&] {
        return foldConstantsUnchecked(module);
    });
}

static std::size_t simplifyAlgebraicUnchecked(Module& module) {
    std::size_t simplified = 0;
    for (Function& function : module.functions) {
        const TypeFacts types = collectTypeFacts(function);
        for (BasicBlock& block : function.blocks) {
            for (Instruction& instruction : block.instructions) {
                if (instruction.opcode() == Opcode::Pos &&
                    instruction.operands.size() == 1 &&
                    instruction.resultType.kind == TypeKind::Number &&
                    valueType(instruction.operands.front(), types) ==
                        TypeKind::Number) {
                    replaceWithMove(instruction, instruction.operands.front());
                    ++simplified;
                }
            }
        }
    }
    return simplified;
}

std::size_t simplifyAlgebraic(Module& module) {
    return runVerifiedPass(module, [&] {
        return simplifyAlgebraicUnchecked(module);
    });
}

static std::size_t eliminateCommonSubexpressionsUnchecked(Module& module) {
    std::size_t eliminated = 0;
    for (Function& function : module.functions) {
        const FunctionLiveness analysis = analyzeLiveness(function);
        const TypeFacts types = collectTypeFacts(function);
        for (std::size_t blockIndex = 0;
             blockIndex < function.blocks.size();
             ++blockIndex) {
            BasicBlock& block = function.blocks[blockIndex];
            using ExpressionKey = std::tuple<
                Opcode,
                Value::Kind,
                std::string,
                Value::Kind,
                std::string>;
            std::map<ExpressionKey, std::string> expressions;
            std::unordered_map<std::string, Value> aliases;
            for (std::size_t instructionIndex = 0;
                 instructionIndex < block.instructions.size();
                 ++instructionIndex) {
                Instruction& instruction =
                    block.instructions[instructionIndex];
                std::size_t ignored = 0;
                rewriteUses(
                    instruction,
                    analysis.blocks[blockIndex].instructions[instructionIndex],
                    aliases,
                    ignored);
                if (instruction.opcode() == Opcode::Call ||
                    instruction.opcode() == Opcode::CallIndirect ||
                    instruction.opcode() == Opcode::Store ||
                    instruction.opcode() == Opcode::StoreIndirect ||
                    isCompoundAssignmentOpcode(instruction.opcode()) ||
                    instruction.opcode() == Opcode::ScopePop ||
                    instruction.opcode() == Opcode::Throw ||
                    instruction.opcode() == Opcode::IndexStore ||
                    instruction.opcode() == Opcode::MemberStore) {
                    expressions.clear();
                }
                if (analysis.blocks[blockIndex]
                        .instructions[instructionIndex].mayCall) {
                    expressions.clear();
                }
                if (!isPureNumericExpression(instruction, types) ||
                    !hasOnlyLocalUses(
                        analysis, instruction.result, blockIndex)) {
                    continue;
                }
                const auto pureOperand = [&](const Value& operand) {
                    return valueType(operand, types) == TypeKind::Number &&
                        (operand.kind == Value::Kind::Number ||
                         isReference(operand));
                };
                if (!pureOperand(instruction.operands[0]) ||
                    !pureOperand(instruction.operands[1])) {
                    continue;
                }
                const ExpressionKey key{
                    instruction.opcode(),
                    instruction.operands[0].kind,
                    instruction.operands[0].name,
                    instruction.operands[1].kind,
                    instruction.operands[1].name};
                if (const auto found = expressions.find(key);
                    found != expressions.end()) {
                    Value alias{found->second, Value::Kind::Unknown};
                    alias.type = instruction.resultType;
                    aliases.insert_or_assign(
                        instruction.result, std::move(alias));
                    instruction.markRemoved();
                    ++eliminated;
                } else {
                    expressions.emplace(key, instruction.result);
                }
            }
            block.instructions.erase(
                std::remove_if(
                    block.instructions.begin(),
                    block.instructions.end(),
                    [](const Instruction& instruction) {
                        return instruction.isEmpty();
                    }),
                block.instructions.end());
        }
    }
    return eliminated;
}

std::size_t eliminateCommonSubexpressions(Module& module) {
    return runVerifiedPass(module, [&] {
        return eliminateCommonSubexpressionsUnchecked(module);
    });
}

static std::size_t eliminateDeadCodeUnchecked(Module& module) {
    std::size_t removed = 0;
    for (Function& function : module.functions) {
        const FunctionLiveness analysis = analyzeLiveness(function);
        const TypeFacts types = collectTypeFacts(function);
        std::unordered_map<std::string, std::size_t> uses;
        for (const BasicBlockLiveness& block : analysis.blocks) {
            for (const InstructionLiveness& instruction : block.instructions) {
                for (const std::string& name : instruction.uses) {
                    ++uses[name];
                }
            }
        }
        for (std::size_t index = 0; index < function.blocks.size(); ++index) {
            BasicBlock& block = function.blocks[index];
            for (const Instruction& instruction : block.instructions) {
                if (instruction.hasResult() &&
                    isSafeToDiscard(instruction, types) &&
                    uses[instruction.result] == 0) {
                    ++removed;
                }
            }
            block.instructions.erase(
                std::remove_if(
                    block.instructions.begin(),
                    block.instructions.end(),
                    [&](const Instruction& instruction) {
                        return instruction.hasResult() &&
                            isSafeToDiscard(instruction, types) &&
                            uses[instruction.result] == 0;
                    }),
                block.instructions.end());
        }
    }
    return removed;
}

std::size_t eliminateDeadCode(Module& module) {
    return runVerifiedPass(module, [&] {
        return eliminateDeadCodeUnchecked(module);
    });
}

static std::size_t simplifyControlFlowUnchecked(Module& module) {
    std::size_t simplified = 0;
    for (Function& function : module.functions) {
        for (BasicBlock& block : function.blocks) {
            Instruction* last = block.lastInstruction();
            if (last && last->opcode() == Opcode::ConditionalBranch &&
                last->operands.size() == 3 &&
                last->operands[1].name == last->operands[2].name) {
                Value target = last->operands[1];
                last->setOpcode(Opcode::Branch);
                last->operands.assign(1, std::move(target));
                ++simplified;
            }
        }
    }
    return simplified;
}

std::size_t simplifyControlFlow(Module& module) {
    return runVerifiedPass(module, [&] {
        return simplifyControlFlowUnchecked(module);
    });
}

static bool inlineCandidate(const Function& function) {
    if (function.external || function.blocks.size() != 1 ||
        function.parameters.size() > 4 ||
        function.blocks.front().instructions.size() > 16) {
        return false;
    }
    const Instruction* last =
        function.blocks.front().lastInstruction();
    if (!last || last->opcode() != Opcode::Ret) return false;
    for (const Instruction& instruction : function.blocks.front().instructions) {
        if (instruction.hasResult() &&
            instruction.result.starts_with('%')) {
            return false;
        }
        const Opcode opcode = instruction.opcode();
        if (opcode == Opcode::Call || opcode == Opcode::CallIndirect ||
            opcode == Opcode::DeferPush ||
            opcode == Opcode::Throw || opcode == Opcode::TryPush ||
            opcode == Opcode::TryPop || opcode == Opcode::Alloc ||
            opcode == Opcode::Store || opcode == Opcode::StoreIndirect ||
            opcode == Opcode::ScopePush ||
            opcode == Opcode::ScopePop || opcode == Opcode::Branch ||
            opcode == Opcode::ConditionalBranch || opcode == Opcode::Switch ||
            opcode == Opcode::Array || opcode == Opcode::Index ||
            opcode == Opcode::IndexStore || opcode == Opcode::Member ||
            opcode == Opcode::MemberStore || opcode == Opcode::StructNew ||
            opcode == Opcode::Is) {
            if (&instruction != last) return false;
        }
    }
    return true;
}

static std::size_t inlineSmallFunctionsUnchecked(Module& module) {
    std::size_t inlined = 0;
    for (Function& caller : module.functions) {
        for (BasicBlock& block : caller.blocks) {
            std::vector<Instruction> replacement;
            replacement.reserve(block.instructions.size());
            bool changedBlock = false;
            for (const Instruction& instruction : block.instructions) {
                if (instruction.opcode() != Opcode::Call ||
                    instruction.operands.empty() ||
                    instruction.operands[0].name == caller.name) {
                    replacement.push_back(instruction);
                    continue;
                }
                const Function* callee =
                    module.findFunction(instruction.operands[0].name);
                if (!callee || !inlineCandidate(*callee) ||
                    callee->parameters.size() + 1 !=
                        instruction.operands.size()) {
                    replacement.push_back(instruction);
                    continue;
                }

                std::unordered_map<std::string, Value> substitutions;
                for (std::size_t index = 0;
                     index < callee->parameters.size();
                     ++index) {
                    substitutions.insert_or_assign(
                        callee->parameters[index].name,
                        instruction.operands[index + 1]);
                }
                for (const Instruction& source :
                     callee->blocks.front().instructions) {
                    if (source.opcode() == Opcode::Ret) {
                        if (!instruction.result.empty() &&
                            !source.operands.empty()) {
                            Value returned = source.operands.front();
                            const auto substitution =
                                substitutions.find(returned.name);
                            if (substitution != substitutions.end()) {
                                returned = substitution->second;
                            }
                            Instruction mov(
                                Opcode::Move,
                                instruction.result,
                                {std::move(returned)});
                            mov.resultType = instruction.resultType;
                            replacement.push_back(std::move(mov));
                        }
                        continue;
                    }
                    Instruction cloned = source;
                    for (Value& operand : cloned.operands) {
                        const auto substitution =
                            substitutions.find(operand.name);
                        if (substitution != substitutions.end()) {
                            operand = substitution->second;
                        }
                    }
                    replacement.push_back(std::move(cloned));
                }
                ++inlined;
                changedBlock = true;
            }
            if (changedBlock) block.instructions = std::move(replacement);
        }
    }
    return inlined;
}

std::size_t inlineSmallFunctions(Module& module) {
    return runVerifiedPass(module, [&] {
        return inlineSmallFunctionsUnchecked(module);
    });
}

OptimizationStatistics optimizeModule(Module& module) {
    verifyOrThrow(module);
    OptimizationStatistics statistics;
    const auto runPass = [&module](auto&& pass) {
        const std::size_t changes = pass();
        if (changes != 0) verifyOrThrow(module);
        return changes;
    };
    statistics.removedBlocks += runPass([&] {
        return eliminateUnreachableBlocksUnchecked(module);
    });
    statistics.propagatedConstants += runPass([&] {
        return propagateConstantsUnchecked(module);
    });
    statistics.foldedInstructions += runPass([&] {
        return foldConstantsUnchecked(module);
    });
    statistics.propagatedConstants += runPass([&] {
        return propagateConstantsUnchecked(module);
    });
    statistics.foldedInstructions += runPass([&] {
        return foldConstantsUnchecked(module);
    });
    statistics.propagatedConstants += runPass([&] {
        return propagateConstantsUnchecked(module);
    });
    statistics.simplifiedInstructions += runPass([&] {
        return simplifyAlgebraicUnchecked(module);
    });
    statistics.propagatedConstants += runPass([&] {
        return propagateConstantsUnchecked(module);
    });
    statistics.simplifiedInstructions += runPass([&] {
        return inlineSmallFunctionsUnchecked(module);
    });
    statistics.commonSubexpressions += runPass([&] {
        return eliminateCommonSubexpressionsUnchecked(module);
    });
    statistics.removedInstructions += runPass([&] {
        return eliminateDeadCodeUnchecked(module);
    });
    statistics.simplifiedInstructions += runPass([&] {
        return simplifyControlFlowUnchecked(module);
    });
    statistics.removedBlocks += runPass([&] {
        return eliminateUnreachableBlocksUnchecked(module);
    });
    statistics.removedInstructions += runPass([&] {
        return eliminateDeadCodeUnchecked(module);
    });
    verifyOrThrow(module);
    return statistics;
}

} // namespace zplus::ir
