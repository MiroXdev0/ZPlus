# Z+ Native Backend Architecture

This document describes the native backend **implemented in the current
repository**. The historical audit remains in
`NATIVE_BACKEND_ARCHITECTURE_AUDIT.md`. This file does not describe unimplemented
design work as completed.

## Current Windows x64 capability

Windows x64 native support now includes typed pointer loads/stores and
addressing, local native-layout aggregates and their by-value calls/returns,
MSVC C aggregate interop, cross-object ABI metadata checks, and liveness-based
managed-GC roots. These features have executable tests, including separately
compiled C/Z+ objects. The interpreter supports native-layout aggregate locals
through its own tracked storage and pointer-provenance model.

This is active, incomplete backend work—not full interpreter parity. In
particular, native-layout globals and native-layout aggregates containing
managed-reference fields remain unsupported; closure and optional-type
lowering is restricted; and native raw-pointer lifetime and bounds are not
generally checked. The latest recorded Windows Debug CTest run passed **68/68
tests** in **988.00 seconds**. Linux paths and tests are not claimed as
verified by that Windows run.

## Implemented pipeline

The current source-to-native path is:

```text
source
  -> parser and semantic analysis
  -> typed IR
  -> verified and optimized copy of typed IR
  -> machine-IR lowering and machine verifier
  -> existing x86-64 lowering/emission path
  -> NativeImage
  -> PE or ELF executable

source
  -> existing native lowering
  -> selected COFF or ELF object writer
  -> relocatable .obj or .o section image
```

The machine-IR lowering and verifier are a new validation boundary, but machine
IR instructions are not yet the sole source for the active byte emitter.
The active executable path remains the existing direct `X64CodeGenerator`.

## Target model

`compiler/backend/native/NativeTarget.hpp` defines:

- Architecture: x86-64
- Operating system: Windows or Linux
- Object format: COFF or ELF
- Executable format: PE or ELF
- Calling convention: Microsoft x64 or System V AMD64
- Runtime target: Windows managed runtime or Linux input runtime
- Pointer size, alignment, stack alignment, shadow space, and red-zone policy

The default target is selected from the host. `zp build` accepts:

```text
--target windows-x86-64
--target linux-x86-64
--emit-obj
```

Cross-platform executable generation is deliberately disabled. Object output
uses the selected target, while executable output requires the selected target
to match the host.

## ABI model

`NativeTarget.cpp` contains separate register-policy sets for Microsoft x64
and System V AMD64. The Windows policy explicitly lists XMM6-XMM15 as
callee-saved. The active named-numeric XMM allocator disables Windows named
XMM allocation entirely; only stack slots and short-lived volatile temporaries
remain. This avoids all XMM6-XMM15 callee-saved risk. The named allocator can
continue to use XMM6-XMM11 for System V, whose floating registers are
caller-saved.

The existing generator continues to implement Windows RCX/RDX/R8/R9,
four-position floating-point argument placement, 32-byte shadow space,
stack-passed arguments, and System V independent integer/floating register
sequences and stack overflow arguments.

Windows x64 aggregate parameters and returns use layout-based ABI
classification, including indirect passing/hidden return storage where
required. An independently compiled MSVC C fixture exercises aggregate sizes,
packed and explicitly aligned structs, fixed-array fields, nesting, callbacks,
and mixed argument positions. This verifies the covered Windows cases; it does
not imply support for C varargs or arbitrary C declarations.

Machine allocation and frame APIs are now implemented as independently
tested phases, but the active byte emitter has not yet replaced all of its
lexical allocator/frame decisions.

## Machine IR

`MachineIR.hpp/.cpp` defines machine functions, basic blocks, instructions,
virtual/physical/symbol/block operands, stack-slot operands, machine
terminators, and relocation-kind metadata.

The verifier checks:

- Valid target pointer size
- Empty/duplicate function names
- Empty/duplicate block labels
- Missing blocks
- Calls with targets
- Indirect call register targets
- Invalid operands
- Virtual-register names
- Stack-slot bounds
- Unknown branch labels
- Instructions following terminators
- Missing terminators on the last block

Before direct native lowering, `generateX64` lowers a verified IR copy into
this machine-IR representation and verifies it. This is a real boundary, but
the machine IR does not yet replace source-IR lowering for all instructions or
feed register allocation and encoding directly.

