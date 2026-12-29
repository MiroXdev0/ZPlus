# Z+ Native Backend Architecture Audit

Historical read-only architecture audit. It may describe older implementation
states and is not the current native support matrix; see
[BACKEND.md](./BACKEND.md) and [NATIVE_BACKEND_ARCHITECTURE.md](./NATIVE_BACKEND_ARCHITECTURE.md).

**Audit date:** 2026-12-02
**Scope:** Read-only audit of the existing compiler, native runtime interfaces,
build configuration, and native tests. This document proposes a development
architecture; it does not authorize or describe implementation changes.

## 1. Executive summary

Z+ already owns a native compilation path: it lowers its own IR directly to
x86-64 bytes and writes runnable Windows PE or Linux ELF executables. It does
not use LLVM, LLVM IR, Clang, GCC, Cranelift, or another compiler framework to
generate Z+ machine code. That foundation should be retained.

The current backend is not yet a general native toolchain. The actual path is
concentrated in a large `X64CodeGenerator.cpp` file that both selects
instructions and emits their bytes. It builds executables directly from an
in-memory code/data image. It has no relocatable COFF or ELF object writer,
general symbol table, linker abstraction, debug-information pipeline, or
target-triple model. The checked-in `X86_64` encoder is not part of the CMake
backend target; the active generator has its own byte-emission helpers.

Both Windows x64 and Linux x86-64 code paths exist, with distinct calling
convention branches. Windows has broader runtime support and managed heap
integration. Linux produces ET_EXEC files and supports a narrower set of
operations and runtime imports. Linux native execution is not equivalent to
Windows native execution and should be treated as a supported subset.

The most important architecture findings are:

1. **Register allocation is specialized and partly linearized.** Liveness is
   computed, but there is no general machine-level allocation with explicit
   register classes, call-clobber constraints, spill rewriting, or
   callee-save management. In particular, named numeric intervals can be
   assigned to XMM6-XMM11 on Windows, while generated function prologues do not
   save/restore those Windows nonvolatile registers. This is a concrete ABI
   preservation risk.
2. **The IR has useful type metadata and a verifier, but it is not a
   machine-ready or fully strong IR.** Unknown/dynamic types remain
   representable, control flow is implicit in labeled blocks and terminator
   instructions, and there is no explicit machine representation or general
   aggregate ABI layout.
3. **Executable writers are not object writers.** PE and ELF generation
   assembles final executable images and a constrained set of imports/fixups.
   General external symbols, relocatable objects, libraries, and final linking
   integration are absent.
4. **Runtime ABI concerns are embedded in instruction selection.** The
   generator names concrete `zpg_*`/`zpi_*` imports, encodes their platform
   argument placement, and emits root/exception operations directly. The
   runtime has working managed-value tracing on Windows, but this contract is
   not a versioned cross-platform ABI.
5. **Optimization currently runs on verified IR copies.** The available passes
   are a sound incremental base, but there is no target-aware lowering or
   machine-level optimization stage.

The recommended direction is incremental: retain the existing IR, verifier,
optimizer, PE/ELF executable writers, and working Windows/Linux ABI paths;
first establish target descriptions and ABI conformance tests; then introduce
a small machine IR boundary, correct register/frame handling, and relocatable
object generation. Do not replace the backend wholesale.

## 2. Evidence and status terminology

Claims marked **Confirmed** are directly visible in repository source,
build configuration, or tests. **Assessment** describes a consequence or
risk derived from those facts. **Recommendation** describes proposed future
work, not current functionality.

Primary evidence:

- [IR representation](../compiler/ir/IR.hpp), [IR verifier](../compiler/ir/IRVerifier.cpp),
  [liveness analysis](../compiler/ir/IRAnalysis.cpp), and
  [optimizer](../compiler/ir/IROptimizer.cpp).
- [Active x86-64 code generator](../compiler/backend/native/X64CodeGenerator.cpp),
  [native dispatch and executable writing](../compiler/backend/native/NativeCodeGenerator.cpp),
  [PE writer](../compiler/backend/native/PEWriter.cpp), and
  [ELF writer](../compiler/backend/native/ELFWriter.cpp).
- [Backend target in CMake](../CMakeLists.txt), [native integration tests](../tests/native/run_native_tests.cmake),
  and [ABI metadata tests](../tests/native/abi_metadata.cpp).
- [Windows native runtime](../runtime/graphics/NativeApi.cpp) and
  [Linux input runtime](../runtime/InputRuntime.cpp).

## 3. Existing backend architecture

The source-to-executable path is approximately:

```text
source
  -> parser and semantic analysis
  -> typed zplus::ir::Module
  -> verify/optimize a copy of the IR
  -> CodeGenerator(module, windowsAbi)
       -> function/entry-stub byte emission
       -> local labels, direct-call fixups, data/import fixups
  -> NativeImage { code, data, entry, fixups, unwind metadata }
  -> PEWriter (Windows) or ELFWriter (Linux)
  -> executable file + separately deployed runtime libraries as needed
```

