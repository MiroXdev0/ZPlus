#include "ir/IRAnalysis.hpp"
#include "ir/IROptimizer.hpp"
#include "ir/IRVerifier.hpp"

#include <algorithm>
#include <iostream>
#include <string>

namespace {

using zplus::ir::Function;
using zplus::ir::Instruction;
using zplus::ir::Module;
using zplus::ir::Opcode;
using zplus::ir::Value;
using zplus::semantic::Type;

Value number(const std::string& value) {
    Value result{value, Value::Kind::Number};
    result.type = Type::number();
    return result;
}

Value integerLiteral(const std::string& value, const Type& type) {
    Value result{value, Value::Kind::Number};
    result.type = type;
    return result;
}

Value variable(const std::string& name, const Type& type) {
    Value result{name, Value::Kind::Identifier};
    result.type = type;
    return result;
}

Instruction resultInstruction(
    zplus::ir::Opcode opcode,
    std::string result,
    std::vector<Value> operands,
    Type type
) {
    Instruction instruction{
        std::move(opcode), std::move(result), std::move(operands)};
    instruction.resultType = std::move(type);
    return instruction;
}

bool constantPropagationAndFolding() {
    Module module;
    Function& function = module.createFunction("main");
    function.returnType = Type::number();
    auto& entry = function.createBlock("entry");
    entry.emit(resultInstruction(
        Opcode::Add, "%first", {number("2"), number("3")}, Type::number()));
    entry.emit(resultInstruction(
        Opcode::Mul, "%answer", {Value{"%first"}, number("4")}, Type::number()));
    entry.emit(Instruction{Opcode::Ret, {}, {Value{"%answer"}}});

    const auto statistics = zplus::ir::optimizeModule(module);
    const Instruction* result = module.functions.front().blocks.front()
                                    .lastInstruction();
    return statistics.foldedInstructions >= 2 &&
        result && result->opcode() == Opcode::Ret &&
        result->operands.size() == 1 &&
        result->operands.front().kind == Value::Kind::Number &&
        result->operands.front().numericValue == 20.0 &&
        zplus::ir::verifyModule(module).empty();
}

bool fixedWidthArithmeticFoldsWithWrapping() {
    Module module;
    Function& function = module.createFunction("main");
    function.returnType = Type::u8();
    auto& entry = function.createBlock("entry");
    entry.emit(resultInstruction(
        Opcode::Add,
        "%wrapped",
        {integerLiteral("250", Type::u8()),
         integerLiteral("10", Type::u8())},
        Type::u8()));
    entry.emit(Instruction{Opcode::Ret, {}, {Value{"%wrapped"}}});

    const auto statistics = zplus::ir::optimizeModule(module);
    const Instruction* result = module.functions.front().blocks.front()
                                    .lastInstruction();
    return statistics.foldedInstructions >= 1 &&
        result && result->opcode() == Opcode::Ret &&
        result->operands.size() == 1 &&
        result->operands.front().name == "4" &&
        result->operands.front().type.kind == Type::u8().kind &&
        zplus::ir::verifyModule(module).empty();
}

bool cseUsesAreRewrittenLocally() {
    Module module;
    Function& function = module.createFunction("twice");
    function.parameters.emplace_back("value", Type::number());
    function.requiredParameterCount = 1;
    function.returnType = Type::number();
    auto& entry = function.createBlock("entry");
    const Value value = variable("value", Type::number());
    entry.emit(resultInstruction(
        Opcode::Add, "%first", {value, number("2")}, Type::number()));
    entry.emit(resultInstruction(
        Opcode::Add, "%second", {value, number("2")}, Type::number()));
    entry.emit(Instruction{Opcode::Ret, {}, {Value{"%second"}}});

    if (zplus::ir::eliminateCommonSubexpressions(module) != 1) return false;
    const auto& instructions = module.functions.front().blocks.front().instructions;
    return instructions.size() == 2 &&
        instructions.back().operands.front().name == "%first" &&
        zplus::ir::verifyModule(module).empty();
}

bool throwingAndEffectfulInstructionsRemain() {
    Module module;
    Function& function = module.createFunction("main");
    auto& entry = function.createBlock("entry");
    entry.emit(resultInstruction(
        Opcode::Div, "%possibly_trapping", {number("1"), number("0")},
        Type::number()));
    entry.emit(Instruction{Opcode::Ret});

    if (zplus::ir::eliminateDeadCode(module) != 0) return false;
    return entry.instructions.size() == 2 &&
        entry.instructions.front().opcode() == Opcode::Div &&
        zplus::ir::verifyModule(module).empty();
}

bool unreachableBlocksAreRemovedAfterConstantBranches() {
    Module module;
    Function& function = module.createFunction("choose");
    function.returnType = Type::number();
    auto& entry = function.createBlock("entry");
    auto& selected = function.createBlock("selected");
    auto& rejected = function.createBlock("rejected");
    Value condition{"true", Value::Kind::Boolean};
    condition.type = Type::boolean();
    entry.emit(Instruction{
        Opcode::ConditionalBranch, {},
        {condition, Value{"selected"}, Value{"rejected"}}});
    selected.emit(Instruction{Opcode::Ret, {}, {number("7")}});
    rejected.emit(Instruction{Opcode::Ret, {}, {number("9")}});

    if (zplus::ir::foldConstants(module) != 1) return false;
    if (zplus::ir::eliminateUnreachableBlocks(module) != 1) return false;
    return module.functions.front().blocks.size() == 2 &&
        module.functions.front().blocks.front().lastInstruction()->opcode() == Opcode::Branch &&
        zplus::ir::verifyModule(module).empty();
}

bool controlFlowSimplificationPreservesExplicitFallthroughEdges() {
    Module module;
    Function& function = module.createFunction("main");
    function.parameters.emplace_back("condition", Type::boolean());
    function.requiredParameterCount = 1;
    function.returnType = Type::voidType();
    auto& entry = function.createBlock("entry");
    auto& next = function.createBlock("next");
    entry.emit(Instruction{
        Opcode::ConditionalBranch, {},
        {variable("condition", Type::boolean()),
         Value{"next"}, Value{"next"}}});
    next.emit(Instruction{Opcode::Ret});

    if (zplus::ir::simplifyControlFlow(module) != 1) return false;
    const Instruction* branch = entry.lastInstruction();
    if (!branch || branch->opcode() != Opcode::Branch ||
        branch->operands.size() != 1 ||
        branch->operands.front().name != "next") {
        return false;
    }

    Module explicitBranchModule;
    Function& explicitBranchFunction =
        explicitBranchModule.createFunction("main");
    explicitBranchFunction.returnType = Type::voidType();
    auto& explicitEntry = explicitBranchFunction.createBlock("entry");
    auto& explicitNext = explicitBranchFunction.createBlock("next");
    explicitEntry.emit(Instruction{Opcode::Branch, {}, {Value{"next"}}});
    explicitNext.emit(Instruction{Opcode::Ret});
    const auto explicitChanges =
        zplus::ir::simplifyControlFlow(explicitBranchModule);
    return explicitChanges == 0 &&
        explicitEntry.lastInstruction()->opcode() == Opcode::Branch &&
        zplus::ir::verifyModule(module).empty() &&
        zplus::ir::verifyModule(explicitBranchModule).empty();
}

bool loopAndExceptionLiveness() {
    Module module;
    Function& target = module.createFunction("may_throw");
    target.blocks.emplace_back("entry");
    target.blocks.front().emit(Instruction{Opcode::Ret});

    Function& function = module.createFunction("loop");
    function.returnType = Type::number();
    auto& entry = function.createBlock("entry");
    auto& condition = function.createBlock("condition");
    auto& body = function.createBlock("body");
    auto& exit = function.createBlock("exit");
    auto& handler = function.createBlock("handler");
    const Value counter = variable("counter", Type::number());
    entry.emit(Instruction{Opcode::Alloc, {}, {counter}});
    entry.emit(Instruction{Opcode::Store, {}, {counter, number("0")}});
    entry.emit(Instruction{
        Opcode::TryPush, {}, {Value{"handler"}, Value{"error"}}});
    entry.emit(Instruction{Opcode::Branch, {}, {Value{"condition"}}});

    condition.emit(resultInstruction(
        Opcode::Load, "%current", {counter}, Type::number()));
    Value conditionValue = variable("%continue", Type::boolean());
    condition.emit(resultInstruction(
        Opcode::CmpLt, "%continue", {Value{"%current"}, number("4")},
        Type::boolean()));
    condition.emit(Instruction{
        Opcode::ConditionalBranch, {},
        {conditionValue, Value{"body"}, Value{"exit"}}});

    body.emit(resultInstruction(
        Opcode::Add, "%next", {Value{"%current"}, number("1")}, Type::number()));
    body.emit(Instruction{
        Opcode::Store, {}, {counter, Value{"%next"}}});
    body.emit(Instruction{Opcode::Call, {}, {Value{"may_throw"}}});
    body.emit(Instruction{Opcode::Branch, {}, {Value{"condition"}}});

    exit.emit(resultInstruction(
        Opcode::Load, "%answer", {counter}, Type::number()));
    exit.emit(Instruction{Opcode::TryPop, {}, {Value{"handler"}}});
    exit.emit(Instruction{Opcode::Ret, {}, {Value{"%answer"}}});

    handler.emit(resultInstruction(
        Opcode::Load, "%caught_counter", {counter}, Type::number()));
    handler.emit(Instruction{Opcode::Ret, {}, {Value{"%caught_counter"}}});

    if (!zplus::ir::verifyModule(module).empty()) return false;
    const auto analysis = zplus::ir::analyzeLiveness(function);
    if (analysis.blocks.size() != 5 ||
        !analysis.blocks[1].liveIn.contains("counter") ||
        !analysis.blocks[2].liveOut.contains("counter")) {
        return false;
    }
    const auto call = std::find_if(
        analysis.blocks[2].instructions.begin(),
        analysis.blocks[2].instructions.end(),
        [](const auto& instruction) { return instruction.mayCall; });
    return call != analysis.blocks[2].instructions.end() &&
        call->liveBefore.contains("counter") &&
        call->uses.contains("may_throw") == false;
}

bool smallFunctionInlining() {
    Module module;
    Function& callee = module.createFunction("addTwo");
    callee.parameters.emplace_back("value", Type::number());
    callee.requiredParameterCount = 1;
    callee.returnType = Type::number();
    auto& calleeEntry = callee.createBlock("entry");
    calleeEntry.emit(resultInstruction(
        Opcode::Add, "answer", {variable("value", Type::number()), number("2")},
        Type::number()));
    calleeEntry.emit(Instruction{
        Opcode::Ret, {}, {Value{"answer"}}});

    Function& caller = module.createFunction("main");
    caller.returnType = Type::number();
    auto& callerEntry = caller.createBlock("entry");
    Instruction call{Opcode::Call, "answer", {Value{"addTwo"}, number("5")}};
    call.resultType = Type::number();
    callerEntry.emit(std::move(call));
    callerEntry.emit(Instruction{
        Opcode::Ret, {}, {Value{"answer"}}});

    if (zplus::ir::inlineSmallFunctions(module) != 1) return false;
    for (const Instruction& instruction : callerEntry.instructions) {
        if (instruction.opcode() == Opcode::Call) return false;
    }
    return zplus::ir::verifyModule(module).empty();
}

bool fixedWidthIntegerComparisonsFoldBySignedness() {
    Module module;
    Function& function = module.createFunction("main");
    function.returnType = Type::voidType();
    auto& entry = function.createBlock("entry");

    entry.emit(resultInstruction(
        Opcode::CmpNe,
        "%u_ne",
        {integerLiteral("0", Type::u64()),
         integerLiteral("7", Type::u64())},
        Type::boolean()));
    entry.emit(resultInstruction(
        Opcode::CmpLt,
        "%i_lt",
        {integerLiteral("-3", Type::i64()),
         integerLiteral("-2", Type::i64())},
        Type::boolean()));
    entry.emit(resultInstruction(
        Opcode::CmpGt,
        "%u_gt",
        {integerLiteral("4294967295", Type::u32()),
         integerLiteral("4294967294", Type::u32())},
        Type::boolean()));
    entry.emit(resultInstruction(
        Opcode::CmpLe,
        "%i_le",
        {integerLiteral("-32768", Type::i16()),
         integerLiteral("-32768", Type::i16())},
        Type::boolean()));
    entry.emit(resultInstruction(
        Opcode::CmpEq,
        "%u8_eq",
        {integerLiteral("255", Type::u8()),
         integerLiteral("255", Type::u8())},
        Type::boolean()));
    entry.emit(Instruction{Opcode::Ret});

    const auto statistics = zplus::ir::optimizeModule(module);
    if (statistics.foldedInstructions != 5) return false;

    for (const Instruction& instruction : entry.instructions) {
        if (instruction.opcode() == Opcode::CmpNe ||
            instruction.opcode() == Opcode::CmpLt ||
            instruction.opcode() == Opcode::CmpGt ||
            instruction.opcode() == Opcode::CmpLe ||
            instruction.opcode() == Opcode::CmpEq) {
            return false;
        }
    }
    return zplus::ir::verifyModule(module).empty();
}

} // namespace

