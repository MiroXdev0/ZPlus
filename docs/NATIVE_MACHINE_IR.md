# Z+ Native Machine IR

## Status

Machine IR is now a verification boundary called from native executable
generation. It is not yet the sole source used by the active instruction
emitter.

## Represented concepts

- Machine functions and basic blocks
- Virtual and physical register operands
- Integer and floating-point register classes
- Stack-slot operands
- Labels and symbols
- Call, indirect call, runtime call, branch, and return operations
- Relocation kinds
- Source locations

## Verifier

The verifier rejects:

- Unsupported target pointer size
- Empty or duplicate functions
- Empty or duplicate blocks
- Missing blocks
- Calls without targets
- Indirect calls not targeting registers
- Invalid operands
- Unnamed virtual registers
- Out-of-range stack slots
- Unknown branch labels
- Instructions after terminators
- Missing terminators on the final block

## Source lowering

The lowering conservatively represents supported arithmetic, assignment,
memory, aggregate, function, control-flow, and runtime instructions, while
the unsupported `MemberPointer` opcode is rejected explicitly. It does not
yet lower every typed Z+ opcode into target-specific machine operations.
The existing `X64CodeGenerator` remains the active executable emitter.