[`NativeCodeGenerator::generate()`](../compiler/backend/native/NativeCodeGenerator.cpp)
selects PE or ELF using the compiler host's preprocessor platform, while
[`generateX64`](../compiler/backend/native/X64CodeGenerator.cpp) contains the
shared x86-64 implementation with platform-specific branches. There is no
explicit target descriptor passed through the public native compilation
interface. The Windows GUI option is also a writer-level executable setting,
not a general target configuration.

The CMake [`zp_native_backend` target](../CMakeLists.txt) includes
[`MachineCode.cpp`](../compiler/backend/native/MachineCode.cpp),
[`X64CodeGenerator.cpp`](../compiler/backend/native/X64CodeGenerator.cpp),
[`NativeCodeGenerator.cpp`](../compiler/backend/native/NativeCodeGenerator.cpp),
[`PEWriter.cpp`](../compiler/backend/native/PEWriter.cpp),
[`ELFWriter.cpp`](../compiler/backend/native/ELFWriter.cpp), IR
analysis/optimization/verification, and type/builtin support. The separate
[`X86_64.cpp`](../compiler/backend/native/X86_64.cpp) encoder is not in this
target and has no active references outside its own declaration/implementation.
`Assembler.cpp`, `Assembler.hpp`, `Register.cpp`, and `Register.hpp` are empty
files in the current tree. The active generator instead defines its own
register constants and byte-encoding helpers.

**Assessment:** The code is already Z+'s own compiler backend, satisfying the
permanent architectural constraint. The main work is to make its internal
boundaries explicit and independently testable, not to outsource or replace
machine-code generation.

## 4. Current implementation status

| Area | Confirmed implementation | Status |
|---|---|---|
| Typed IR | Opcode metadata; typed values, parameters, functions, and results; generic/function/optional/array/custom type descriptions | Useful foundation; dynamic/unknown and representation gaps remain |
| IR verification | Shape, result, type, return, call, and branch checks; verifier invoked before/after optimizer passes | Implemented, but not a proof of machine-lowering or ABI correctness |
| IR optimization | Unreachable-block removal, constant propagation/folding, algebraic simplification, small-function inlining, CSE, DCE, control-flow simplification | Working starter pipeline; no loop or target-aware optimizations |
| Liveness | CFG-derived block/instruction liveness, including conservative exception-handler edges | Used by parts of native temporary allocation |
| Instruction selection | Direct switch/helper lowering from IR opcodes to x86-64 bytes | Implemented for a subset; platform/runtime-specific cases are interleaved |
| Register allocation | Short-lived numeric XMM allocation and constrained stack-slot reuse | Specialized allocator, not a general allocator |
| Stack frames / ABI | Separate Windows x64 and System V x86-64 parameter/call placement; stack arguments; alignment logic; Windows unwind records | Exercised by integration tests; preservation and broader ABI gaps remain |
| Machine-code emission | Custom byte encoding, local labels, rel32 patching, code/data/import fixups | Active and owned by Z+; tightly coupled to IR lowering |
| PE output | PE32+ executable image, imports/IAT, data, entry point, `.pdata`/`.xdata` unwind data | Executable-only, constrained import support |
| ELF output | ELF64 `ET_EXEC`, load segments, optional interpreter/dynamic tables, GOT/import and data fixups | Executable-only, limited runtime imports; not ELF object generation |
| Windows runtime | Tagged managed handles, arrays/structs/closures/strings, masked roots, exception slot, heap collection | Broader runtime coverage; ABI is implicit and tightly coupled |
| Linux runtime | Separate input runtime and audio/physics imports in the writer | Narrow native feature set; managed aggregate/closure support is absent |
| Debug information | No source-level native debug records found in the native image/writer interface | Unsupported |
| Linking | Final images written directly; runtime DLL/SO copying/staging | No general linker driver or relocatable object workflow |

## 5. IR assessment

### 5.1 Types and instruction model

**Confirmed:** [`IR.hpp`](../compiler/ir/IR.hpp) centralizes opcode spelling,
result behavior, and control-flow role in `ZPLUS_IR_OPCODE_LIST`. An `Instruction` carries operands,
an optional result, result type, source location, runtime slot/function indexes,
generic arguments, and exception/scope metadata. `Value` carries a value kind,
semantic `Type`, and runtime-slot metadata. `Function` carries typed
parameters, a return type, generic parameters, and blocks.

[`Type.hpp`](../compiler/semantic/Type.hpp) distinguishes `Unknown`, primitive
types, `Null`, `Optional`, `Array`,
`Pointer`, `Function`, `Custom`, and `TypeParameter`. Function signatures
include parameter/return types, generic parameters, and required-argument
count. This is substantially more than an untyped bytecode representation.

**Assessment:** It is not yet a fully strong IR contract. `Unknown` is a
first-class type; instructions can mark an unknown result as resolved; and
native lowering has dynamic-value inference/rejection paths. Types describe
source-level meaning, not target storage class, size, alignment, aggregate
layout, or GC representation. Optional values do not have a dedicated
instruction family or target-level representation.

