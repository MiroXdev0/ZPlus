#pragma once

#include "../../ir/IR.hpp"
#include "NativeTarget.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace zplus::backend::native {

enum class MachineRegisterClass {
    Integer,
    FloatingPoint,
};

enum class MachineOpcode {
    Copy,
    Load,
    Store,
    Add,
    Sub,
    Multiply,
    Divide,
    Compare,
    Branch,
    ConditionalBranch,
    Call,
    CallIndirect,
    Return,
    StackLoad,
    StackStore,
    RuntimeCall,
};

enum class MachineRelocationKind {
    Relative32,
    RipRelative32,
    Absolute64,
};

struct MachineOperand {
    enum class Kind {
        Invalid,
        VirtualRegister,
        PhysicalRegister,
        StackSlot,
        Immediate,
        BlockLabel,
        Symbol,
    };

    Kind kind = Kind::Invalid;
    std::string name;
    std::string symbol;
    std::size_t registerNumber = 0;
    MachineRegisterClass registerClass = MachineRegisterClass::Integer;
    std::int64_t immediate = 0;
    std::size_t stackSlot = 0;
};

struct MachineInstruction {
    MachineOpcode opcode = MachineOpcode::Copy;
    std::string result;
    std::vector<MachineOperand> operands;
    zplus::ast::Location location;
};

struct MachineBasicBlock {
    std::string label;
    std::vector<MachineInstruction> instructions;
};

struct MachineStackSlot {
    std::size_t id = 0;
    std::size_t size = 8;
    std::size_t alignment = 8;
};

struct MachineFunction {
    std::string name;
    std::vector<MachineBasicBlock> blocks;
    std::vector<MachineStackSlot> stackSlots;
    std::vector<std::size_t> liveIn;
};

struct MachineModule {
    NativeTarget target;
    std::vector<MachineFunction> functions;
};

std::vector<std::string> verifyMachineModule(const MachineModule& module);

struct MachineAllocation {
    std::string virtualRegister;
    MachineRegisterClass registerClass = MachineRegisterClass::Integer;
    std::size_t physicalRegister = 0;
    bool spilled = false;
    std::size_t spillSlot = 0;
};

struct MachineAllocationResult {
    std::vector<MachineAllocation> allocations;
};

MachineAllocationResult allocateMachineModule(
    MachineModule& module
);

MachineModule lowerSourceModuleToMachineIR(
    const zplus::ir::Module& source,
    const NativeTarget& target
);

std::string machineOpcodeName(MachineOpcode opcode);

} // namespace zplus::backend::native
