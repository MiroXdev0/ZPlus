# Managed and raw memory

Z+ uses value ownership for scalars and ordinary interpreter strings, and
tracing heaps for mutable objects and managed strings. Programs do not manually
free managed values.

```zp
use zp.memory.management

fn main(): void {
    let name = "Z+" + " language"
    let numbers: number[] = [10, 20, 30]

    say(name)
    say(numbers)
    say(memory.heapUsed())
    say(memory.heapObjects())

    memory.collect()
    say(memory.collectionCount())
}
```

`use zp.memory.management` resolves the standard module without a source-file
path. Its default module name is `zp.memory`.

## Public API

| Function | Behavior |
|---|---|
| `memory.heapUsed() -> number` | Estimated bytes held by currently managed objects. |
| `memory.heapObjects() -> number` | Number of live managed arrays, strings, structs, and closures. |
| `memory.collect()` | Runs a tracing collection immediately. |
| `memory.collectionCount() -> number` | Completed collection cycles in this execution. |
| `memory.setThreshold(bytes: number)` | Sets the minimum automatic collection threshold. Requires an integer from 1024 through 1099511627776. |

`heapUsed()` counts managed object headers and payload capacities. It excludes
collector bookkeeping, native stack/global storage, static string literals,
and ordinary interpreter strings that remain owned by C++ value semantics. It
is an estimate, not a process-wide memory measurement.

## Interpreter ownership and collection

The interpreter's per-execution heap owns arrays, strings produced by runtime
operations, struct/class instances, and closures. A closure retains its
captured values by value; the collector traces managed values held by its
capture list. `RuntimeValue` stores numbers,
booleans, and ordinary `std::string` values directly; references to managed
objects are non-owning handles into that heap. Arrays and records therefore
keep identity when copied or passed to functions, while ordinary strings keep
value semantics. The heap is destroyed when `Runtime::execute()` returns.

Managed array buffers grow geometrically. `pop`, `remove`, and `clear` reduce
logical length and release removed references, while retaining capacity for
reuse. The initial automatic collection threshold is 64 KiB. When managed
bytes reach the threshold, collection runs before a later managed allocation.
After collection, the next threshold adapts to the live heap;
`setThreshold()` sets its minimum.

The interpreter collector is non-moving mark-and-sweep. It scans module/global
environments, active function and block environments, inline runtime slots,
deferred-operation roots, and explicit temporary roots used while building
compound values. It follows references through arrays and struct fields, so
nested values and cycles remain alive while reachable and unreachable cycles
are reclaimable. If allocating the mark worklist fails, marks are cleared and
sweeping is skipped. Managed-byte counters are committed only after ownership
containers accept a new object; array capacity growth is prepared before the
existing buffer is replaced.

The collector does not provide deterministic finalization or manual freeing.
All managed objects still live at program exit are released with the heap.

## Raw allocation

Raw memory is separate from the tracing heap and requires explicit ownership.
The `zp.memory.management` module exposes these hosted APIs:

| Function | Signature | Behavior |
|---|---|---|
| `rawAllocate` | `(size: usize) -> u8*` | Allocates `size` bytes. |
| `rawAllocateAs<T>` | `(size: usize) -> T*` | Allocates bytes and converts the result to `T*`. |
| `rawDeallocate` | `(pointer: u8*) -> void` | Releases a live raw allocation. |
| `rawDeallocateAs<T>` | `(pointer: T*) -> void` | Typed wrapper for deallocation. |
| `rawReallocate` | `(pointer: u8*, size: usize) -> u8*` | Resizes a live allocation. |
| `rawAllocateAligned` | `(alignment: usize, size: usize) -> u8*` | Allocates with power-of-two alignment. |

These APIs use `__zp_raw_alloc`, `__zp_raw_free`, `__zp_raw_realloc`, and
`__zp_raw_aligned_alloc` inside `unsafe` wrappers. Zero-size allocation
returns null. Allocation failure returns null. Freeing null is a no-op;
reallocating null allocates, and reallocating to zero frees and returns null.
Only free a live pointer returned by this allocator, and do not free it more
than once. Reallocation preserves the original allocation's alignment.
Check for null before dereferencing. Windows and Linux runtime implementations
exist for hosted native allocation; only Windows was verified in this session.
The interpreter uses bounds-checked owned byte storage. Hosted allocation is
unavailable in freestanding builds.

For freestanding code, `zp.memory.region` provides a caller-buffer allocator.
`regionAllocate(base, capacity, cursor, size, alignment)` returns null on
invalid alignment, arithmetic overflow, or exhaustion without changing the
cursor. `regionDeallocate(base, capacity, cursor, pointer)` only releases the
most recent allocation (LIFO). The caller owns the backing memory and cursor.
This allocator needs no hosted runtime and is covered by interpreter and
freestanding object tests.

## Native support and limitations

Windows x64 native programs use a separate non-moving mark-and-sweep heap for
arrays, structs, closures, and dynamically produced strings. These are tagged
64-bit handles backed by runtime-owned objects; scalar values remain encoded in
64-bit slots. Closure objects retain an ordered copy of their captures, and
the collector traces managed handles stored there. Generated functions
register their local slot ranges with a per-slot managed-value mask, and the
module registers a similarly masked global range. The compiler clears managed
local slots after their final IR use. This is not a per-instruction stack map;
unknown native values are conservatively treated as managed. The runtime
validates each decoded handle against its ownership table before marking it and
never scans arbitrary process memory.
Array/struct construction and array mutation install temporary roots across
operations that may collect. Native standard-library builders root temporary
strings until their containing array is allocated. Shutdown clears the native heaps.
Executables using managed values require `zgraphics_runtime.dll` beside the
executable; `zp build` packages it. Native closures are supported only in
function/root scopes; creation in nested scopes and returning a closure from a
function are rejected by the Windows backend. Linux native closure support is
not implemented.

The interpreter and Windows x64 backend support arrays, structs, nested values,
indexed reads/writes, `length`, `push`, `pop`, `clear`, `insert`, `remove`, and
`contains`; aliases, function arguments/returns, and globals retain the same
mutable object. `pop` and `remove` return the removed element. `contains`
compares primitive values and strings by value and nested arrays by identity.
Invalid indices, insertion positions, and empty-array pops produce runtime
errors. Linux native source and CTest paths also include managed arrays,
structs, strings, JSON, and selected memory operations, but this Windows
session has not executed them on Linux; consult [BACKEND.md](./BACKEND.md) for
the verified platform boundary. The Linux input runtime retains strings
returned through `zpi_read` until runtime shutdown. The compiler also exposes
experimental typed raw pointers for scalar values, separate from managed
objects. Those pointers do not provide manual allocation/deallocation,
custom allocators, aggregate layout guarantees, or deterministic finalizers;
see [FREESTANDING.md](./FREESTANDING.md).
