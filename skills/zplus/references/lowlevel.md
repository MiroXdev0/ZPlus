# Low-level Z+: pointers, layouts, memory, atomics, and interrupts

## Pointers and native layouts

Raw pointer operations require `unsafe { ... }`. A typed pointer uses `T*`;
`&value`, `*pointer`, pointer indexing, arithmetic, and `ptrCast<T>(value)` are
supported. Arithmetic scales by the pointee size, and subtraction of matching
pointer types returns an element distance. Native x86-64 supports scalar
pointers, pointer-to-pointer values, and pointers to native-layout structs.
Interpreter pointers can access live raw allocations as byte-addressed memory;
local runtime slots only permit exact-slot scalar reads and writes. Invalid,
expired, computed local-slot, reinterpreted slot, and out-of-bounds raw
addresses produce diagnostics. Native code cannot validate mapping, lifetime,
or alignment.

Use `struct Name native { ... } end struct` for C-style field layout.
`packed` removes natural field padding; `align(N)` sets aggregate alignment;
`field: Type align(N)` sets a field's minimum alignment. Layout queries are
compile-time calls: `sizeof<T>()`, `alignof<T>()`, and
`offsetof<T>("field")`. They support primitives, pointers, fixed arrays,
nested native structs, and pointer-sized types. Invalid alignment, recursive
by-value layouts, and size overflow are rejected. Natural and trailing
padding follow the centralized calculator in `compiler/ir/MemoryLayout.hpp`.

Native-layout structs work through pointers, including nested fields and
arrays of structs. Aggregate pointer arithmetic uses the calculated size.
Aggregate values cannot currently be constructed, passed, returned, or
assigned by value; the compiler diagnoses these cases. Indirect function
pointer calls and a complete C aggregate ABI are not implemented.

## Raw memory

The compiler intrinsics are `__zp_raw_alloc(size)`,
`__zp_raw_free(pointer)`, `__zp_raw_realloc(pointer, size)`, and
`__zp_raw_aligned_alloc(alignment, size)`. They return/accept typed pointers
and require `unsafe`. Size and alignment use `usize`; zero-sized allocation
returns null, allocation failure returns null, freeing null is a no-op,
reallocating null allocates, and reallocating to zero frees and returns null.
Free only pointers returned by these allocation functions and free each live
allocation once. `zp.memory.management` provides raw and typed convenience
wrappers. Hosted allocation has Windows and Linux runtime implementations;
only Windows is verified in this session. The interpreter owns checked byte
buffers. Hosted allocation is rejected for freestanding output.

`zp.memory.region` provides `regionAllocate(base, capacity, cursor, size,
alignment)` and LIFO-only `regionDeallocate(base, capacity, cursor, pointer)`
for a caller-provided region. It uses no operating system or libc APIs; a
failed allocation returns null and leaves the cursor unchanged. The caller
owns the backing region and cursor.

Memory intrinsics require `unsafe`: `__zp_memcpy(destination, source,
byteCount)`, `__zp_memmove`, `__zp_memset(destination, byte, byteCount)`, and
`__zp_memcmp`. They use byte addresses and return `usize` except `memcmp`,
which returns `i32`. Interpreter accesses check allocation/slot bounds.

## Atomics

Atomic intrinsics currently operate on aligned `u64` memory. The families are
load, store, exchange, fetch add/sub/and/or/xor, compare-exchange, and fences.
Order arguments are literal integers: 0 relaxed, 1 acquire, 2 release,
3 acquire-release, 4 sequentially consistent. Invalid load, store, and CAS
order combinations are rejected. The x86-64 backend uses sequentially
consistent-or-stronger lowering for all accepted orders. The interpreter
executes operations serially and does not model concurrent threads.

## Interrupt handlers

`interrupt fn handler(): void { ... } end fn` declares an unnumbered handler
without an error-code argument. `interrupt(14) fn pageFault(errorCode: u64):
void { ... } end fn` binds a handler to an IDT vector. x86-64 vectors 8,
10–14, 17, 21, 29, and 30 require one `u64` error-code argument; other
vectors must not take one. Duplicate vectors and mismatched signatures are
rejected. This
declaration is supported only for the `x86_64-freestanding` native target;
hosted targets reject it. Generated code saves general purpose and FXSAVE
x87/SSE state, aligns the temporary stack, and returns with `iretq`. A
hardware-error-code handler discards that code before `iretq`. The program
must install the IDT and use the correct signature for each vector. AVX state
preservation, IDT setup, and general exception dispatch are unsupported.
Handlers cannot call ordinary functions, allocate managed values, use
exceptions, or depend on the hosted runtime. `__zp_cli` and `__zp_sti` are
privileged instructions, not handler declarations. Object-file tests inspect
generated code; tests do not execute privileged instructions.