int main() {
    if (!constantPropagationAndFolding()) {
        std::cerr << "constant propagation and folding failed\n";
        return 1;
    }
    if (!fixedWidthArithmeticFoldsWithWrapping()) {
        std::cerr << "fixed-width integer wrapping fold failed\n";
        return 1;
    }
    if (!cseUsesAreRewrittenLocally()) {
        std::cerr << "local common-subexpression elimination failed\n";
        return 1;
    }
    if (!throwingAndEffectfulInstructionsRemain()) {
        std::cerr << "dead-code elimination removed a potentially throwing operation\n";
        return 1;
    }
    if (!unreachableBlocksAreRemovedAfterConstantBranches()) {
        std::cerr << "constant control-flow simplification failed\n";
        return 1;
    }
    if (!controlFlowSimplificationPreservesExplicitFallthroughEdges()) {
        std::cerr << "control-flow simplification removed an explicit edge\n";
        return 1;
    }
    if (!loopAndExceptionLiveness()) {
        std::cerr << "loop or exception liveness analysis failed\n";
        return 1;
    }
    if (!smallFunctionInlining()) {
        std::cerr << "small-function inlining failed\n";
        return 1;
    }
    if (!fixedWidthIntegerComparisonsFoldBySignedness()) {
        std::cerr << "fixed-width integer comparison folding failed\n";
        return 1;
    }
    return 0;
}