### 5.2 Control flow and data flow

**Confirmed:** A function stores labeled blocks in a `deque`. Branch,
conditional branch, switch, return, and throw are instructions; successor
relationships are reconstructed by the verifier and liveness analysis.
Blocks can also fall through to the next block when no terminator is present.
The IR uses named mutable storage (`Alloc`, `Load`, `Store`) as well as
temporary `%` values. It has no phi instruction or explicit SSA dominance
contract.

**Assessment:** The verifier checks important structure, but block order and
implicit fallthrough are part of the effective control-flow contract.
Optimization and code generation each reconstruct some control-flow facts.
That is workable for current IR but complicates machine-level liveness,
instruction scheduling, and diagnostics.

### 5.3 Closures, optionals, and aggregates

**Confirmed:** The IR can express `FunctionRef`, `ClosureCreate`, and `Call`
([`IR.hpp`](../compiler/ir/IR.hpp)).
There is no distinct `CallIndirect` opcode; dynamic function calls are
recognized during lowering. `Array`, `StructNew`, member/index operations,
and `Null` values are representable. `Type::Optional` wraps an element type. [`Type.cpp`](../compiler/semantic/Type.cpp)
implements equality, assignment, unification, and generic substitution.

**Assessment:** These source concepts do not yet imply complete backend
representations. In Windows lowering, function values/closures use managed
runtime handles, a function index, and a special dispatch path. Optional
types are sometimes unwrapped by the native type predicate, and null is
lowered as zero. Neither proves a uniform presence-tag and payload ABI for all
optional values or aggregates. A machine IR should make representation
decisions explicit before these types are broadened.

### 5.4 Verification improvements

**Recommendation:** Keep source IR and its verifier. Strengthen it with
explicit operand/result contracts for every opcode, reachable terminator
rules, definition/use and slot-lifetime checks where applicable, explicit
exception edges, and target-independent aggregate/function signature checks.
Add a second verifier for lowered machine IR (register classes, call
constraints, stack slots, terminators, and fixups). Preserve source locations
through every lowering stage.

## 6. Instruction-selection assessment

### 6.1 Current lowering

**Confirmed:** [`X64CodeGenerator.cpp`](../compiler/backend/native/X64CodeGenerator.cpp)
performs the active IR-to-machine lowering. It manually emits x86-64 instruction bytes, including register
moves, memory addressing, scalar floating-point operations, comparisons,
branches, calls, and runtime calls. It includes local instruction-encoding
helpers and a large `emitInstruction` dispatch. Branches and direct function
calls are emitted with rel32 placeholders and patched after labels/function
offsets are known. Code, data, and import fixups are accumulated into
`NativeImage`.

The separate `X86_64` helper has a small GPR instruction API and is not built
into the active backend target. It is not the instruction selector used by the
current generator.

### 6.2 Lowering coverage and limitations

- **Numbers:** The language's `number` is an IEEE-754 double. Scalar floating
  point uses XMM registers and SSE encodings. Integer-like/bitwise operations
  are implemented through GPR helpers and conversions; they are not a
  separate source-level integer type family.
- **Control flow:** Labels are local to the function/helper, and conditional
  branches use rel32 fixups. There is no branch relaxation or multi-pass
  layout abstraction.
- **Calls:** Direct calls target generated function labels. Windows closure
  invocation tests the managed value and function index, then dispatches to a
  generated function; it is not a general machine-code function-pointer call.
- **Memory and aggregates:** Arrays, strings, structs, and classes are mostly
  runtime-helper operations, not general inline layout and load/store
  selection. Linux explicitly rejects multiple Windows-managed operations.
- **Optionals:** Null is emitted as zero and optional type checks unwrap to
  the element type in helpers; no general tagged optional lowering is evident.
- **Unsupported cases:** The generator deliberately errors for unavailable
  builtins and several managed/runtime operations. The CMake integration
  suite checks some of these failures, which is preferable to silently
  emitting invalid instructions.

**Assessment:** Instruction selection and runtime ABI knowledge are coupled.
An IR opcode can choose an encoding, an imported runtime symbol, platform
argument locations, GC roots, exception state, and result conversion in the
same generator. This makes changes difficult to isolate and makes a second
architecture impractical.

**Recommendation:** Lower typed IR first to target-specific legalized
operations and then to a machine instruction representation. Keep runtime
calls explicit as typed ABI calls. Put x86-64 encoding in a dedicated,
testable encoder consumed by instruction selection; do not make a larger
instruction abstraction until the concrete instruction set requires it.

## 7. Register-allocation assessment

### 7.1 Existing allocation strategy

**Confirmed:** [`IRAnalysis.cpp`](../compiler/ir/IRAnalysis.cpp) computes block and instruction liveness over
derived successors and models exception-handler liveness conservatively.
[`X64CodeGenerator.cpp`](../compiler/backend/native/X64CodeGenerator.cpp)
then:

1. Assigns a small group of short-lived, block-local numeric temporaries to
   XMM registers, requiring local uses and avoiding selected clobbering
   instructions.
2. Scans named numeric locals into lexical first/last-use intervals and
   assigns them from a second XMM register group when the interval appears
   not to cross a clobber.
3. Assigns remaining results and locals stack slots.
4. Reuses limited block-local number/boolean spill slots only when managed
   memory is not in use.

There is no general GPR allocation, interference graph, machine-level
live-range splitting, spill/reload rewriting, or target-defined call-clobber
model. Allocation is specialized to current scalar code patterns.

### 7.2 ABI preservation risk

**Confirmed:** The named-numeric allocator can assign XMM6-XMM11. Generated
function prologues push/set RBP and reserve a stack frame; the code does not
save/restore allocated XMM callee-saved registers. On Windows x64, XMM6-XMM15
are nonvolatile across calls. A generated function that writes XMM6-XMM11 can
therefore violate the caller's preserved-register state. The Windows unwind
records describe RBP/frame allocation but do not describe such XMM saves.

**Assessment:** This is a concrete ABI correctness risk, not merely an
optimization opportunity. Before relying on the named-local XMM allocation
for Windows, either restrict it to volatile registers with correct
call-clobber handling or add save/restore and unwind metadata for every used
nonvolatile XMM register. Add a test that seeds nonvolatile registers in an
ABI harness, calls generated functions, and checks their values afterward.

### 7.3 Recommended allocator sequence

Start with machine-IR liveness and a conservative linear-scan allocator with
explicit register classes, fixed registers, call-clobber sets, and spill slots.
Use stack-only lowering as a correctness baseline. Then enable allocation
under tests, add caller/callee-save handling, and measure spills. A graph
coloring allocator is not a prerequisite; correctness and clear constraints
are.

## 8. ABI and stack-frame assessment

### 8.1 Windows x64

**Confirmed:** The generator uses the positional Windows argument registers
(RCX, RDX, R8, R9), XMM positions for floating arguments, the 32-byte shadow
area, and stack arguments after the first four positions. Frames are aligned
to 16 bytes and include outgoing call space. The PE writer emits x64 PE32+
images, imports/IAT, and Windows unwind tables in `.pdata`/`.xdata`.

[`abi_metadata.cpp`](../tests/native/abi_metadata.cpp) inspects the unwind directory, registers generated unwind
tables with Windows, exercises nested calls and `RtlVirtualUnwind`, and checks
an OS exception through generated frames.
[`run_native_tests.cmake`](../tests/native/run_native_tests.cmake) also covers
multiple arguments, deferred stack arguments, native/interpreter parity, and
runtime errors.

**Limits:** External language functions are rejected by the current generator.
Aggregates are handled through Z+ runtime conventions rather than a complete
Windows C aggregate ABI. Variadic calls are not supported. The nonvolatile
XMM preservation risk is described above.

### 8.2 Linux System V AMD64

**Confirmed:** The generator has a separate System V argument-location path.
Integer/pointer and floating-point arguments use independent register
sequences; overflow arguments occupy caller stack space. The [`systemv_arguments.zp`](../tests/native/systemv_arguments.zp)
fixture covers mixed scalar types, more arguments than fit in registers,
deferred calls, and parity with interpreter output.

The Linux entry stub uses the Linux process-entry convention and `syscall`
for exit/output paths. Runtime imports use Linux-specific names and calling
convention paths. [`ELFWriter.cpp`](../compiler/backend/native/ELFWriter.cpp) creates an ELF64 `ET_EXEC`, load segments,
and, when imports are present, a `PT_INTERP` and restricted dynamic metadata.

**Limits:** Linux does not share Windows runtime availability merely because
the instruction selector is shared. The integration script expects Linux
native build errors for managed arrays, dynamic arrays, and string
concatenation. The ELF writer accepts only the audio, physics, and input
runtime libraries. Managed arrays/structs/closures and the Windows graphics
runtime are not a Linux native feature set.

### 8.3 ABI architecture

**Recommendation:** Define independent `WindowsX64Abi` and `SystemVAMD64Abi`
implementations behind a target interface. Each should specify argument
classification, return locations, shadow/outgoing space, stack alignment,
red-zone policy, volatile/nonvolatile registers, aggregate rules, varargs,
unwind encoding, and runtime-call signatures. Keep shared scalar instruction
selection separate from those ABI rules. Do not add a single "x64 ABI" that
conflates Windows and System V.

## 9. Machine-code generation assessment

**Confirmed:** `MachineCode` is a byte vector with little-endian writes and
bounds-checked patch operations. The active generator emits bytes directly
through local helpers. It records branch, call, data, and imported-call
fixups; relative displacements are calculated and range-checked. This is
adequate for the current direct executable layout.

**Weaknesses and risks:**

- Instruction sizing, encoding, and lowering are interleaved; there is no
  standalone instruction object or encoding table.
