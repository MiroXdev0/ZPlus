#include "IRVerifier.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace zplus::ir {
namespace {

using zplus::semantic::Type;

void report(
    std::vector<zplus::Diagnostic>& diagnostics,
    const zplus::ast::Location& location,
    std::string message
) {
    diagnostics.emplace_back(
        std::move(message),
        location.sourceFile,
        static_cast<std::size_t>(location.line),
        static_cast<std::size_t>(location.column),
        "E4001",
        zplus::DiagnosticCategory::IR
    );
}

bool isTerminator(const Instruction& instruction) {
    return isTerminatorOpcode(instruction.opcode());
}

std::string opcodeText(const Instruction& instruction) {
    const std::string_view name = instruction.opcodeName();
    return name.empty() ? "<invalid>" : std::string(name);
}

const Type& operandType(const Value& value) {
    return value.type;
}

bool hasKnownType(const Type& type) {
    return type.kind != zplus::semantic::TypeKind::Unknown;
}

bool isNativeAggregateAddressStore(
    const Module& module,
    const Type& destination,
    const Type& source
) {
    if (destination.kind != zplus::semantic::TypeKind::Custom ||
        source.kind != zplus::semantic::TypeKind::Pointer ||
        !source.elementType ||
        !zplus::semantic::typesEqual(destination, *source.elementType)) {
        return false;
    }
    const StructType* structure = module.findStructType(destination.name);
    return structure && structure->nativeLayout;
}

bool isNativeAggregateAddress(
    const Module& module,
    const Type& expected,
    const Type& actual
) {
    if (expected.kind != zplus::semantic::TypeKind::Custom ||
        actual.kind != zplus::semantic::TypeKind::Pointer ||
        !actual.elementType ||
        !zplus::semantic::typesEqual(expected, *actual.elementType)) {
        return false;
    }
    const StructType* structure = module.findStructType(expected.name);
    return structure && structure->nativeLayout;
}

void requireType(
    const Value& value,
    zplus::semantic::TypeKind expected,
    const Instruction& instruction,
    std::vector<zplus::Diagnostic>& diagnostics,
    const std::string& role
) {
    if (hasKnownType(value.type) && value.type.kind != expected) {
        report(diagnostics, instruction.location,
               role + " in '" + opcodeText(instruction) + "' has type '" +
                   zplus::semantic::typeName(value.type) + "'");
    }
}

void verifyShape(
    const Function& function,
    const Instruction& instruction,
    std::vector<zplus::Diagnostic>& diagnostics
) {
    const Opcode opcode = instruction.opcode();
    const std::string name = opcodeText(instruction);
    if (!isValidOpcode(opcode)) {
        report(diagnostics, instruction.location,
               "unknown IR opcode '" + name + "'");
        return;
    }

    const std::size_t count = instruction.operands.size();
    const auto exact = [&](std::size_t expected) {
        if (count != expected) {
            report(diagnostics, instruction.location,
                   "IR opcode '" + name + "' expects " +
                       std::to_string(expected) + " operands");
        }
    };
    const auto atLeast = [&](std::size_t minimum) {
        if (count < minimum) {
            report(diagnostics, instruction.location,
                   "IR opcode '" + name + "' expects at least " +
                       std::to_string(minimum) + " operands");
        }
    };

    if (opcode == Opcode::Alloc || opcode == Opcode::Freeze ||
        opcode == Opcode::Param || opcode == Opcode::Move ||
        opcode == Opcode::FunctionRef ||
        opcode == Opcode::Load || opcode == Opcode::Branch ||
        opcode == Opcode::PointerCast || opcode == Opcode::TryPop ||
        opcode == Opcode::Neg ||
        opcode == Opcode::Pos || opcode == Opcode::Not ||
        opcode == Opcode::BitNot || opcode == Opcode::Dec ||
        opcode == Opcode::PreInc || opcode == Opcode::PostInc ||
        opcode == Opcode::PreDec || opcode == Opcode::PostDec) {
        exact(1);
    } else if (opcode == Opcode::Index || opcode == Opcode::Member ||
               opcode == Opcode::MemberPointer || opcode == Opcode::Is) {
        exact(2);
    } else if (opcode == Opcode::Store || opcode == Opcode::StoreIndirect ||
               isCompoundAssignmentOpcode(opcode) ||
               opcode == Opcode::Add || opcode == Opcode::Sub ||
               opcode == Opcode::Mul || opcode == Opcode::Div ||
               opcode == Opcode::Mod || isComparisonOpcode(opcode) ||
               opcode == Opcode::And || opcode == Opcode::Or ||
               opcode == Opcode::BitAnd || opcode == Opcode::BitOr ||
               opcode == Opcode::BitXor || opcode == Opcode::ShiftLeft ||
               opcode == Opcode::ShiftRight) {
        exact(2);
    } else if (opcode == Opcode::IndexStore || opcode == Opcode::MemberStore) {
        exact(3);
    } else if (opcode == Opcode::ConditionalBranch || opcode == Opcode::Select) {
        exact(3);
    } else if (opcode == Opcode::TryPush) {
        exact(2);
    } else if (opcode == Opcode::Ret) {
        if (count > 1) exact(1);
    } else if (opcode == Opcode::Throw) {
        exact(1);
    } else if (opcode == Opcode::ClosureCreate) {
        atLeast(1);
    } else if (opcode == Opcode::Call || opcode == Opcode::CallIndirect ||
               opcode == Opcode::DeferPush) {
        atLeast(1);
    } else if (opcode == Opcode::StructNew) {
        atLeast(1);
    } else if (opcode == Opcode::Switch) {
        if (count < 2 || count % 2 != 0) {
            report(diagnostics, instruction.location,
                   "switch requires a value, case/target pairs, and a default target");
        }
    } else if (opcode == Opcode::ScopePush || opcode == Opcode::ScopePop) {
        exact(0);
    }

    if (opcodeRequiresResult(opcode) && !instruction.hasResult()) {
        report(diagnostics, instruction.location,
               "IR opcode '" + name + "' requires a result");
    }
    if (!opcodeAllowsResult(opcode) && instruction.hasResult()) {
        report(diagnostics, instruction.location,
               "IR opcode '" + name + "' cannot have a result");
    }

    if (opcode == Opcode::Import) {
        report(diagnostics, instruction.location,
               "module-only IR opcode 'import' appears in function '" +
                   function.name + "'");
    }
}

void verifyInstructionTypes(
    const Module& module,
    const Instruction& instruction,
    std::vector<zplus::Diagnostic>& diagnostics
) {
    const auto requireResult = [&](zplus::semantic::TypeKind expected) {
        if (hasKnownType(instruction.resultType) &&
            instruction.resultType.kind != expected) {
            report(diagnostics, instruction.location,
                   "result of IR opcode '" + opcodeText(instruction) +
                       "' has incompatible type '" +
                       zplus::semantic::typeName(instruction.resultType) + "'");
        }
    };
    const auto requireNumberOperands = [&](std::size_t count) {
        for (std::size_t index = 0;
             index < count && index < instruction.operands.size();
             ++index) {
            const auto kind = instruction.operands[index].type.kind;
            if (kind != zplus::semantic::TypeKind::Number &&
                !zplus::semantic::isIntegerType(kind) &&
                kind != zplus::semantic::TypeKind::Unknown) {
                report(diagnostics, instruction.location,
                       "operand of IR opcode '" + opcodeText(instruction) +
                           "' must be numeric (got '" +
                           zplus::semantic::typeName(instruction.operands[index].type) + "')");
            }
        }
    };
    const auto requireNumericOperand = [&](std::size_t index) {
        if (index >= instruction.operands.size()) return;
        const auto kind = instruction.operands[index].type.kind;
        if (kind != zplus::semantic::TypeKind::Number &&
            !zplus::semantic::isIntegerType(kind) &&
            kind != zplus::semantic::TypeKind::Unknown) {
            report(diagnostics, instruction.location,
                   "operand of IR opcode '" + opcodeText(instruction) +
                       "' must be numeric");
        }
    };
    const auto requireNumericResult = [&]() {
        const auto kind = instruction.resultType.kind;
        if (hasKnownType(instruction.resultType) &&
            kind != zplus::semantic::TypeKind::Number &&
            !zplus::semantic::isIntegerType(kind)) {
            report(diagnostics, instruction.location,
                   "result of IR opcode '" + opcodeText(instruction) +
                       "' must have a numeric type (got '" +
                       zplus::semantic::typeName(instruction.resultType) + "')");
        }
    };

    if (instruction.opcode() == Opcode::Add) {
        const bool strings =
            instruction.operands.size() >= 2 &&
            instruction.operands[0].type.kind == zplus::semantic::TypeKind::String &&
            instruction.operands[1].type.kind == zplus::semantic::TypeKind::String;
        const bool pointerArithmetic =
            instruction.operands.size() >= 2 &&
            instruction.resultType.kind ==
                zplus::semantic::TypeKind::Pointer &&
            ((instruction.operands[0].type.kind ==
                  zplus::semantic::TypeKind::Pointer &&
              zplus::semantic::isIntegerType(
                  instruction.operands[1].type.kind)) ||
             (instruction.operands[1].type.kind ==
                  zplus::semantic::TypeKind::Pointer &&
              zplus::semantic::isIntegerType(
                  instruction.operands[0].type.kind)));
        if (strings) requireResult(zplus::semantic::TypeKind::String);
        else if (!pointerArithmetic) {
            requireNumericResult();
            requireNumberOperands(2);
        }
    } else if (instruction.opcode() == Opcode::ConvertInt) {
        requireNumericResult();
        requireNumericOperand(0);
    } else if (instruction.opcode() == Opcode::Sub) {
        const bool pointerArithmetic =
            instruction.operands.size() >= 2 &&
            instruction.operands[0].type.kind ==
                zplus::semantic::TypeKind::Pointer &&
            (zplus::semantic::isIntegerType(
                 instruction.operands[1].type.kind) ||
             instruction.operands[1].type.kind ==
                 zplus::semantic::TypeKind::Pointer);
        if (!pointerArithmetic) {
            requireNumericResult();
            requireNumberOperands(2);
        }
    } else if (instruction.opcode() == Opcode::Mul ||
               instruction.opcode() == Opcode::Div ||
               instruction.opcode() == Opcode::Mod ||
               instruction.opcode() == Opcode::BitAnd ||
               instruction.opcode() == Opcode::BitOr ||
               instruction.opcode() == Opcode::BitXor ||
               instruction.opcode() == Opcode::ShiftLeft ||
               instruction.opcode() == Opcode::ShiftRight) {
        requireNumericResult();
        requireNumberOperands(2);
    } else if (isComparisonOpcode(instruction.opcode()) ||
               instruction.opcode() == Opcode::Is) {
        requireResult(zplus::semantic::TypeKind::Boolean);
    } else if (instruction.opcode() == Opcode::And || instruction.opcode() == Opcode::Or) {
        requireResult(zplus::semantic::TypeKind::Boolean);
        for (std::size_t index = 0;
             index < 2 && index < instruction.operands.size();
             ++index) {
            requireType(instruction.operands[index],
                        zplus::semantic::TypeKind::Boolean,
                        instruction, diagnostics, "logical operand");
        }
    } else if (instruction.opcode() == Opcode::Not) {
        requireResult(zplus::semantic::TypeKind::Boolean);
        if (!instruction.operands.empty()) {
            requireType(instruction.operands.front(),
                        zplus::semantic::TypeKind::Boolean,
                        instruction, diagnostics, "operand");
        }
    } else if (instruction.opcode() == Opcode::Neg || instruction.opcode() == Opcode::Pos ||
               instruction.opcode() == Opcode::BitNot || instruction.opcode() == Opcode::Dec ||
               instruction.opcode() == Opcode::PreInc ||
               instruction.opcode() == Opcode::PostInc ||
               instruction.opcode() == Opcode::PreDec ||
               instruction.opcode() == Opcode::PostDec) {
        if (instruction.opcode() != Opcode::Dec) {
            requireNumericResult();
        }
        requireNumberOperands(1);
    } else if (instruction.opcode() == Opcode::Load) {
        if (!instruction.operands.empty() &&
            instruction.operands[0].type.kind == zplus::semantic::TypeKind::Pointer &&
            instruction.operands[0].type.elementType &&
            hasKnownType(instruction.resultType) &&
            !zplus::semantic::typesEqual(
                instruction.resultType, *instruction.operands[0].type.elementType)) {
            report(diagnostics, instruction.location,
                   "pointer dereference result type does not match the pointed-to type");
        }
    } else if (instruction.opcode() == Opcode::Move) {
        if (!instruction.operands.empty() &&
            hasKnownType(instruction.resultType) &&
            hasKnownType(instruction.operands[0].type) &&
            !zplus::semantic::isAssignable(
                instruction.resultType, instruction.operands[0].type)) {
            report(diagnostics, instruction.location,
                   "result type does not match the source of IR opcode '" +
                       opcodeText(instruction) + "'");
        }
    } else if (instruction.opcode() == Opcode::PointerCast &&
               !instruction.operands.empty()) {
        const auto sourceKind = instruction.operands[0].type.kind;
        if ((instruction.resultType.kind !=
                 zplus::semantic::TypeKind::Pointer &&
             !zplus::semantic::isIntegerType(
                 instruction.resultType.kind)) ||
            (sourceKind != zplus::semantic::TypeKind::Pointer &&
             !zplus::semantic::isIntegerType(sourceKind))) {
            report(diagnostics, instruction.location,
                   "pointer_cast requires a pointer result and pointer or "
                   "integer source; source '" +
                       instruction.operands[0].name + "' has type '" +
                       zplus::semantic::typeName(
                           instruction.operands[0].type) +
                       "'");
        }
    } else if (instruction.opcode() == Opcode::Store &&
               instruction.operands.size() == 2) {
        if (hasKnownType(instruction.operands[0].type) &&
            hasKnownType(instruction.operands[1].type) &&
            !zplus::semantic::isAssignable(
                instruction.operands[0].type, instruction.operands[1].type) &&
            !isNativeAggregateAddressStore(
                module, instruction.operands[0].type,
                instruction.operands[1].type)) {
            report(diagnostics, instruction.location,
                   "stored value has an incompatible IR type");
        }
    } else if (instruction.opcode() == Opcode::StoreIndirect &&
               instruction.operands.size() == 2) {
        const Type& pointerType = instruction.operands[0].type;
        if (hasKnownType(pointerType) &&
            (pointerType.kind != zplus::semantic::TypeKind::Pointer ||
             !pointerType.elementType)) {
            report(diagnostics, instruction.location,
                   "indirect store requires a typed pointer");
        } else if (pointerType.elementType &&
                   hasKnownType(instruction.operands[1].type) &&
                   !zplus::semantic::isAssignable(
                       *pointerType.elementType,
                       instruction.operands[1].type)) {
            report(diagnostics, instruction.location,
                   "indirect store value has an incompatible IR type");
        }
    } else if (instruction.opcode() == Opcode::Array) {
        if (instruction.resultType.kind != zplus::semantic::TypeKind::Unknown &&
            instruction.resultType.kind != zplus::semantic::TypeKind::Array &&
            instruction.resultType.kind != zplus::semantic::TypeKind::Tuple) {
            report(diagnostics, instruction.location,
                   "array instruction result is not an array or tuple type");
        } else if (instruction.resultType.kind ==
                       zplus::semantic::TypeKind::Tuple &&
                   instruction.operands.size() !=
                       instruction.resultType.arguments.size()) {
            report(diagnostics, instruction.location,
                   "tuple instruction element count does not match its type");
        } else if (instruction.resultType.kind ==
                   zplus::semantic::TypeKind::Tuple) {
            for (std::size_t index = 0;
                 index < instruction.operands.size(); ++index) {
                if (hasKnownType(instruction.operands[index].type) &&
                    !zplus::semantic::isAssignable(
                        instruction.resultType.arguments[index],
                        instruction.operands[index].type)) {
                    report(diagnostics, instruction.location,
                           "tuple element operand has an incompatible IR type");
                }
            }
        } else if (instruction.resultType.elementType) {
            for (const Value& operand : instruction.operands) {
                if (hasKnownType(operand.type) &&
                    !zplus::semantic::isAssignable(
                        *instruction.resultType.elementType, operand.type)) {
                    report(diagnostics, instruction.location,
                           "array element operand has an incompatible IR type");
                }
            }
        }
    } else if (instruction.opcode() == Opcode::Index) {
        if (instruction.operands.size() == 2) {
            requireNumericOperand(1);
            const Type& arrayType = instruction.operands[0].type;
            if (hasKnownType(arrayType) &&
                arrayType.kind != zplus::semantic::TypeKind::Array &&
                arrayType.kind != zplus::semantic::TypeKind::Tuple) {
                report(diagnostics, instruction.location,
                       "index operand is not an array or tuple type");
            } else if (arrayType.kind == zplus::semantic::TypeKind::Array &&
                arrayType.elementType && hasKnownType(instruction.resultType) &&
                !zplus::semantic::isAssignable(
                    *arrayType.elementType, instruction.resultType)) {
                report(diagnostics, instruction.location,
                       "index result type does not match the array element type");
            } else if (arrayType.kind == zplus::semantic::TypeKind::Tuple &&
                       instruction.operands[1].hasNumericValue &&
                       instruction.operands[1].numericValue >= 0.0 &&
                       instruction.operands[1].numericValue <
                           static_cast<double>(arrayType.arguments.size()) &&
                       hasKnownType(instruction.resultType) &&
                       !zplus::semantic::isAssignable(
                           arrayType.arguments[static_cast<std::size_t>(
                               instruction.operands[1].numericValue)],
                           instruction.resultType)) {
                report(diagnostics, instruction.location,
                       "tuple index result type does not match the selected element");
            }
        }
    } else if (instruction.opcode() == Opcode::IndexStore &&
               instruction.operands.size() == 3) {
        requireNumericOperand(1);
        const Type& arrayType = instruction.operands[0].type;
        if (hasKnownType(arrayType) &&
            arrayType.kind != zplus::semantic::TypeKind::Array &&
            arrayType.kind != zplus::semantic::TypeKind::Tuple) {
            report(diagnostics, instruction.location,
                   "index_store operand is not an array or tuple type");
        } else if (arrayType.kind == zplus::semantic::TypeKind::Array &&
            arrayType.elementType && hasKnownType(instruction.operands[2].type) &&
            !zplus::semantic::isAssignable(
                *arrayType.elementType, instruction.operands[2].type)) {
            report(diagnostics, instruction.location,
                   "indexed value has an incompatible IR type");
        } else if (arrayType.kind == zplus::semantic::TypeKind::Tuple &&
                   instruction.operands[1].hasNumericValue &&
                   instruction.operands[1].numericValue >= 0.0 &&
                   instruction.operands[1].numericValue <
                       static_cast<double>(arrayType.arguments.size()) &&
                   hasKnownType(instruction.operands[2].type) &&
                   !zplus::semantic::isAssignable(
                       arrayType.arguments[static_cast<std::size_t>(
                           instruction.operands[1].numericValue)],
                       instruction.operands[2].type)) {
            report(diagnostics, instruction.location,
                   "tuple element assignment has an incompatible IR type");
        }
    } else if (instruction.opcode() == Opcode::StructNew &&
               !instruction.operands.empty()) {
        const StructType* structure =
            module.findStructType(instruction.operands.front().name);
        if (!structure) {
            report(diagnostics, instruction.location,
                   "struct_new references an unknown IR type '" +
                       instruction.operands.front().name + "'");
        } else {
            if (instruction.operands.size() != structure->fields.size() + 1) {
                report(diagnostics, instruction.location,
                       "struct_new operand count does not match its field count");
            }
            const std::size_t count = std::min(
                instruction.operands.size() - 1, structure->fields.size());
            for (std::size_t index = 0; index < count; ++index) {
                const Type& expected = structure->fields[index].type;
                const Type& actual = instruction.operands[index + 1].type;
                if (hasKnownType(expected) && hasKnownType(actual) &&
                    !zplus::semantic::isAssignable(expected, actual)) {
                    report(diagnostics, instruction.location,
                           "struct_new field operand has an incompatible IR type");
                }
            }
        }
    } else if (instruction.opcode() == Opcode::Select &&
               instruction.operands.size() == 3) {
        requireType(instruction.operands[0],
                    zplus::semantic::TypeKind::Boolean,
                    instruction, diagnostics, "select condition");
        for (std::size_t index = 1; index < 3; ++index) {
            if (hasKnownType(instruction.resultType) &&
                hasKnownType(instruction.operands[index].type) &&
                !zplus::semantic::isAssignable(
                    instruction.resultType, instruction.operands[index].type)) {
                report(diagnostics, instruction.location,
                       "select operand type does not match its result type");
            }
        }
    }
}

void verifyCall(
    const Module& module,
    const Instruction& instruction,
    std::vector<zplus::Diagnostic>& diagnostics
) {
    if (instruction.operands.empty()) {
        report(diagnostics, instruction.location, "call instruction has no callee");
        return;
    }

    const Value& callee = instruction.operands.front();
    const Function* target = nullptr;
    if (instruction.calleeFunctionIndex != kInvalidFunctionIndex) {
        if (instruction.calleeFunctionIndex >= module.functions.size()) {
            report(diagnostics, instruction.location,
                   "call instruction references an invalid function index");
            return;
        }
        target = &module.functions[instruction.calleeFunctionIndex];
        if (!callee.name.empty() && target->name != callee.name) {
            report(diagnostics, instruction.location,
                   "call function index does not match its callee");
        }
    } else {
        target = module.findFunction(callee.name);
    }

    const std::size_t argumentCount = instruction.operands.size() - 1;
    if (target) {
        if (target->isInterrupt) {
            report(diagnostics, instruction.location,
                   "interrupt handlers cannot be called as ordinary functions");
        }
        if (target->requiredParameterCount > target->parameters.size()) {
            report(diagnostics, target->location,
                   "function '" + target->name +
                       "' has an invalid required-parameter count");
        }
        if (argumentCount < target->requiredParameterCount ||
            argumentCount > target->parameters.size()) {
            report(diagnostics, instruction.location,
                   "call to '" + target->name +
                       "' does not match its parameter count");
        }
        const std::size_t count =
            argumentCount < target->parameters.size()
                ? argumentCount
                : target->parameters.size();
        for (std::size_t index = 0; index < count; ++index) {
            const Type& expected = target->parameters[index].type;
            const Type& actual = operandType(instruction.operands[index + 1]);
            if (expected.kind != zplus::semantic::TypeKind::Unknown &&
                actual.kind != zplus::semantic::TypeKind::Unknown &&
                !isNativeAggregateAddress(module, expected, actual) &&
                !zplus::semantic::isAssignable(expected, actual)) {
                report(diagnostics, instruction.location,
                       "argument " + std::to_string(index + 1) +
                           " to '" + target->name + "' has an incompatible IR type");
            }
        }
        if (instruction.hasResult() &&
            instruction.resultType.kind != zplus::semantic::TypeKind::Unknown &&
            target->returnType.kind != zplus::semantic::TypeKind::Unknown &&
            !zplus::semantic::isAssignable(
                target->returnType, instruction.resultType)) {
            report(diagnostics, instruction.location,
                   "call result type does not match function '" + target->name +
                       "'; function return '" +
                       zplus::semantic::typeName(target->returnType) +
                       "', instruction result '" +
                       zplus::semantic::typeName(instruction.resultType) +
                       "'");
        }
        return;
    }

    const auto* builtin = module.builtinRegistry.find(callee.name);
    if (!builtin) {
        if (callee.runtimeSlot == kInvalidRuntimeSlot) {
            report(diagnostics, instruction.location,
                   "call refers to unknown function or builtin '" + callee.name + "'");
        }
        return;
    }
    const std::size_t parameterCount = builtin->signature.parameters.size();
    if (argumentCount < builtin->minimumArgumentCount() ||
        (!builtin->variadic && argumentCount > parameterCount)) {
        report(diagnostics, instruction.location,
               "call to builtin '" + builtin->name +
                   "' does not match its parameter count");
        return;
    }

    zplus::semantic::TypeSubstitution substitutions;
    for (std::size_t index = 0; index < argumentCount && parameterCount > 0; ++index) {
        const Type& expected =
            builtin->signature.parameters[index < parameterCount ? index : parameterCount - 1];
        const Type& actual = operandType(instruction.operands[index + 1]);
        if (expected.kind == zplus::semantic::TypeKind::Unknown &&
            actual.kind != zplus::semantic::TypeKind::Unknown) {
            continue;
        }
        if (builtin->name == "__zp_ptr_to_usize" &&
            expected.kind == zplus::semantic::TypeKind::Pointer &&
            actual.kind == zplus::semantic::TypeKind::Pointer) {
            continue;
        }
        if (builtin->name == "__zp_raw_free" &&
            actual.kind == zplus::semantic::TypeKind::Null) {
            continue;
        }
        if (builtin->name == "__zp_raw_realloc" && index == 0 &&
            actual.kind == zplus::semantic::TypeKind::Null) {
            continue;
        }
        if (actual.kind != zplus::semantic::TypeKind::Unknown &&
            !zplus::semantic::unify(expected, actual, substitutions)) {
            report(diagnostics, instruction.location,
                   "argument " + std::to_string(index + 1) +
                       " to builtin '" + builtin->name +
                       "' has an incompatible IR type");
        }
    }
    if (instruction.hasResult() && builtin->signature.returnType &&
        instruction.resultType.kind != zplus::semantic::TypeKind::Unknown) {
        const Type expected =
            zplus::semantic::substitute(*builtin->signature.returnType, substitutions);
        if (expected.kind != zplus::semantic::TypeKind::TypeParameter &&
            expected.kind != zplus::semantic::TypeKind::Unknown &&
            !zplus::semantic::isAssignable(expected, instruction.resultType)) {
            report(diagnostics, instruction.location,
                   "builtin call result has an incompatible IR type");
        }
    }
}

} // namespace

