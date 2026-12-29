# Z+ freestanding development

Z+ has an experimental `x86_64-freestanding` ELF target. Compile an object
without the hosted Z+ runtime:

```bash
zp build kernel.zp --target x86_64-freestanding --emit-obj -o kernel.o
```

Link multiple Z+, C, or assembly objects into a static ELF executable with an
installed GNU `ld` or LLVM `ld.lld`:

```bash
cc -ffreestanding -fno-stack-protector -c support.c -o support.o
cc -c startup.S -o startup.o
zp link kernel.o support.o startup.o \
  --target x86_64-freestanding \
  --entry _start \
  --linker gnu \
  --linker-script kernel.ld \
  --library-path ./lib \
  --library ./lib/libsupport.a \
  --linker-arg --build-id=none \
  -o kernel.elf
```

`--linker` accepts `gnu`, `lld`, or a linker executable path. Windows searches
`PATH` for LLVM `ld.lld` by default; GNU `ld` must be explicitly selected and
must support ELF64. Linux defaults to GNU `ld`. `--library` takes an object or archive path, and repeatable
`--library-path` adds a linker search directory. `--linker-arg` forwards one
argument to the linker. The compiler does not add a hosted startup object,
libc, or Z+ runtime to this link.

An entry symbol can be supplied without a script using `--entry`. A Z+
function is a valid entry only when its stack and return behavior match the
environment that transfers control to it. Kernel and bootloader entry code
usually needs an external startup object to establish the required stack and
machine state. ELF object generation and linking do not constitute a boot
test. Windows-hosted generation of ELF does not verify Linux execution.

## Target and runtime boundary

The repository defines Windows x64 hosted, Linux x64 hosted, and experimental
x86-64 freestanding targets. The freestanding target uses ELF64 and the System
V AMD64 integer calling convention. It omits libc, the Windows API, hosted Z+
runtime initialization, and hosted OS services. `--nostdlib` makes the
linking intent explicit. `--no-stack-protector` is available for toolchains
without the hosted stack-check runtime.

Freestanding code can use compiler-generated scalar operations, typed
pointers in `unsafe` blocks, native-layout structs through pointers, layout
queries, memory intrinsics, u64 atomics, volatile load/store, memory fences,
port I/O, TLB operations, timestamp reads, and privileged CPU intrinsics
described below. The caller-buffer region allocator is runtime-independent.
Hosted allocation, managed strings/arrays/closures, exceptions, and hosted
standard-library services are not provided as runtime facilities. A source
module may still compile if its used functions do not require those facilities.

Use `int` for signed 64-bit integers, `number` for IEEE-754 binary64, and
`i8/i16/i32/i64`, `u8/u16/u32/u64`, `isize`, and `usize` for fixed or
pointer-sized integer operations. On the x86-64 target, `isize` and `usize`
are 64 bits. Integer literals in typed contexts are range-checked and integer
arithmetic uses the declared width. Keep integer and floating-point values
distinct; mixed arithmetic promotes to `number`.

## Aggregate layouts

Native memory records use the `native` modifier and are accessed through
pointers. Compile-time layout queries are `sizeof<T>()`, `alignof<T>()`, and
`offsetof<T>("field")`. Natural alignment and trailing padding are computed centrally. `packed`
removes natural field alignment, `align(N)` sets aggregate alignment, and a
field may declare `align(N)`. Layout queries accept primitives, pointers,
fixed arrays, and nested native structs. Recursive by-value definitions,
invalid alignments, and overflow are diagnosed. Native-layout field access,
nested field access, array indexing, and pointer arithmetic use these
calculated offsets and sizes.

The compiler does not yet construct, pass, return, or assign a native-layout
aggregate as a by-value function value. Complete C aggregate ABI lowering is
not implemented; the compiler diagnoses those cases. Use a pointer to
caller-owned storage or an allocated byte region instead.

## Allocation

The hosted `zp.memory.management` APIs (`rawAllocate`, `rawDeallocate`,
`rawReallocate`, `rawAllocateAligned`, and typed wrappers) use the hosted
runtime and are rejected in freestanding code. Allocation sizes are `usize`;
zero size and failure return null; freeing null is harmless. Free each live
allocation once and only pass pointers owned by this allocator to its
deallocator.