- There is no explicit relocatable-symbol layer. Local calls are patched by
  function-name lookup; imports and data use specialized fixup records.
- No relaxation exists for out-of-range rel32 branches/calls; compilation
  errors instead.
- Code and data use separate vectors, but there is no section model with
  attributes, alignment, symbols, and relocation kinds.
- The legacy `X86_64` encoder is not integrated or covered by the backend
  build target, leaving two competing ideas of where encoding belongs.
- The backend has no source-level machine-code debug locations, line tables,
  or structured disassembly output.

**Recommendation:** Keep vector-backed buffers initially, but make encoding
stateless over an explicit instruction and return encoded bytes plus
relocation records. Add exact-byte tests for every supported encoding form,
including REX, ModRM/SIB, immediate width, RIP-relative addressing, branch
fixups, and boundary displacements. Validate output with independent
disassemblers, not as code generators.

## 10. Object files, symbols, and linking

### 10.1 What exists

- [`PEWriter.cpp`](../compiler/backend/native/PEWriter.cpp) writes a final PE32+ executable. It lays out `.text`, `.data`,
  import/IAT structures, and optional `.pdata`/`.xdata`; it resolves the
  generator's code-to-data and import fixups into final RVAs.
- [`ELFWriter.cpp`](../compiler/backend/native/ELFWriter.cpp) writes a final ELF64 `ET_EXEC`. It lays out load segments;
  for supported imports it builds a `PT_INTERP`, dynamic entries, GOT,
  dynamic symbol/string data, and `R_X86_64_GLOB_DAT` records for the dynamic
  loader. It resolves code-to-data and import-call displacements.
- [`NativeCodeGenerator.cpp`](../compiler/backend/native/NativeCodeGenerator.cpp) copies required runtime DLLs/SOs beside output
  files and reports missing-runtime or I/O errors.
- Generated functions are resolved within the in-memory module before the
  image is written.

### 10.2 What is absent or constrained

The repository does not contain a COFF `.obj` writer or an ELF relocatable
`.o` writer. `NativeImage` contains bytes and a few fixup structures, not a
general section/symbol/relocation model. There is no general export table,
user external-symbol resolution, static library workflow, debug-section
writer, or platform-linker driver for a generated Z+ object. The PE writer
has a restricted import allowlist; the ELF writer has a restricted runtime
allowlist. Direct executable emission is not equivalent to relocatable
object generation or a complete linker integration.

### 10.3 Recommended linking strategy

Retain custom PE/ELF executable generation for current targets. Introduce a
format-neutral `ObjectFile` model (sections, symbols, relocations, visibility,
alignment, and source metadata), then implement COFF AMD64 and ELF64
relocatable writers. Use platform linkers only as an explicit final
system-library integration option; they must consume Z+-generated objects and
must not perform Z+ code generation. Define a linker-driver interface for
library search, runtime deployment, entry point, subsystem, diagnostics, and
reproducible command construction. A fully self-hosted static linker can be
evaluated later; it is not needed to begin safe object generation.

## 11. Runtime integration assessment

### 11.1 Runtime representations and calls

**Confirmed:** Runtime helper names and signatures are encoded in native
lowering. Windows managed strings, arrays, structs, and closures are tagged
64-bit handles backed by runtime-owned objects in
[`NativeApi.cpp`](../runtime/graphics/NativeApi.cpp). The
runtime's closure stores a function index and ordered capture values.
`zpg_pushRootsMasked` registers stack slots plus a per-slot mask; the collector
traces managed references through arrays, struct fields, and closure captures.
The compiler emits frame registration and exit calls and clears managed
locals after last IR uses. Windows integration tests exercise collection and
managed cycles.

The interpreter has a separate heap and `RuntimeValue` model in
[`Runtime.cpp`](../runtime/Runtime.cpp). Linux input has its own string/root
API in [`InputRuntime.cpp`](../runtime/InputRuntime.cpp); it is not the Windows managed
heap or a general replacement for it.

### 11.2 Closures and GC

The Windows closure allocation ABI roots capture inputs during allocation,
stores captures in a managed object, and traces them from the closure. Calls
retrieve the function index and captures through runtime helpers and dispatch
to a known generated function. This is a module-index dispatch model, not an
arbitrary native code pointer ABI. Nested-scope creation and returning
closures are rejected by the Windows backend; Linux closures are unsupported.

The roots protocol is range/mask based rather than instruction-precise stack
maps; unknown native values are conservatively scanned as managed. The
collector verifies decoded handles against runtime ownership tables before
marking. This is materially safer than scanning arbitrary process memory, but
the generator and runtime remain tightly coupled to slot ordering, masks,
tag values, and helper names.

### 11.3 Exceptions and runtime contract

Z+ language exceptions use a pending-exception slot and generated dispatch
logic. Windows PE unwind metadata serves OS unwinding and is a separate
mechanism. Runtime helpers generally use C-linkage exports and guarded
failure-to-exception handling, but no versioned ABI manifest or shared
machine-readable signature source is apparent.