std::vector<zplus::Diagnostic> verifyModule(const Module& module) {
    std::vector<zplus::Diagnostic> diagnostics;
    std::unordered_set<std::string> functionNames;
    std::unordered_set<std::uint16_t> interruptVectors;

    for (const Instruction& instruction : module.globals) {
        if (instruction.opcode() != Opcode::Import) {
            report(diagnostics, instruction.location,
                   "unsupported module-level IR opcode '" +
                       opcodeText(instruction) + "'");
        } else if (instruction.hasResult() ||
                   instruction.operands.empty() ||
                   instruction.operands.size() > 2) {
            report(diagnostics, instruction.location,
                   "module import has invalid operands or a result");
        }
    }

    for (const Function& function : module.functions) {
        if (function.name.empty() || !functionNames.insert(function.name).second) {
            report(diagnostics, function.location,
                   "IR contains an empty or duplicate function name");
        }
        if (function.requiredParameterCount > function.parameters.size()) {
            report(diagnostics, function.location,
                   "function '" + function.name +
                       "' has more required parameters than parameters");
        }
        if (!function.external && function.blocks.empty()) {
            report(diagnostics, function.location,
                   "function '" + function.name + "' has no basic blocks");
        }
        if (function.interruptVector && !function.isInterrupt) {
            report(diagnostics, function.location,
                   "interrupt vector metadata is attached to a non-interrupt function");
        }
        if (function.isInterrupt) {
            if (function.returnType.kind != zplus::semantic::TypeKind::Void) {
                report(diagnostics, function.location,
                       "interrupt handler must return void");
            }
            if (function.parameters.size() > 1 ||
                (function.parameters.size() == 1 &&
                 function.parameters.front().type.kind !=
                     zplus::semantic::TypeKind::U64)) {
                report(diagnostics, function.location,
                       "interrupt handler must take no parameters or one u64 error code");
            }
        }
        if (function.interruptVector) {
            if (*function.interruptVector > 255) {
                report(diagnostics, function.location,
                       "interrupt vector must be in the range 0 through 255");
            }
            if (!interruptVectors.insert(*function.interruptVector).second) {
                report(diagnostics, function.location,
                       "interrupt vector is assigned to more than one function");
            }
            const std::uint16_t vector = *function.interruptVector;
            const bool vectorHasErrorCode = vector == 8 || vector == 10 ||
                vector == 11 || vector == 12 || vector == 13 || vector == 14 ||
                vector == 17 || vector == 21 || vector == 29 || vector == 30;
            if (function.isInterrupt &&
                vectorHasErrorCode != (function.parameters.size() == 1)) {
                report(diagnostics, function.location,
                       "interrupt vector and hardware error-code parameter do not match");
            }
        } else if (function.isInterrupt && function.parameters.size() == 1) {
            report(diagnostics, function.location,
                   "interrupt error-code parameter requires an explicit vector");
        }

        std::unordered_set<std::string> labels;
        for (const BasicBlock& block : function.blocks) {
            if (block.label.empty() || !labels.insert(block.label).second) {
                report(diagnostics, function.location,
                       "function '" + function.name +
                           "' contains an empty or duplicate basic-block label");
            }
        }

        std::unordered_map<std::string, std::size_t> blockIndices;
        for (std::size_t index = 0; index < function.blocks.size(); ++index) {
            blockIndices.emplace(function.blocks[index].label, index);
        }
        std::unordered_set<std::string> reachableBlocks;
        if (!function.blocks.empty()) {
            std::vector<std::size_t> worklist{0};
            while (!worklist.empty()) {
                const std::size_t blockIndex = worklist.back();
                worklist.pop_back();
                const BasicBlock& block = function.blocks[blockIndex];
                if (!reachableBlocks.insert(block.label).second) continue;
                const Instruction* last = block.lastInstruction();
                auto addTarget = [&](const Value& target) {
                    if (const auto found = blockIndices.find(target.name);
                        found != blockIndices.end()) {
                        worklist.push_back(found->second);
                    }
                };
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
                } else if ((!last || !isTerminator(*last)) &&
                           blockIndex + 1 < function.blocks.size()) {
                    worklist.push_back(blockIndex + 1);
                }
                for (const Instruction& instruction : block.instructions) {
                    if (instruction.opcode() == Opcode::TryPush &&
                        !instruction.operands.empty()) {
                        addTarget(instruction.operands.front());
                    }
                }
            }
        }

        for (std::size_t blockIndex = 0;
             blockIndex < function.blocks.size();
             ++blockIndex) {
            const BasicBlock& block = function.blocks[blockIndex];
            bool terminated = false;
            for (std::size_t index = 0; index < block.instructions.size(); ++index) {
                const Instruction& instruction = block.instructions[index];
                if (instruction.isEmpty()) {
                    report(diagnostics, instruction.location,
                           "IR instruction has no opcode");
                }
                if (terminated) {
                    report(diagnostics, instruction.location,
                           "instruction appears after a basic-block terminator");
                    break;
                }
                verifyShape(function, instruction, diagnostics);
                verifyInstructionTypes(module, instruction, diagnostics);
                if (instruction.hasResult() &&
                    instruction.resultType.kind == zplus::semantic::TypeKind::Unknown &&
                    !instruction.resultTypeIsResolved) {
                    report(diagnostics, instruction.location,
                           "result '" + instruction.result +
                               "' of instruction '" + opcodeText(instruction) +
                               "' in function '" + function.name +
                               "' has no explicit IR type");
                }
                if (!instruction.hasResult() &&
                    instruction.resultType.kind != zplus::semantic::TypeKind::Unknown) {
                    report(diagnostics, instruction.location,
                           "instruction without a result has a result type");
                }

                if (instruction.opcode() == Opcode::Call) {
                    verifyCall(module, instruction, diagnostics);
                } else if (instruction.opcode() == Opcode::CallIndirect) {
                    if (instruction.operands.empty()) {
                        report(diagnostics, instruction.location,
                               "call_indirect requires a target operand");
                    } else {
                        const zplus::semantic::Type& targetType =
                            instruction.operands[0].type;
                        if (targetType.kind !=
                            zplus::semantic::TypeKind::Function) {
                            report(diagnostics, instruction.location,
                                   "indirect call target must have a function-pointer type");
                        } else if (targetType.parameters.size() !=
                                   instruction.operands.size() - 1) {
                            report(diagnostics, instruction.location,
                                   "indirect call argument count does not match the function-pointer signature");
                        } else if (targetType.returnType &&
                                   !typesEqual(*targetType.returnType,
                                               instruction.resultType)) {
                            report(diagnostics, instruction.location,
                                   "indirect call result type does not match the function-pointer signature");
                    } else {
                        for (std::size_t index = 0;
                             index < targetType.parameters.size(); ++index) {
                            const Type& expected = targetType.parameters[index];
                            const Type& actual = operandType(
                                instruction.operands[index + 1]);
                            if (expected.kind !=
                                    zplus::semantic::TypeKind::Unknown &&
                                actual.kind !=
                                    zplus::semantic::TypeKind::Unknown &&
                                !isNativeAggregateAddress(
                                    module, expected, actual) &&
                                !zplus::semantic::isAssignable(expected, actual)) {
                                report(diagnostics, instruction.location,
                                       "indirect call argument " +
                                           std::to_string(index + 1) +
                                           " has an incompatible IR type");
                            }
                        }
                        }
                    }
                } else if (instruction.opcode() == Opcode::DeferPush) {
                    Instruction deferredCall{Opcode::Call};
                    deferredCall.operands = instruction.operands;
                    deferredCall.location = instruction.location;
                    verifyCall(module, deferredCall, diagnostics);
                } else if (instruction.opcode() == Opcode::Ret) {
                    if (instruction.operands.size() > 1) {
                        report(diagnostics, instruction.location,
                               "return instruction has more than one value");
                    } else if (instruction.operands.empty()) {
                        if (reachableBlocks.contains(block.label) &&
                            function.returnType.kind !=
                                zplus::semantic::TypeKind::Void &&
                            function.returnType.kind !=
                                zplus::semantic::TypeKind::Unknown) {
                            report(diagnostics, instruction.location,
                                   "function '" + function.name +
                                       "' returns without a value");
                        }
                    } else if (
                        function.returnType.kind != zplus::semantic::TypeKind::Unknown &&
                        operandType(instruction.operands.front()).kind !=
                            zplus::semantic::TypeKind::Unknown &&
                        !zplus::semantic::isAssignable(
                            function.returnType, operandType(instruction.operands.front()))) {
                        if (!isNativeAggregateAddress(
                                module, function.returnType,
                                operandType(instruction.operands.front()))) {
                        report(diagnostics, instruction.location,
                               "return value type does not match function return type");
                        }
                    }
                } else if (instruction.opcode() == Opcode::Branch) {
                    if (instruction.operands.size() != 1 ||
                        !labels.contains(instruction.operands.front().name)) {
                        report(diagnostics, instruction.location,
                               "branch has an invalid target label");
                    }
                } else if (instruction.opcode() == Opcode::ConditionalBranch) {
                    if (instruction.operands.size() != 3 ||
                        !labels.contains(instruction.operands[1].name) ||
                        !labels.contains(instruction.operands[2].name)) {
                        report(diagnostics, instruction.location,
                               "conditional branch has invalid operands or target labels");
                    } else if (
                        instruction.operands[0].type.kind !=
                            zplus::semantic::TypeKind::Unknown &&
                        instruction.operands[0].type.kind !=
                            zplus::semantic::TypeKind::Boolean) {
                        report(diagnostics, instruction.location,
                               "conditional branch condition is not boolean");
                    }
                } else if (instruction.opcode() == Opcode::Switch &&
                           instruction.operands.size() >= 2 &&
                           instruction.operands.size() % 2 == 0) {
                    for (std::size_t targetIndex = 2;
                         targetIndex < instruction.operands.size();
                         targetIndex += 2) {
                        if (!labels.contains(
                                instruction.operands[targetIndex].name)) {
                            report(diagnostics, instruction.location,
                                   "switch has an invalid case target label");
                        }
                        const Type& selector = instruction.operands.front().type;
                        const Type& caseType =
                            instruction.operands[targetIndex - 1].type;
                        if (hasKnownType(selector) && hasKnownType(caseType) &&
                            !zplus::semantic::isAssignable(selector, caseType)) {
                            report(diagnostics, instruction.location,
                                   "switch case value has an incompatible IR type");
                        }
                    }
                    if (!labels.contains(instruction.operands.back().name)) {
                        report(diagnostics, instruction.location,
                               "switch has an invalid default target label");
                    }
                } else if ((instruction.opcode() == Opcode::TryPush ||
                            instruction.opcode() == Opcode::TryPop) &&
                           !instruction.operands.empty() &&
                           !labels.contains(instruction.operands.front().name)) {
                    report(diagnostics, instruction.location,
                           "exception handler has an invalid target label");
                }

                terminated = isTerminator(instruction);
            }
            if (reachableBlocks.contains(block.label) &&
                blockIndex + 1 == function.blocks.size() && !terminated &&
                function.returnType.kind !=
                    zplus::semantic::TypeKind::Unknown &&
                function.returnType.kind !=
                    zplus::semantic::TypeKind::Void) {
                report(diagnostics, function.location,
                       "function '" + function.name +
                           "' can reach its end without returning a value");
            }
        }
    }
    return diagnostics;
}

} // namespace zplus::ir
