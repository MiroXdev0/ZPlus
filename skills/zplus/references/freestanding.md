# Freestanding Z+

`x86_64-freestanding` is an experimental x86-64 ELF object target. Build an
object with `zp build source.zp --target x86_64-freestanding --emit-obj -o
output.o`. Link with `zp link` or `zp build` only when an appropriate ELF
linker is available. Object generation does not verify a bootable image.
Windows-hosted tools can emit ELF objects; Linux target/runtime behavior must
be tested separately before claiming Linux support.

Freestanding mode omits libc, the Windows API, hosted Z+ runtime calls,
console/filesystem/network services, and managed heap initialization. Use
fixed-width scalars and explicit pointer operations. `native` structs have
target-aware padding, packing and alignment; `sizeof<T>()`, `alignof<T>()`,
and `offsetof<T>("field")` are compile-time queries. Native aggregates are
supported through pointers. Passing or returning an aggregate by value is
diagnosed because complete C aggregate ABI lowering is not implemented.

Hosted raw allocation intrinsics are rejected for this target. The
`zp.memory.region` module supplies a caller-buffer allocator with
`regionAllocate(base, capacity, cursor, size, alignment)` and LIFO-only
`regionDeallocate(base, capacity, cursor, pointer)`. The caller provides and
owns the memory region and cursor; the module has no operating system or libc
dependency. The implementation and generated object are covered by regression
tests.

Interrupt declarations use `interrupt fn handler(): void { ... } end fn`, or
bind a vector with `interrupt(14) fn pageFault(errorCode: u64): void { ... }
end fn`. x86-64 vectors 8, 10–14, 17, 21, 29, and 30 require one `u64`
hardware error-code parameter; other vectors must not take one. The
backend emits an interrupt-specific prologue/epilogue, preserves general-
purpose registers and the x87/SSE state with FXSAVE/FXRSTOR, aligns temporary
stack storage, and returns with `iretq`. Error-code handlers remove the
hardware error code before returning. Handlers cannot call ordinary functions,
allocate managed values,
use exceptions, or call hosted services. This target does not install an IDT
or preserve AVX state. Hosted targets reject interrupt declarations.

Other freestanding intrinsics include volatile loads/stores, port I/O,
`__zp_halt`, `__zp_cli`, `__zp_sti`, memory fences, `__zp_rdtsc`, `__zp_invlpg`,
u64 atomics, and memory intrinsics. Privileged instructions are only emitted
for freestanding output and are not run by regression tests. Raw address,
volatile, port I/O, TLB, atomic, and memory operations require `unsafe`.

Do not use `zp.run` to execute a freestanding object. Tests compile and inspect
objects and run memory-backed allocator checks without launching QEMU or
performing boot tests. Interrupt object tests verify entry/exit instruction
sequences without executing privileged instructions.