**Recommendation:** Establish a stable runtime ABI document and header with
versioning, calling convention, scalar/handle encodings, ownership/root
rules, exception propagation, shutdown, and supported-platform table. Add
compile-time signature checks and ABI conformance tests. Define a portable
runtime contract separately from platform-specific exported symbols and
managed-heap implementations.

## 12. Windows/Linux support matrix

| Capability | Windows x86-64 | Linux x86-64 |
|---|---|---|
| Native code emission | Implemented by shared x86-64 generator using Windows ABI path | Implemented by shared generator using System V path |
| Output | Custom PE32+ executable writer | Custom ELF64 `ET_EXEC` writer |
| Direct generated calls | Supported within generated module | Supported within generated module |
| Scalar arguments/returns | Windows positional GPR/XMM rules; stack arguments tested | Independent SysV GPR/XMM pools; stack arguments tested |
| Runtime imports | Kernel32 subset plus selected Z+ DLLs | Selected audio, physics, and input SOs |
| Arrays/structs/classes | Windows managed runtime paths and integration tests | Many managed operations deliberately rejected |
| Strings | Managed runtime operations available for tested Windows cases | String concat/managed string operations limited or rejected; input runtime has separate string handling |
| Closures | Named function values and restricted root-scope closure support; nested creation/returned closures rejected | Unsupported |
| GC | Windows managed heap with masked roots and integration tests | No general native managed heap for arrays/structs/closures |
| Object files | No COFF object output | No ELF relocatable object output |
| Debug information | Not found | Not found |
| Cross-target selection | Not exposed as a target-triple API; host compile selects writer | Not exposed as a target-triple API; host compile selects writer |
| Verification in this audit | Source/test inspection only; no test suite run for this documentation audit | Source/test inspection only; no Linux host execution in this Windows session |

The integration test script has platform branches: Windows runs managed
array/struct/runtime cases, while the non-Windows branch checks deliberate
diagnostics for unsupported managed operations. Thus test presence should not
be read as cross-platform feature parity.

## 13. Proposed original backend architecture

The proposal preserves the existing source IR and executable writers while
introducing explicit boundaries in dependency order:

```text
Typed source IR
  -> IR verifier
  -> target-independent IR optimization
  -> target selection / data layout / ABI lowering
  -> legalized machine IR
  -> instruction selection
  -> machine liveness and register allocation
  -> frame layout and unwind description
  -> x86-64 encoder + symbols/relocations
  -> COFF or ELF object writer
  -> controlled linker driver / executable writer
  -> platform runtime deployment
```

### 13.1 Interfaces between stages

1. **Typed IR and verifier:** retain language-level types, generic
   specialization, source locations, explicit control flow, and calls.
   Verifier rejects malformed source IR before optimization and after every
   transforming pass.
2. **Target-independent optimizer:** operates only on verified source IR.
   Effects, exceptions, and GC-visible values must be explicit enough that
   DCE/CSE cannot discard observable behavior.
3. **Target description:** a `TargetSpec` selects architecture, OS,
   object format, ABI, data layout, features, runtime version, and
   executable settings. Host architecture is not a substitute for target
   selection.
4. **ABI lowering:** converts source function signatures, calls, returns,
   closures, aggregates, and runtime calls into explicit ABI locations and
   calling constraints. Windows and System V remain distinct policies.
5. **Machine IR:** represents selected operations with typed virtual
   registers/register classes, explicit defs/uses, condition codes, memory
   operands, call-clobber sets, fixed-register requirements, blocks,
   terminators, stack objects, source locations, and relocations.
6. **Machine verifier:** checks operand legality, control-flow termination,
   virtual-register definitions, constraints, spill slots, frame references,
   and relocation kinds before encoding.
7. **Instruction selection and legalization:** shared only where the
   x86-64 operation is genuinely common. ABI-specific prologues, calls,
   parameter movement, unwind directives, and runtime symbols remain
   target-specific.
8. **Register allocation:** initial conservative linear scan is sufficient
   if it respects CFG liveness, register classes, caller/callee-save rules,
   fixed registers, and explicit spills. Machine-level spill/reload rewriting
   precedes final frame layout.
9. **Frame construction:** calculates local/spill slots, outgoing arguments,
   Windows shadow space, alignment, saved-register areas, and platform
   unwind metadata from actual emitted prologues.
10. **Encoder:** accepts machine instructions and emits bytes plus typed
    relocations. It does not know about source AST or runtime policy.
11. **Object model/writers:** a format-neutral section/symbol/relocation
    representation feeds independent COFF and ELF writers. PE/ELF executable
    writers may remain for standalone output and test fixtures.
12. **Linking/deployment:** a controlled driver links Z+-generated objects
    with system libraries, reports exact commands/diagnostics, and stages
    runtime dependencies. Optional platform linkers do not generate Z+ code.
13. **Runtime ABI:** typed declarations and versioned metadata define imports,
    handle layout, root registration, error propagation, and shutdown.