## Register allocation status

A machine allocation API now exists and is exercised by ABI tests:

- Virtual integer/floating-point classes
- Deterministic physical-register assignment
- Target ABI callee-saved register avoidance
- Spill-slot indexing

Current executable allocation remains incremental:

- Source IR liveness is used for block and instruction live sets.
- Short-lived numeric temporaries and named numerics use limited XMM interval
  allocation.
- Values live across blocks/calls and managed values do not receive a general
  machine-register allocation pass.
- Remaining values use stack slots.
- Windows allocation no longer includes XMM6-XMM15 in the named allocator.

The implementation is therefore safer for this specific Windows XMM issue,
but it is not a complete general CFG register allocator.

## Frame construction status

An explicit `NativeFrame` model calculates local/spill/saved-register/outgoing
shadow-space requirements and aligned frame size. The existing generator's
frame layout is still generated inside `X64CodeGenerator.cpp`. Windows frames
include shadow/outgoing call space and RBP unwind records. System V frames
use the existing stack-argument and alignment logic. The frame layout is not
yet represented as an independent machine-IR frame object.

## Encoder status

`X64Encoder.hpp/.cpp` is a dedicated Z+ encoder for common register and
relative-branch operations. It emits REX, ModRM, 32/64-bit immediates, RET,
NOP, calls, jumps, and rel32 fixups. Exact-byte unit tests cover representative
encoding and fixup behavior.

Active direct-call, conditional/unconditional branch, and rel32 patch emission
now use `X64Encoder`. The remaining instruction helpers in
`X64CodeGenerator.cpp` are still emitted directly by that legacy generator
and require incremental migration.

## Object-file status

The format-neutral `ObjectFile` model is implemented in
`ObjectFile.hpp/.cpp`. It supports text/data/read-only sections, alignment,
symbols, and relocation metadata types.

The COFF AMD64 and ELF64 `.obj`/`.o` writers emit:

- COFF AMD64 headers and section headers
- ELF64 relocatable ELF headers and section/section-name tables

They emit symbols and relocation records from the format-neutral object model.
Object-mode external calls use direct `rel32` call relocations; the direct PE
executable path continues to use its import-address-table calls. COFF
section-relative data addends are stored in the relocation field. ELF
PC-relative and absolute addends are emitted in `.rela.*` entries. Function
symbols carry their emitted `.text` offsets and sizes; ELF local symbols
precede global symbols as required by the ELF symbol-table metadata.

Windows COFF object linking and runtime-dependent execution have been tested.
On Kali Linux x86-64, ELF object serialization is inspected with `readelf` and
`objdump`; `zp link` links multiple objects with `__zplus_entry`, and the
resulting executable runs. Cross-object source-level named global data is
unsupported.

Windows COFF objects also carry `.zpabi` metadata for struct layouts and
function signatures. `zp link` validates available Z+ metadata across objects,
including matching imported/exported signatures and conflicting layouts.
Objects without `.zpabi`, such as ordinary C objects, remain linkable; their
ABI must be declared correctly by the Z+ caller. Foreign function and struct
declarations can specify a different external symbol name with `as
"symbol"`; see the [syntax reference](./syntax.md).

## Linking status

`zp link` invokes a platform linker and reports missing objects and linker
failures. Windows COFF cross-object references to multiple functions and a
runtime-dependent executable have passed link-and-run tests. ELF64 object
linking and execution pass through the public `zp link` command with GNU `ld`.
LLD is not yet tested.

## Runtime ABI status

The native/runtime contract is still implemented by direct helper names and
platform branches in `X64CodeGenerator.cpp` and runtime DLL/SO exports.
Windows linked-object output calls the real runtime through linker-resolved
function symbols, and the shared entry path performs the same exception/root
setup and runtime shutdown as direct generation. Broader runtime coverage,
including closures, optional aggregate layouts, and graphics/native runtime
operations, remains incomplete. Windows managed frames use liveness-derived
typed root masks at safepoints; foreign code can retain roots with either the
legacy LIFO API or tokenized registrations. See
[`NATIVE_RUNTIME_ABI.md`](./NATIVE_RUNTIME_ABI.md) and
[`NATIVE_GC_ROOTS.md`](./NATIVE_GC_ROOTS.md).

## Raw pointer and memory status

