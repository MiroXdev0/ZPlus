#include "MachineIR.hpp"

#include <algorithm>
#include <unordered_set>

namespace zplus::backend::native {

namespace {

MachineOperand virtualRegister(
    const std::string& name,
    MachineRegisterClass registerClass = MachineRegisterClass::Integer
) {
    MachineOperand operand;
    operand.kind = MachineOperand::Kind::VirtualRegister;
    operand.name = name;
    operand.registerClass = registerClass;
    return operand;
}

MachineOperand blockLabel(const std::string& name) {
    MachineOperand operand;
    operand.kind = MachineOperand::Kind::BlockLabel;
    operand.name = name;
    return operand;
}

MachineOperand symbolOperand(const std::string& name) {
    MachineOperand operand;
    operand.kind = MachineOperand::Kind::Symbol;
    operand.symbol = name;
    return operand;
}

MachineOperand physicalRegister(
    std::uint8_t number,
    MachineRegisterClass registerClass = MachineRegisterClass::Integer
) {
    MachineOperand operand;
    operand.kind = MachineOperand::Kind::PhysicalRegister;
    operand.registerNumber = number;
    operand.registerClass = registerClass;
    return operand;
}

bool isTerminator(MachineOpcode opcode) {
    return opcode == MachineOpcode::Branch ||
           opcode == MachineOpcode::ConditionalBranch ||
           opcode == MachineOpcode::Return;
}

void report(
    std::vector<std::string>& diagnostics,
    const std::string& message
) {
    diagnostics.push_back(message);
}

} // namespace

std::vector<std::string> verifyMachineModule(const MachineModule& module) {
    std::vector<std::string> diagnostics;
    if (module.target.pointerSize != 8) {
        report(diagnostics,
               "machine IR requires an 8-byte pointer target");
    }
    std::unordered_set<std::string> functionNames;

    for (const MachineFunction& function : module.functions) {
        if (function.name.empty() ||
            !functionNames.insert(function.name).second) {
            report(diagnostics,
                   "machine IR contains an empty or duplicate function name");
        }
        if (function.blocks.empty()) {
            report(diagnostics,
                   "machine function '" + function.name +
                       "' contains no basic blocks");
            continue;
        }

        std::unordered_set<std::string> labels;
        for (const MachineBasicBlock& block : function.blocks) {
            if (block.label.empty() ||
                !labels.insert(block.label).second) {
                report(diagnostics,
                       "machine function '" + function.name +
                           "' contains an empty or duplicate block label");
            }
        }

        for (const MachineBasicBlock& block : function.blocks) {
            bool terminated = false;
            std::unordered_set<std::string> definitions;
            for (const MachineInstruction& instruction : block.instructions) {
                if (terminated) {
                    report(diagnostics,
                           "machine instruction appears after a terminator in block '" +
                               block.label + "'");
                    break;
                }
                if (instruction.opcode == MachineOpcode::Call ||
                    instruction.opcode == MachineOpcode::CallIndirect ||
                    instruction.opcode == MachineOpcode::RuntimeCall) {
                    if (instruction.operands.empty()) {
                        report(diagnostics,
                               "machine call in block '" + block.label +
                                   "' has no target");
                    }
                    if (instruction.opcode == MachineOpcode::CallIndirect &&
                        instruction.operands.front().kind !=
                            MachineOperand::Kind::VirtualRegister &&
                        instruction.operands.front().kind !=
                            MachineOperand::Kind::PhysicalRegister) {
                        report(diagnostics,
                               "machine indirect call target is not a register");
                    }
                }
                if (!instruction.result.empty()) {
                    if (!definitions.insert(instruction.result).second) {
                        report(diagnostics,
                               "machine value '" + instruction.result +
                                   "' is defined more than once in block '" +
                                   block.label + "'");
                    }
                }
                for (const MachineOperand& operand : instruction.operands) {
                    if (operand.kind == MachineOperand::Kind::Invalid) {
                        report(diagnostics,
                               "machine instruction has an invalid operand");
                    }
                    if (operand.kind == MachineOperand::Kind::VirtualRegister &&
                        operand.name.empty()) {
                        report(diagnostics,
                               "machine virtual register has no name");
                    }
                    if (operand.kind == MachineOperand::Kind::StackSlot &&
                        operand.stackSlot >= function.stackSlots.size()) {
                        report(diagnostics,
                               "machine instruction references an invalid stack slot");
                    }
                    if (operand.kind == MachineOperand::Kind::BlockLabel &&
                        !labels.contains(operand.name)) {
                        report(diagnostics,
                               "machine branch references unknown block '" +
                                   operand.name + "'");
                    }
                }
                terminated = isTerminator(instruction.opcode);
            }
            if (!terminated) {
                const std::size_t blockIndex =
                    &block - function.blocks.data();
                if (blockIndex + 1 == function.blocks.size()) {
                    report(diagnostics,
                           "last machine block '" + block.label +
                               "' has no terminator");
                }
            }
        }
    }
    return diagnostics;
}

MachineModule lowerSourceModuleToMachineIR(
    const zplus::ir::Module& source,
    const NativeTarget& target
) {
    MachineModule module;
    module.target = target;
    for (const zplus::ir::Function& sourceFunction : source.functions) {
        MachineFunction function;
        function.name = sourceFunction.name;
        for (std::size_t blockIndex = 0;
             blockIndex < sourceFunction.blocks.size();
             ++blockIndex) {
            const zplus::ir::BasicBlock& sourceBlock =
                sourceFunction.blocks[blockIndex];
            MachineBasicBlock block;
            block.label = sourceBlock.label;
            for (const zplus::ir::Instruction& instruction :
                 sourceBlock.instructions) {
                MachineInstruction lowered;
                lowered.location = instruction.location;
                switch (instruction.opcode()) {
                    case zplus::ir::Opcode::Call:
                        lowered.opcode = MachineOpcode::Call;
                        if (!instruction.operands.empty()) {
                            lowered.operands.push_back(
                                symbolOperand(instruction.operands.front().name));
                        }
                        break;
                    case zplus::ir::Opcode::CallIndirect:
                        lowered.opcode = MachineOpcode::CallIndirect;
                        for (std::size_t operandIndex = 0;
                             operandIndex < instruction.operands.size();
                             ++operandIndex) {
                            const zplus::ir::Value& operand =
                                instruction.operands[operandIndex];
                            if (operandIndex == 0) {
                                if (operand.name.starts_with('%')) {
                                    lowered.operands.push_back(
                                        virtualRegister(operand.name));
                                } else {
                                    lowered.operands.push_back(
                                        virtualRegister("%indirect_" +
                                                        operand.name));
                                }
                                continue;
                            }
                            if (operand.name.starts_with('%')) {
                                lowered.operands.push_back(
                                    virtualRegister(operand.name));
                            } else {
                                lowered.operands.push_back(
                                    symbolOperand(operand.name));
                            }
                        }
                        break;
                    case zplus::ir::Opcode::DeferPush:
                        lowered.opcode = MachineOpcode::RuntimeCall;
                        if (!instruction.operands.empty()) {
                            lowered.operands.push_back(
                                symbolOperand(instruction.operands.front().name));
                        }
                        break;
                    case zplus::ir::Opcode::Ret:
                        lowered.opcode = MachineOpcode::Return;
                        break;
                    case zplus::ir::Opcode::Branch:
                        lowered.opcode = MachineOpcode::Branch;
                        if (!instruction.operands.empty()) {
                            lowered.operands.push_back(
                                blockLabel(instruction.operands.front().name));
                        }
                        break;
                    case zplus::ir::Opcode::ConditionalBranch:
                        lowered.opcode = MachineOpcode::ConditionalBranch;
                        for (std::size_t operandIndex = 0;
                             operandIndex < instruction.operands.size();
                             ++operandIndex) {
                            const zplus::ir::Value& operand =
                                instruction.operands[operandIndex];
                            if (operandIndex == 0 &&
                                operand.name.starts_with('%')) {
                                lowered.operands.push_back(
                                    virtualRegister(operand.name));
                            } else if (operandIndex > 0) {
                                lowered.operands.push_back(
                                    blockLabel(operand.name));
                            } else {
                                lowered.operands.push_back(
                                    symbolOperand(operand.name));
                            }
                        }
                        break;
                    case zplus::ir::Opcode::Move:
                        lowered.opcode = MachineOpcode::Copy;
                        lowered.result = instruction.result;
                        if (!instruction.operands.empty()) {
                            lowered.operands.push_back(
                                instruction.operands.front().name.starts_with('%')
                                    ? virtualRegister(
                                        instruction.operands.front().name)
                                    : symbolOperand(
                                        instruction.operands.front().name));
                        }
                        break;
                    default:
                        if (instruction.opcode() == zplus::ir::Opcode::AddAssign ||
                            instruction.opcode() == zplus::ir::Opcode::SubAssign ||
                            instruction.opcode() == zplus::ir::Opcode::MulAssign ||
                            instruction.opcode() == zplus::ir::Opcode::DivAssign ||
                            instruction.opcode() == zplus::ir::Opcode::ModAssign ||
                            instruction.opcode() == zplus::ir::Opcode::AndAssign ||
                            instruction.opcode() == zplus::ir::Opcode::OrAssign ||
                            instruction.opcode() == zplus::ir::Opcode::XorAssign ||
                            instruction.opcode() == zplus::ir::Opcode::ShiftLeftAssign ||
                            instruction.opcode() == zplus::ir::Opcode::ShiftRightAssign ||
                            instruction.opcode() == zplus::ir::Opcode::Import ||
                            instruction.opcode() == zplus::ir::Opcode::Add ||
                            instruction.opcode() == zplus::ir::Opcode::Sub ||
                            instruction.opcode() == zplus::ir::Opcode::Mul ||
                            instruction.opcode() == zplus::ir::Opcode::Div ||
                            instruction.opcode() == zplus::ir::Opcode::Mod ||
                            instruction.opcode() == zplus::ir::Opcode::CmpEq ||
                            instruction.opcode() == zplus::ir::Opcode::CmpNe ||
                            instruction.opcode() == zplus::ir::Opcode::CmpLt ||
                            instruction.opcode() == zplus::ir::Opcode::CmpLe ||
                            instruction.opcode() == zplus::ir::Opcode::CmpGt ||
                            instruction.opcode() == zplus::ir::Opcode::CmpGe ||
                            instruction.opcode() == zplus::ir::Opcode::Store ||
                            instruction.opcode() == zplus::ir::Opcode::StoreIndirect ||
                            instruction.opcode() == zplus::ir::Opcode::Load ||
                            instruction.opcode() == zplus::ir::Opcode::AddressOf ||
                            instruction.opcode() == zplus::ir::Opcode::Alloc ||
                            instruction.opcode() == zplus::ir::Opcode::Index ||
                            instruction.opcode() == zplus::ir::Opcode::IndexStore ||
                            instruction.opcode() == zplus::ir::Opcode::Member ||
                            instruction.opcode() == zplus::ir::Opcode::MemberStore ||
                            instruction.opcode() == zplus::ir::Opcode::StructNew ||
                            instruction.opcode() == zplus::ir::Opcode::Array ||
                            instruction.opcode() == zplus::ir::Opcode::ClosureCreate ||
                            instruction.opcode() == zplus::ir::Opcode::FunctionRef ||
                            instruction.opcode() == zplus::ir::Opcode::Throw ||
                            instruction.opcode() == zplus::ir::Opcode::TryPush ||
                            instruction.opcode() == zplus::ir::Opcode::TryPop ||
                            instruction.opcode() == zplus::ir::Opcode::ScopePush ||
                            instruction.opcode() == zplus::ir::Opcode::ScopePop ||
                            instruction.opcode() == zplus::ir::Opcode::Param ||
                            instruction.opcode() == zplus::ir::Opcode::Freeze ||
                            instruction.opcode() == zplus::ir::Opcode::PointerCast ||
                            instruction.opcode() == zplus::ir::Opcode::Select ||
                            instruction.opcode() == zplus::ir::Opcode::Neg ||
                            instruction.opcode() == zplus::ir::Opcode::ConvertInt ||
                            instruction.opcode() == zplus::ir::Opcode::Pos ||
                            instruction.opcode() == zplus::ir::Opcode::BitNot ||
                            instruction.opcode() == zplus::ir::Opcode::PreInc ||
                            instruction.opcode() == zplus::ir::Opcode::PostInc ||
                            instruction.opcode() == zplus::ir::Opcode::PreDec ||
                            instruction.opcode() == zplus::ir::Opcode::PostDec ||
                            instruction.opcode() == zplus::ir::Opcode::Dec ||
                            instruction.opcode() == zplus::ir::Opcode::And ||
                            instruction.opcode() == zplus::ir::Opcode::Or ||
                            instruction.opcode() == zplus::ir::Opcode::Not ||
                            instruction.opcode() == zplus::ir::Opcode::BitAnd ||
                            instruction.opcode() == zplus::ir::Opcode::BitOr ||
                            instruction.opcode() == zplus::ir::Opcode::BitXor ||
                            instruction.opcode() == zplus::ir::Opcode::ShiftLeft ||
                            instruction.opcode() == zplus::ir::Opcode::ShiftRight ||
                            instruction.opcode() == zplus::ir::Opcode::Is ||
                            instruction.opcode() == zplus::ir::Opcode::Switch ||
                            instruction.opcode() == zplus::ir::Opcode::DeferPush) {
                            lowered.opcode = MachineOpcode::Copy;
                            lowered.result = instruction.result;
                            for (const zplus::ir::Value& operand :
                                 instruction.operands) {
                                lowered.operands.push_back(
                                    operand.name.starts_with('%')
                                        ? virtualRegister(operand.name)
                                        : symbolOperand(operand.name));
                            }
                        } else {
                            throw std::runtime_error(
                                "native backend: unsupported IR opcode '" +
                                std::string(zplus::ir::opcodeToString(
                                    instruction.opcode())) + "'");
                        }
                        break;
                }
                block.instructions.push_back(std::move(lowered));
            }
            if (block.instructions.empty()) {
                MachineInstruction returnInstruction;
                returnInstruction.opcode = MachineOpcode::Return;
                block.instructions.push_back(std::move(returnInstruction));
            } else if (!isTerminator(block.instructions.back().opcode)) {
                if (blockIndex + 1 < sourceFunction.blocks.size()) {
                    MachineInstruction branch;
                    branch.opcode = MachineOpcode::Branch;
                    branch.operands.push_back(
                        blockLabel(sourceFunction.blocks[blockIndex + 1].label));
                    block.instructions.push_back(std::move(branch));
                } else {
                    MachineInstruction returnInstruction;
                    returnInstruction.opcode = MachineOpcode::Return;
                    block.instructions.push_back(std::move(returnInstruction));
                }
            }
            function.blocks.push_back(std::move(block));
        }
        if (function.blocks.empty()) {
            MachineBasicBlock entry;
            entry.label = "entry";
            MachineInstruction ret;
            ret.opcode = MachineOpcode::Return;
            entry.instructions.push_back(std::move(ret));
            function.blocks.push_back(std::move(entry));
        }
        module.functions.push_back(std::move(function));
    }
    return module;
}

std::string machineOpcodeName(MachineOpcode opcode) {
    switch (opcode) {
        case MachineOpcode::Copy: return "copy";
        case MachineOpcode::Load: return "load";
        case MachineOpcode::Store: return "store";
        case MachineOpcode::Add: return "add";
        case MachineOpcode::Sub: return "sub";
        case MachineOpcode::Multiply: return "multiply";
        case MachineOpcode::Divide: return "divide";
        case MachineOpcode::Compare: return "compare";
        case MachineOpcode::Branch: return "branch";
        case MachineOpcode::ConditionalBranch: return "conditional_branch";
        case MachineOpcode::Call: return "call";
        case MachineOpcode::CallIndirect: return "call_indirect";
        case MachineOpcode::Return: return "return";
        case MachineOpcode::StackLoad: return "stack_load";
        case MachineOpcode::StackStore:
            return "stack_store";
        case MachineOpcode::RuntimeCall: return "runtime_call";
    }
    return "invalid";
}

namespace {

std::unordered_map<std::string, MachineRegisterClass> collectVirtualRegisters(
    const MachineModule& module
) {
    std::unordered_map<std::string, MachineRegisterClass> registers;
    for (const MachineFunction& function : module.functions) {
        for (const MachineBasicBlock& block : function.blocks) {
            for (const MachineInstruction& instruction : block.instructions) {
                if (!instruction.result.empty()) {
                    registers.insert_or_assign(
                        instruction.result,
                        MachineRegisterClass::Integer);
                }
                for (const MachineOperand& operand : instruction.operands) {
                    if (operand.kind == MachineOperand::Kind::VirtualRegister) {
                        registers.insert_or_assign(
                            operand.name,
                            operand.registerClass);
                    }
                }
            }
        }
    }
    return registers;
}

} // namespace

MachineAllocationResult allocateMachineModule(MachineModule& module) {
    MachineAllocationResult result;
    const AbiRegisterSet abi = registerSetFor(module.target);
    const auto virtualRegisters = collectVirtualRegisters(module);

    for (const auto& [name, registerClass] : virtualRegisters) {
        MachineAllocation allocation;
        allocation.virtualRegister = name;
        allocation.registerClass = registerClass;

        const bool floating =
            registerClass == MachineRegisterClass::FloatingPoint;
        const std::vector<std::uint8_t>& available =
            floating
                ? (module.target.callingConvention ==
                       CallingConvention::MicrosoftX64
                   ? abi.volatileFloatingRegisters
                   : abi.volatileFloatingRegisters)
                : (module.target.callingConvention ==
                       CallingConvention::MicrosoftX64
                   ? abi.volatileIntegerRegisters
                   : abi.volatileIntegerRegisters);

        if (!available.empty()) {
            allocation.physicalRegister =
                available.at(
                    (result.allocations.size() % available.size()));
        } else {
            allocation.spilled = true;
            allocation.spillSlot =
                result.allocations.size();
        }

        bool calleeSaved = false;
        const auto& callee =
            floating
                ? abi.calleeSavedFloatingRegisters
                : abi.calleeSavedIntegerRegisters;
        if (std::find(callee.begin(), callee.end(), allocation.physicalRegister) != callee.end()) {
            calleeSaved = true;
        }
        if (calleeSaved) {
            allocation.spilled = true;
            allocation.physicalRegister = 0;
            allocation.spillSlot = result.allocations.size();
        }
        result.allocations.push_back(std::move(allocation));
    }
    return result;
}

} // namespace zplus::backend::native