14. **Debug/source mapping:** source locations flow through IR and machine
    instructions to CodeView/PDB-compatible Windows and DWARF ELF sections
    in later stages.

### 13.2 Shared versus platform-specific

**Share:** typed source IR, verifier framework, target-independent
optimizations, generic machine-IR data structures, x86 instruction semantics
where identical, code-buffer/fixup utilities, diagnostics infrastructure,
and tests that compare observable language behavior.

**Keep separate:** Windows x64 vs System V argument classification, volatile
register sets, stack alignment/outgoing-area rules, unwind metadata, runtime
imports, executable subsystem settings, COFF/PE details, ELF sections/dynamic
loader conventions, and platform runtime deployment.

ARM64 is a future target requiring its own target specification, instruction
selector/encoder, ABI lowering, register allocator policy, object writer, and
runtime support; the proposed abstractions should permit it without adding it
to the current implementation scope.

## 14. Testing and benchmarking strategy

### 14.1 Tests to retain and extend

Existing evidence includes `native_unsupported_ir`, `native_abi_metadata`,
`native_executable_integration`, `register_allocation`, `systemv_arguments`,
numeric/float parity, stack-argument tests, Windows managed-memory tests, and
interpreter/native comparisons. Keep these tests and make platform scope
explicit in test names/reports.

Add these layers:

1. **IR verifier:** malformed opcode shape/type, missing/duplicate labels,
   terminators, calls, return compatibility, exception edges, and source
   locations.
2. **Encoder:** table-driven expected byte sequences and boundary tests for
   REX, ModRM/SIB, immediates, RIP-relative addressing, condition codes, and
   fixup range failures. Optionally compare disassembly through `dumpbin`,
   `objdump`, or `readelf`; these are validators, not code generators.
3. **Machine verifier/allocator:** live ranges across branches/loops/calls,
   fixed registers, register pressure, spills, caller/callee-save preservation,
   and deterministic allocation.
4. **ABI harnesses:** generated and host-compiled C shims call each other;
   verify integer/floating argument classification, return values, stack
   alignment, shadow space/red zone policy, callee-saved registers, recursion,
   nested calls, and large argument counts on each OS/ABI.
5. **Unwind:** inspect PE `.pdata`/`.xdata`; execute `RtlVirtualUnwind` and
   OS-exception unwinds. On Linux, validate frame/unwind information once
   supported.
6. **Object/link tests:** parse COFF/ELF headers, section alignment, symbols,
   visibility, relocations, imports, unresolved-symbol diagnostics, and
   linker invocation. Use `dumpbin`/`objdump`/`readelf`/`file` for independent
   validation.
7. **Runtime/GC:** root-stack balance, exceptions, shutdown, managed
   strings/arrays/structs/closures, closure capture roots under forced GC,
   nested references/cycles, and runtime ABI version mismatch.
8. **Parity:** run the same source behavior on interpreter and every backend
   that claims support; test unsupported cases as deliberate diagnostics.
9. **Scale:** generated large programs with many blocks/functions, long
   branches/calls, high register pressure, deep recursion, and large data
   sections; assert compile success/failure diagnostics and deterministic
   output.

Each Windows/Linux CI job must build and execute its own native tests. A
Windows-only test run does not certify Linux behavior.

### 14.2 Benchmarks

Track, by target and feature set:

- Frontend, optimization, instruction-selection, allocation, object-writing,
  and total compilation time.
- Executable startup and steady-state runtime.
- Text/data size and total executable size.
- Virtual-register count, peak live values, spill/reload count, frame size,
  and saved-register count.
- Bytes/instructions emitted per source function and fixup counts.
- Runtime/GC allocations and root-scan cost for managed workloads.

Use stable representative programs (arithmetic, branches, calls, recursion,
arrays/strings where supported, closures, and large source modules). Record
compiler revision, target/ABI, build mode, CPU/OS, and runtime version. Keep
correctness tests separate from performance thresholds; never trade away
parity or ABI correctness to improve a benchmark.

## 15. Phased implementation roadmap