Pointer types accept prefix and suffix stars (`*number`, `number*`, `**int`,
`int**`). Typed pointer size and alignment come from `MemoryLayoutCalculator`.
The semantic analyzer and typed IR support unsafe address-of/dereference,
pointer equality, pointer casts, pointer arithmetic, and pointer indexing.
Pointer arithmetic scales by the verified pointee layout. Native layout
structs and fixed arrays have layout calculations used by pointer indexing and
field-offset lowering.

The direct x86-64 emitter handles typed scalar loads and stores, including
one-byte booleans, integer widths, binary64 numbers, and pointer-sized values.
`pointer_boolean_store.zp` checks that writing a boolean through a pointer does
not overwrite the following byte. Raw allocation and memory-copy intrinsics
are covered by `raw_allocation.zp` and `lowlevel_memory_intrinsics.zp`.
`pointer_dereference.zp`, `pointer_arithmetic.zp`, and `aggregate_layout.zp`
cover nested pointers, null, casts, comparisons, pointer indexing, native
struct fields, and nested fixed arrays. The Windows native versions of these
fixtures ran in the current validation pass. The generic-language CTest also
schedules the pointer and aggregate fixtures for native execution on Linux;
that branch was not executable on this Windows host.
`pointer_address_lvalues.zp` exercises address-taking for a field reached
through a native-layout struct pointer and an element reached through a typed
pointer. `native_aggregate_copy.zp` covers pointer-backed struct, nested struct,
fixed-array field, and pointer-to-pointer copies; managed arrays of structs
remain managed and retain bounds-checked indexing. Aggregate copies use the
target layout size and lower to the overlap-safe `__zp_memmove` operation. The
native emitter uses byte-copy instructions, so these copies also work for
unaligned addresses. Windows x64 memory intrinsics preserve RDI and RSI.

Native-layout structs can now be constructed and stored as local native values.
The emitter gives each local an aligned stack buffer and keeps its address in a
pointer slot; assignment copies the complete layout with `__zp_memmove`. Field
access, nested native structs, fixed-array fields, pointer fields, address-taking
of locals and fields, and aggregate loads through typed pointers use that same
storage representation. `native_aggregate_local_values.zp` exercises these
interactions and passed on Windows x64.

The interpreter also represents native-layout locals with tracked byte
storage, preserving reads and writes through compiler-generated addresses
within the storage lifetime. Native-layout globals remain unsupported.
Native-layout aggregate parameters and returns are supported for the tested
Windows ABI cases. Unsupported standalone aggregate IR loads/stores may still
be rejected; supported source-level aggregate copies lower to overlap-safe
memory copies.

Taking the address of a local managed struct variable yields a pointer to its
local slot and supports aliasing that variable. Managed arrays accessed through
a pointer to their local slot continue through managed `Index` operations and
retain bounds checks; array elements are not exposed as raw pointers because
managed array storage is not a stable native byte buffer. The native backend
supports address-taking for local native-layout aggregates and their fields;
managed object field addresses remain unsupported. The interpreter can copy
raw aggregate bytes through its tracked allocation table and handles
overlapping regions, and tracks provenance for native aggregate local storage.
It rejects dereferences of computed, converted, or integer-derived pointers
when provenance cannot be established.
Native raw-pointer bounds and lifetime remain unchecked at runtime and require
`unsafe`. Linux execution was unavailable on this Windows host because WSL
could not start.

## Closure and optional status

Windows x64 retains restricted closure support: named functions and supported
root-scope closures execute, while nested-scope closure creation and returned
closures are rejected. Linux closure creation is rejected. Optional types remain only
partially implemented in native lowering; aggregate optional layouts, coalescing,
and unwrapping are not a complete native representation.

## Current limitations

- No general graph-coloring or machine-level linear-scan allocator
- No explicit frame-object stage
- No complete machine-IR instruction selection for the active emitter
- No cross-object source-level named global data
- No in-compiler linker; `zp link` delegates to platform linkers
- No CodeView or DWARF output
- No cross-target executable generation
- Linux closures and optional aggregate layouts are unsupported
- Managed-reference fields inside native-layout aggregates are rejected by
  precise-GC classification
- Asynchronous callbacks and concurrent native collection/root registration
  are unsupported
- Native-layout globals are unsupported

