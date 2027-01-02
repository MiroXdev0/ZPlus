# Z+ Native Runtime ABI

This document records the runtime ABI currently visible in source. It is an
implementation description, not a proposal for a new ABI.

Windows paths are exercised in this checkout. Linux ABI exports and native
integration fixtures are present in source, but this Windows session has not
run them on Linux; do not treat source presence as Linux runtime verification.

## ABI version

There is no separately versioned native runtime ABI yet. Compiler and runtime
exports are coupled by shared C-linkage names and generated call paths.

## Platform exports

### Windows x64

Generated PE executables import:

- `KERNEL32.dll` for process output and exit operations
- `zgraphics_runtime.dll` for managed values, graphics, strings, arrays,
  structs, closures, and memory APIs
- `zaudio_runtime.dll`
- `zphysics_runtime.dll`
- `zplus_input_runtime.dll`
- `sqlite3.dll` when the native graphics runtime requires SQLite

COFF objects emit direct function calls with `REL32` relocations instead of
using the PE image's import-address-table call encoding. Runtime-linked
objects must be linked against the relevant Windows import libraries. The
runtime object integration test links two Z+ objects and calls
`zpg_numberText` and `zpg_stringData` through the real graphics-runtime import
library from a function in the provider object.

### Linux x86-64

Generated ELF executables can import:

- `libzaudio_runtime.so`
- `libzphysics_runtime.so`
- `libzplus_input_runtime.so`

The Linux input runtime currently exports the native input/exception ABI,
managed string formatting/concatenation/comparison, managed array and struct
operations, memory statistics/collection/threshold controls, SQLite operations,
numeric `zp.collections` operations, and all `zp.json` operations.
The Linux managed value representation uses stable C-string pointers for
strings and runtime-owned pointers for arrays and structs; it is not the
Windows tagged-handle representation. `zpi_push_roots_masked` tracks these
objects across collections. Closures and the full Windows managed graphics
runtime are not implemented on Linux. The ELF writer rejects other unsupported
runtime libraries.

## Scalar representation

Z+ `number` values are 64-bit IEEE-754 doubles in native scalar slots.
Booleans are native integer values in 64-bit slots, typically 0 or 1.
Null is lowered to integer zero in the current primitive path.

The source-level optional representation is not yet implemented as a uniform
machine-level tagged payload for every optional type.

## Managed handles

Windows native managed values use 64-bit tagged handles in
`runtime/graphics/NativeApi.cpp`:

| Tag | Managed object |
|---|---|
| 1 | String |
| 2 | Array |
| 3 | Struct |
| 4 | Closure |

Pointers are aligned and clear the low three tag bits. The runtime validates
handles against live ownership tables before marking or dereferencing them.

Arrays, structs, closures, and dynamically produced strings belong to the
Windows managed runtime heap. Ordinary native numeric and boolean values remain
unmanaged 64-bit slots.

## GC roots

Windows generated functions register a stack-slot range with
`zpg_pushRootsMasked` for the managed frame lifetime and pop it on return.
Before collection-capable safepoints, IR liveness updates the frame's typed
mask to describe live managed homes and supported pointer chains. Managed
references stay in home slots across calls; dead managed slots are cleared.
Runtime helpers that retain input handles across allocation use temporary
roots. The Windows collector is non-moving, so roots do not need pointer
updates after marking.

This is precise safepoint root tracking for supported native locations, not a
general register map. Managed references held only in untracked foreign memory
must use the foreign root APIs; arbitrary integers and raw pointers are never
treated as managed roots. Managed-reference fields inside native-layout
aggregates and other root layouts the compiler cannot classify are rejected.
See [`NATIVE_GC_ROOTS.md`](./NATIVE_GC_ROOTS.md) for the safepoint, pointer
provenance, tokenized registration, and lifetime contracts.

Linux collection currently traces managed strings, arrays, and structs through
root slots and nested array/struct fields. It is not a precise stack-map
collector and does not support closures.

## Closure representation

The Windows runtime closure handle points to an owned
`ManagedNativeClosure` containing:

- A module function index
- An ordered list of captured 64-bit values
- Managed-object metadata used by the collector

The native generator:

- Creates the closure through `zpg_closureCreate`
- Queries `zpg_isClosure`
- Reads `zpg_closureFunctionIndex`
- Reads captures through `zpg_closureCapture`
- Dispatches to a generated function in the module

Captures are snapshot-by-value in the current language/runtime behavior.
Escaping closures are heap-owned. Windows nested-scope closure creation and
function-returning closures are rejected. Linux closure creation is rejected.

## Arrays and structs

Windows array elements and struct fields are stored as 64-bit handles/values
and traced by the managed heap. Nested managed references are followed
through arrays and struct fields.

Native array construction and mutation install temporary roots around runtime
calls that may collect. Linux supports array creation, indexing, assignment,
length, push/pop/clear/insert/remove/contains, and struct creation/member
access/type checks. Linux native integration tests cover nested arrays, string
elements, numeric mutation, collection tracing, and struct type checks. Linux
does not yet implement closures or the complete managed-memory tuning and
statistics interface.

## Exceptions

Native Z+ exception propagation uses a platform runtime exception slot.
Windows uses `zpg_setExceptionSlot`; Linux input exceptions use
`zpi_set_exception_slot`. The generated entry stub checks the pending
exception slot after initialization and generated calls.

Windows OS unwinding is separate and uses PE `.pdata`/`.xdata` metadata.

## Initialization and shutdown

Direct PE entry code initializes runtime exception state and module globals,
calls the selected entry function, prints uncaught exceptions, shuts down
managed/runtime state, and exits. Object mode now uses the same generated
entry lifecycle and resolves external calls through COFF/ELF relocations.
Windows object entry and the numeric-output runtime path are tested. Global
managed-root behavior and the full set of runtime exports are not yet covered
by object-link tests.

The runtime ABI must eventually expose stable initialization, shutdown,
handle, root, and exception signatures from one shared declaration source.