| Stage | Objective and existing components | New work / dependencies | Tests and completion criteria | Platform notes |
|---|---|---|---|---|
| 0. Capability baseline | Preserve current `X64CodeGenerator`, PE/ELF writers, runtime and integration tests | Publish source-derived feature matrix; expose target/ABI in diagnostics; add CI jobs for both OS targets | Each claimed feature has an executable parity test or an expected unsupported diagnostic; both host builds report target and runtime | No cross-target claims until host CI validates them |
| 1. ABI correctness gate | Review `prepareFunction`, register maps, prologue/epilogue, unwind emission | Fix Windows nonvolatile XMM preservation or prohibit those allocations; document all fixed/caller/callee-save registers | ABI harness verifies stack alignment, saved registers, argument registers, recursion and unwind behavior | Separate Windows and System V suites |
| 2. Target specification and ABI lowering | Refactor existing `windowsAbi_` branches incrementally; preserve `systemvArgumentLocations` and Windows rules | Add explicit target/ABI data model and typed runtime-call signatures; no full rewrite | Unit tests assert call locations and frame requirements independent of code emission | Windows x64 and SysV are separate implementations under one interface |
| 3. Machine IR boundary | Keep source IR, verifier, optimizer and existing lowering as reference | Add machine blocks, virtual registers/classes, call constraints, machine verifier, source locations; initially lower stack-only | Differential tests compare old and new paths; machine verifier catches malformed lowering | Shared core representation, target-specific ABI metadata |
| 4. Correct allocation and frame layout | Retain liveness where valid; replace lexical named intervals gradually | CFG-correct machine liveness, allocation with fixed/call-clobbered registers, spill rewriting, frame objects, save/restore tracking | Stress tests, callee-save sentinels, stack alignment and deterministic allocation pass on each ABI | Frame/unwind encoding remains per-platform |
| 5. Encoder and fixup model | Retain existing byte buffer and known-working encodings | Integrate a single encoder; define typed local/data/import/symbol relocations and range validation | Encoding golden tests and independent disassembly checks cover every instruction selected | x86-64 shared encodings; relocation semantics differ by object format |
| 6. Relocatable objects and linker driver | Reuse `NativeImage` concepts and PE/ELF writers as executable paths | Add section/symbol/relocation model; COFF `.obj` then ELF `.o`; controlled platform linker driver | Inspect object sections/symbols/relocations; link multi-object Z+ programs and system libraries | Implement and validate each format independently |
| 7. Runtime ABI and managed roots | Retain working Windows managed runtime and separate Linux input runtime | Version ABI; define portable scalar/handle/error/root contracts; implement Linux managed runtime only when specified | ABI version tests, GC stress through calls/closures, shutdown/error tests on all supported targets | Do not advertise Linux aggregate/closure parity until runtime and tests exist |
| 8. Debug and measured optimization | Retain verified IR optimization; add no speculative transformations | Source map through machine IR; CodeView/DWARF; then measured machine peepholes and later loop work | Debugger smoke tests, optimization differential tests, reproducible benchmarks | Debug/object format handling is platform-specific |

Stages 0 and 1 are prerequisites for safely expanding current functionality.
Stages 2-6 establish the maintainable compiler pipeline. Runtime parity and
debug information can proceed once the interfaces they depend on are stable.
Do not begin with a new allocator or a wholesale backend rewrite.

## 16. Architectural risks and unresolved decisions

1. **Windows ABI register preservation:** resolve XMM6-XMM11 use before
   treating native calls as generally ABI-safe.
2. **Target selection:** decide whether initial cross-compilation is required.
   Current public generation is host-selected; adding a target API affects
   CLI, runtime discovery, tests, and build packaging.
3. **Object writer versus linker scope:** decide whether the first release
   supports only linker-produced executables from Z+ objects or also a
   self-owned final linker. Platform linkers may resolve OS libraries without
   outsourcing Z+ code generation.
4. **Function/closure ABI:** define whether function values are handles,
   code/environment pairs, or another stable callable representation. Current
   Windows function-index dispatch and restricted closure scopes are not a
   general cross-platform closure ABI.
5. **Optional/aggregate layout:** define null/presence representation,
   payload alignment, calling convention, equality, GC scanning, and nested
   aggregate rules before broad native optional claims.
6. **GC stack maps:** choose between conservative masked frame slots and
   precise safepoint maps. Any design must root live managed values in
   registers/spills at every collecting call.
7. **Runtime ABI/versioning:** define symbol ownership, error propagation,
   process-global state/threading, and runtime deployment compatibility.
8. **C interoperability:** determine supported external declarations,
   aggregate ABI, callbacks, varargs, imports/exports, and symbol visibility.
   Today external language functions are rejected by native generation.
9. **Integer model:** define whether future integer types are separate from
   IEEE-double `number`, including overflow, conversion, and ABI rules.
10. **Source/debug information:** choose stable source-location mapping and
    platform debug formats after object sections and symbols exist.
11. **Supported Linux environments:** specify glibc/musl policy and runtime
    build/deployment expectations. The ELF writer probes common interpreter
    paths and rejects unsupported import libraries.
12. **Validation matrix:** distinguish tested-on-host, source-inspected, and
    cross-target-generated claims. This audit was performed on Windows and did
    not execute Linux binaries.

## 17. Audit conclusion

Keep the current native backend as a working reference implementation. The
direct emitter and executable writers are valuable evidence that Z+ already
owns code generation, PE/ELF layout, fixups, and runtime integration.
Do not discard them or replace them with a compiler framework.

The first correctness priority is ABI preservation and automated
Windows/System V conformance. The first architecture priority is a target
description and explicit machine-IR boundary. The first toolchain priority is
a general section/symbol/relocation model and relocatable COFF/ELF output.
Only after these boundaries are tested should Z+ broaden runtime parity,
closures, optionals, debug information, or machine-level optimization.

The current backend is a credible original x86-64 executable generator with
meaningful tested subsets; it is not yet a complete, portable native compiler
toolchain.