For freestanding code, `zp.memory.region` offers `regionAllocate(base,
capacity, cursor, size, alignment)` and LIFO-only `regionDeallocate(...)` over
a caller-provided region. The caller owns the backing bytes and cursor. The
allocator checks alignment, overflow, and available capacity and does not
call a hosted API. It is not a general free-list allocator.

Implicitly allocating language features still need a runtime and are not
available in every freestanding context. Avoid managed arrays, strings,
closures, and managed structs in interrupt handlers or code that must remain
runtime-independent.

## Interrupt handlers

An interrupt handler is a function declaration marked with `interrupt`; a
numbered declaration binds the function to an IDT vector. x86-64 vectors 8,
10–14, 17, 21, 29, and 30 require a `u64` hardware
error-code parameter; other vectors must not take one. Duplicate vectors and
mismatched signatures are rejected. Handlers cannot call ordinary Z+ functions, allocate
managed values, use exceptions, or call hosted services. The compiler
preserves general purpose registers and x87/SSE state with FXSAVE/FXRSTOR,
aligns temporary stack storage, and emits `iretq`; a handler with an error
code drops it before return. The program must install an IDT and match the
handler declaration to the vector. IDT registration, AVX state preservation,
and general exception dispatch are unsupported. Hosted
targets reject interrupt declarations.

## Intrinsics

Raw address operations, volatile accesses, port I/O, TLB operations, memory
intrinsics, atomics, and privileged instructions require `unsafe { ... }`.
Freestanding builds provide compiler lowering for volatile load/store,
port-in/out, `__zp_halt`, `__zp_cli`, `__zp_sti`, memory fences,
`__zp_rdtsc`, `__zp_invlpg`, 64-bit atomic operations, and memcpy/memmove/
memset/memcmp. Hosted targets reject privileged port, halt, and TLB
operations.

Atomic orders are literal values: 0 relaxed, 1 acquire, 2 release,
3 acquire-release, and 4 sequentially consistent. Invalid load/store/CAS
combinations are rejected. The x86-64 backend uses sequentially
consistent-or-stronger lowering for all accepted orders; the interpreter
serializes operations and does not model concurrent threads.

The compiler's regression suite inspects generated ELF objects and tests
caller-buffer allocation without privileged execution. The optional
`freestanding_qemu_boot` CTest stages its ISO under the build directory and
boots the kernel-style fixture when LLVM Clang/LLD, xorriso, QEMU, UEFI
firmware, and the checked-in Limine assets are available. The fixture checks
volatile memory access, typed pointer use, layout queries, a callback invoked
by an external C function, and zero-initialized C storage before emitting its
success marker. It does not modify the checked-in example ISO or its root
filesystem.

The current x86-64 backend does not implement a Z+ inline-assembly syntax.
Use the controlled `__zp_asm` intrinsic for the supported x86-64 instruction
subset. It is valid only inside an `unsafe` block:

```zp
fn main(): void {
    let input: u64 = 40
    let result: u64 = 0
    unsafe {
        __zp_asm(
            "add %1, %0",
            "=r", &result,
            "r", input,
            "clobber:memory"
        )
    }
    say(result)
}
```

The template uses `%0` for the first operand, `%1` for the next operand, and
so on. Supported constraints are `=r`/`=m` for typed outputs and `r`, `m`, or
`i` for inputs. Integer register clobbers use `clobber:<register>` and memory
uses `clobber:memory`. Supported instructions are `nop`, `mov`, `lea`, `add`,
`sub`, `and`, `or`, `xor`, `inc`, `dec`, `not`, `neg`, `imul`, `cmp`, and
`test`. Unsupported instructions and constraints are diagnosed before native
generation. Inline assembly does not use an external assembler and does not
accept arbitrary instructions outside this whitelist.

Storage declarations can use `align(N)` and `section("name")` modifiers to
set alignment and the requested ELF/COFF object section. `const` declares
read-only intent; exported declarations use `pub` or `export`. `extern let`
declarations are emitted as unresolved object symbols, but native reads and
writes to external variables are not yet relinked through a dedicated
relocation path.

Linker scripts control linked executable section placement. External assembly
objects remain supported; pass them and Z+ objects to `zp link`.
