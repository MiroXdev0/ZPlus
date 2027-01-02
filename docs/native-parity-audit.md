# Z+ Native Windows x64 Parity Audit — Historical Snapshot

Audit date: 2027-01-02

Scope: read-only audit of the Windows x64 native backend against interpreter behavior and executable CTest evidence. Linux and macOS native behavior are not assessed as verified support.

> **Superseded status snapshot:** Subsequent native development added
> liveness-derived Windows GC roots and tokenized foreign registrations,
> interpreter/native native-layout aggregate locals, aggregate-by-value ABI
> support, and broader `.zpabi`/C interoperability. The **72% estimate**, the
> feature and IR matrices, and the roadmap in this audit have not been
> recomputed; they are historical findings, not the current support statement.
> For current verified status, use [BACKEND.md](./BACKEND.md),
> [NATIVE_BACKEND_ARCHITECTURE.md](./NATIVE_BACKEND_ARCHITECTURE.md),
> [NATIVE_RUNTIME_ABI.md](./NATIVE_RUNTIME_ABI.md), and
> [NATIVE_GC_ROOTS.md](./NATIVE_GC_ROOTS.md).

## Executive summary

### Coverage estimate

Estimated native Windows x64 feature coverage: **72%**.

This is a source-and-executable-test estimate. It is not the percentage of source files or IR opcodes alone. Each language feature was weighted as:

- Fully supported: 1.0
- Partially supported: 0.5
- Unsupported: 0
- Unverified: 0.25

Feature inventory: **76 entries**.

- Fully supported: **42**
- Partially supported: **18**
- Unsupported: **10**
- Unverified: **6**

Weighted coverage:

`(42 + 18*0.5 + 6*0.25) / 76 = 71.7%`

### Major blockers

1. Closures, especially closures outside narrow Windows dispatch paths, are incomplete.
2. Optional/result/unknown types do not have uniform native representations.
3. Native global native-layout aggregate storage is rejected.
4. Precise, liveness-derived Windows safepoint roots are implemented for supported root locations; managed fields inside native-layout aggregates and asynchronous/concurrent collection remain unsupported.
5. Methods, inheritance, constructors, and class runtime behavior are partly native and insufficiently verified.
6. Several standard-library modules are interpreter-only or are bound only through platform-specific native runtimes.
7. Nullable, tuple, switch, exception, inline-assembly, and cross-module behavior has uneven executable coverage.

## Feature matrix

Status meanings:

- **Fully supported**: executable tests prove Windows native behavior.
- **Partially supported**: implementation exists, but coverage or target combinations are incomplete.
- **Unsupported**: explicitly rejected or no native lowering exists.
- **Unverified**: implementation is present but no sufficient executable evidence exists.

| Feature | Native status | Evidence |
|---|---|---|
| Signed/unsigned fixed-width integers | Fully supported | `integer_type.zp`, `fixed_width_integer.zp`, native CTest |
| 64-bit `int` | Fully supported | `integer_type.zp`, native executable tests |
| `number` IEEE-754 binary64 | Fully supported | arithmetic, conversion, and stdlib native tests |
| `boolean` | Fully supported | native control-flow and pointer tests |
| `string` | Fully supported | native stdlib and runtime tests |
| Fixed-size arrays | Fully supported | native array, layout, and aggregate tests |
| Dynamic arrays | Partially supported | executable tests exist; GC/alias edge cases remain |
| Managed native-layout structs | Fully supported | struct, aggregate copy/return/parameter tests |
| Packed native structs | Fully supported | executable C ABI and layout tests |
| Explicitly aligned structs | Partially supported | layout tests and C interop; broader field alignment needs more parity |
| Classes | Partially supported | class visibility tests; native constructor/method inheritance coverage incomplete |
| Constructors | Partially supported | class constructor syntax tests are limited |
| Methods | Partially supported | native method tests exist; dispatch/overrides need broader verification |
| Enums | Fully supported | enum native tests |
| Nullable types | Partially supported | optional type tests exist; native representation is not uniform |
| Unknown/dynamic values | Unsupported | native lowering rejects unknown operations |
| Result types | Partially supported | IR/runtime paths exist; native parity is limited and unverified |
| Generics | Fully supported | generic language CTest and native specialization tests |
| Generic structs/classes | Partially supported | specialization exists; recursive and method edges need stronger tests |
| Raw pointers | Fully supported | address-of, dereference, pointer arithmetic, alias tests |
| Native aggregate pointers | Fully supported | field access, copy, lifetime and C ABI tests |
| Function pointers | Fully supported | direct, indirect, callback and C interop tests |
| Closures | Partially supported | Windows closure tests exist; nested-scope/returning closures are restricted |
| Nested aggregates | Fully supported | nested struct and C interop tests |
| Tuples | Partially supported | parser/type tests exist; native tuple execution coverage is limited |
| Arithmetic `+ - * / %` | Fully supported | native arithmetic and modulo tests |
| Integer division by zero | Fully supported | native runtime diagnostic tests |
| Fixed-width conversions | Fully supported | conversion-boundary tests |
| Comparisons | Fully supported | numeric, integer and string comparisons |
| Signed/unsigned comparisons | Fully supported | mixed-signed diagnostics and native integer tests |
| Logical `and/or/not` | Fully supported | native control-flow and short-circuit tests |
| Bitwise operators | Fully supported | native bitwise tests |
| Shift operators | Fully supported | native shift tests |
| Compound assignments | Fully supported | indexed compound and native assignment tests |
| Increment/decrement | Fully supported | native pre/post increment tests |
| Function calls | Fully supported | direct and native executable tests |
| Method calls | Partially supported | method call tests exist; inheritance/virtual behavior is incomplete |
| Field access | Fully supported | struct/native field tests |
| Pointer field access | Fully supported | C ABI and native pointer tests |
| Array indexing | Fully supported | bounds-checked native array tests |
| Address-of | Fully supported | native pointer/address tests |
| Aggregate initialization | Fully supported | native aggregate constructor tests |
| Aggregate copy | Fully supported | copy and return tests |
| If/else | Fully supported | native control-flow suite |
| While/repeat/for | Fully supported | native loop tests |
| Break/continue | Fully supported | loop-control tests |
| Switch | Partially supported | implementation exists; native edge coverage is limited |
| Early returns | Fully supported | native return-path tests |
| Recursion | Fully supported | aggregate recursion and native executable tests |
| Nested control flow | Fully supported | native nested-loop/control tests |
| Short-circuit evaluation | Fully supported | native short-circuit tests |
| Exceptions/throw/catch | Partially supported | interpreter/native runtime handling exists; native exception coverage is limited |
| `try/pop` and scope cleanup | Partially supported | native unwind/defer tests exist; unsupported root layouts remain rejected |
| Defer | Fully supported | native deferred-call and stack-argument tests |
| Inline assembly | Partially supported | native intrinsics/inline assembly tests exist; subset-only |
| Interrupt handlers | Unsupported in hosted targets | only valid for freestanding, tested in freestanding fixtures |
| Namespaces | Fully supported | module namespace tests |
| Modules/import/use | Fully supported | module integration tests |
| Public declarations | Fully supported | public visibility tests |
| Global scalar variables | Fully supported | native executable/global tests |
| Native aggregate globals | Unsupported | semantic analyzer rejects native-layout global values |
| Extern functions | Fully supported on Windows | C/object callback and aggregate C ABI tests |
| Foreign struct declarations | Fully supported | declaration and `.zpabi` executable tests |
| C ABI 1–8-byte returns | Fully supported | MSVC independent executable fixture |
| C ABI 9+ returns/sret | Fully supported | MSVC fixture |
| C ABI aggregate parameters | Fully supported | MSVC fixture |
| C ABI beyond first four arguments | Fully supported | mixed parameter fixture |
| Packed C structs | Fully supported | executable packed fixture |
| Explicitly aligned C structs | Fully supported | executable aligned fixture |
| Function-pointer aggregate ABI | Fully supported | callback fixtures |
| Cross-object linking | Fully supported | two-object Windows CTest |
| `.zpabi` metadata | Partially supported | emitted and consumed for linker preflight; no package metadata importer |
| Separate modules | Fully supported | module and cross-object tests |
| Runtime memory allocation | Fully supported | Windows native raw and managed allocation tests |
| GC/managed roots | Partially supported | liveness-derived typed Windows safepoint roots and foreign token registrations; aggregate managed fields and async/concurrent use are unsupported |
| String runtime | Fully supported | native stdlib/string tests |
| Array runtime | Fully supported | native array and collection tests |
| Bounds checking | Fully supported | native array/pointer bounds tests |
| Integer overflow | Partially supported | fixed-width tests exist; wrapping/trapping rules are not uniform |
| Floating-point behavior | Partially supported | native arithmetic tests exist; NaN/rounding/exception parity needs more coverage |
| Runtime error handling | Partially supported | native runtime errors exist; language exceptions cross ABI incompletely |
| Standard library JSON | Fully supported | interpreter/native tests |
| Standard library SQLite | Fully supported | interpreter/native tests |
| HTTP server | Partially supported | native Windows tests; HTTPS/TLS and concurrency limitations |
| ZWeb | Partially supported | native Windows smoke/tests; unsupported HTTPS/concurrency |
| Filesystem | Fully supported | native stdlib tests |
| Networking | Partially supported | HTTP runtime subset; TLS not implemented |
| Graphics | Fully supported on Windows | native executable and framebuffer tests |
| Audio | Fully supported on Windows | native audio tests |
| Physics | Fully supported on Windows | native physics tests |
| Process APIs | Partially supported | native stdlib tests; platform/security edges unverified |
| ZBuild/ZPM | Unverified for native parity | build/package integration tests exist; compiler parity is outside feature lowering |
| Cross-object ABI metadata | Fully supported | executable cross-object alias test |
| Function pointer aliases | Fully supported | external callback and alias tests |
| C varargs | Unsupported | no implementation |
| C header parsing | Unsupported | no parser |
| Linux native parity | Unverified | source/ELF tests exist but no Linux execution baseline |
| MacOS native | Unsupported | no implementation |
| Precise GC stack maps | Partially supported | Windows x64 uses liveness-derived typed masks at safepoints; this is not a register map and rejects unsupported aggregate root layouts |
| General machine IR/register allocator | Unsupported | byte-emitting generator, limited allocator |
| Native debug information | Unsupported | no DWARF/PDB emission |

## IR instruction matrix

Interpreter support means `Runtime.cpp` handles the opcode. Native support means `X64CodeGenerator.cpp` lowers it for Windows x64.

| IR instruction | Interpreter | Native x64 | Status | Test coverage |
|---|---|---|---|---|
| Add | Yes | Yes | Fully supported | arithmetic/native parity |
| Sub | Yes | Yes | Fully supported | arithmetic/native parity |
| Mul | Yes | Yes | Fully supported | arithmetic/native parity |
| Div | Yes | Yes | Fully supported | integer/float/native tests |
| Mod | Yes | Yes | Fully supported | native modulo tests |
| AddAssign | Yes | Yes | Fully supported | compound assignment tests |
| SubAssign | Yes | Yes | Fully supported | compound assignment tests |
| MulAssign | Yes | Yes | Fully supported | compound assignment tests |
| DivAssign | Yes | Yes | Fully supported | compound assignment tests |
| ModAssign | Yes | Yes | Fully supported | compound assignment tests |
| AndAssign | Yes | Yes | Fully supported | native assignment tests |
| OrAssign | Yes | Yes | Fully supported | native assignment tests |
| XorAssign | Yes | Yes | Fully supported | native assignment tests |
| ShiftLeftAssign | Yes | Yes | Fully supported | native shift tests |
| ShiftRightAssign | Yes | Yes | Fully supported | native shift tests |
| And | Yes | Yes | Fully supported | logical native tests |
| Or | Yes | Yes | Fully supported | logical native tests |
| Not | Yes | Yes | Fully supported | native boolean tests |
| CmpEq | Yes | Yes | Fully supported | native comparison tests |
| CmpNe | Yes | Yes | Fully supported | native comparison tests |
| CmpLt | Yes | Yes | Fully supported | native comparison tests |
| CmpLe | Yes | Yes | Fully supported | native comparison tests |
| CmpGt | Yes | Yes | Fully supported | native comparison tests |
| CmpGe | Yes | Yes | Fully supported | native comparison tests |
| BitAnd | Yes | Yes | Fully supported | native bitwise tests |
| BitOr | Yes | Yes | Fully supported | native bitwise tests |
| BitXor | Yes | Yes | Fully supported | native bitwise tests |
| ShiftLeft | Yes | Yes | Fully supported | native shift tests |
| ShiftRight | Yes | Yes | Fully supported | native shift tests |
| Is | Yes | Yes | Partially supported | type checks; native coverage limited |
| Store | Yes | Yes | Fully supported | variables/aggregates |
| StoreIndirect | Yes | Yes | Fully supported | pointer/native aggregate tests |
| Alloc | Yes | Yes | Fully supported | local variable/runtime tests |
| StructNew | Yes | Yes | Fully supported | aggregate and C ABI tests |
| Freeze | Yes | Yes | Unverified | GC-related IR; limited executable coverage |
| ScopePush | Yes | Yes | Partially supported | native exception/defer tests |
| ScopePop | Yes | Yes | Partially supported | native exception/defer tests |
| Ret | Yes | Yes | Fully supported | native return tests |
| Throw | Yes | Yes | Partially supported | native error handling tests |
| Branch | Yes | Yes | Fully supported | native control-flow tests |
| TryPush | Yes | Yes | Partially supported | native exception tests |
| TryPop | Yes | Yes | Partially supported | native exception tests |
| DeferPush | Yes | Yes | Fully supported | native defer tests |
| ConditionalBranch | Yes | Yes | Fully supported | native control-flow tests |
| Switch | Yes | Yes | Partially supported | switch tests exist; native edge coverage limited |
| Move | Yes | Yes | Fully supported | native assignments |
| PointerCast | Yes | Yes | Fully supported | pointer casting tests |
| FunctionRef | Yes | Yes | Fully supported | named function pointer tests |
| CallIndirect | Yes | Yes | Fully supported | Windows function-pointer/C callback tests |
| ClosureCreate | Yes | Partial | Partially supported | closure tests; nested/return/managed edge gaps |
| Dec | Yes | Yes | Fully supported | native decrement tests |
| Param | Yes | Yes | Fully supported | native parameter tests |
| Index | Yes | Yes | Fully supported | native array tests |
| IndexStore | Yes | Yes | Fully supported | native array store tests |
| Member | Yes | Yes | Fully supported | struct/native field tests |
| MemberPointer | Yes | Yes | Fully supported | native pointer-member tests |
| MemberStore | Yes | Yes | Fully supported | struct/native field tests |
| Select | Yes | Yes | Fully supported | conditional expressions |
| Call | Yes | Yes | Fully supported | direct/native/C callback tests |
| Array | Yes | Yes | Fully supported | native array tests |
| Load | Yes | Yes | Fully supported | native load/pointer tests |
| AddressOf | Yes | Yes | Fully supported | native address/pointer tests |
| Neg | Yes | Yes | Fully supported | native arithmetic |
| ConvertInt | Yes | Yes | Fully supported | integer conversion tests |
| Pos | Yes | Yes | Fully supported | native unary tests |
| BitNot | Yes | Yes | Fully supported | native unary tests |
| PreInc | Yes | Yes | Fully supported | native pre-increment tests |
| PostInc | Yes | Yes | Fully supported | native post-increment tests |
| PreDec | Yes | Yes | Fully supported | native pre-decrement tests |
| PostDec | Yes | Yes | Fully supported | native post-decrement tests |
| Import | Yes | Yes | Partially supported | module lowering; native import metadata remains limited |

The opcode table contains 71 IR instructions.

## Missing functionality

1. **Unsupported managed root layouts**
   - Description: managed-reference fields inside native-layout aggregates and
     unsupported optional/deferred root forms are rejected rather than scanned.
   - Source: `X64CodeGenerator.cpp`, `runtime/graphics/NativeApi.cpp`.
   - Current behavior: supported frame homes and typed pointer chains use
     liveness-derived masks at Windows safepoints; foreign-owned slots can be
     registered through the LIFO or tokenized APIs.
   - Expected: safely classify additional aggregate root layouts before
     accepting them.
   - Tests: forced-collection tests cover locals, pointer aliases, callbacks,
     recursion, aggregate references, and foreign root lifetime.
   - Dependencies: a root-layout description compatible with aggregate storage.
   - Complexity: high.
   - Priority: high.

2. **Uniform optional representation**
   - Description: presence/tag/payload representation is inconsistent.
   - Source: `Type.hpp`, `X64CodeGenerator.cpp`, `Runtime.cpp`.
   - Current: native optional support is partial.
   - Tests: optional smoke tests.
   - Missing: nested nullable, generic optional, C ABI optional.
   - Priority: high.

3. **Result/error object parity**
   - Description: native result types are incomplete.
   - Source: semantic type handling and stdlib result operations.
   - Priority: high.

4. **Closure completeness**
   - Description: closures/nested captures/closure returns are incomplete.
   - Source: `IRBuilder.cpp`, `X64CodeGenerator.cpp`, runtime closures.
   - Current: Windows closure subset exists.
   - Missing: lambda values outside restricted scopes, closure returns, nested captures.
   - Priority: critical.

5. **Native global native-layout aggregates**
   - Description: native aggregate globals are rejected.
   - Source: `Analyzer.cpp`.
   - Expected: named addressable aggregate storage.
   - Priority: high.

6. **Native tuple parity**
   - Description: tuple lowering and native field access need broad verification.
   - Source: IRBuilder, verifier, native generator.
   - Priority: medium.

7. **General class inheritance/overrides**
   - Description: method dispatch and constructors are partial.
   - Source: parser/semantic class implementation and native lowering.
   - Priority: high.

8. **Nullable array/class alias parity**
   - Description: managed alias/collection edges differ between backends.
   - Source: runtime arrays/struct GC and native handles.
   - Priority: high.

9. **Unknown/dynamic native operations**
   - Description: native backend rejects unknown values.
   - Source: `X64CodeGenerator.cpp`.
   - Priority: medium.

10. **Native switch edge coverage**
   - Description: switch lowering exists but executable coverage is limited.
   - Priority: medium.

11. **Native exception parity**
   - Description: exceptions are implemented, but GC/ABI/catch edge coverage is incomplete.
   - Priority: high.

12. **C varargs**
   - Description: no varargs ABI support.
   - Priority: low until core ABI is complete.

13. **C header parser**
   - Description: declarations are manual only.
   - Priority: medium.

14. **Linux native parity**
   - Description: Linux source paths exist but not verified in this Windows environment.
   - Priority: blocked outside scope.

15. **macOS native**
   - Description: unsupported.
   - Priority: none under current scope.

16. **Precise integer overflow policy**
   - Description: signed/unsigned wrapping/trapping differs in edge cases.
   - Source: integer conversion/arithmetic lowering and runtime.
   - Priority: high.

17. **Floating NaN/rounding parity**
   - Description: native and interpreter edge behavior needs broader tests.
   - Priority: medium.

18. **General machine IR/register allocator**
   - Description: custom byte emitter and specialized allocation.
   - Source: `X64CodeGenerator.cpp`.
   - Priority: optimization-stage, not immediate correctness.

19. **Native debug information**
   - Description: no PDB/DWARF/source mapping.
   - Priority: medium.

20. **General relocatable cross-object metadata importer**
   - Description: Windows COFF `.zpabi` metadata is emitted and consumed for
     cross-object signature/layout validation. Broader package-managed
     prebuilt-object workflows need separate verification.
   - Source: `Linker.cpp`, `NativeCodeGenerator.cpp`.
   - Priority: low.

21. **Explicit external-name metadata for struct/function aliases**
   - Description: `as "symbol"` aliases are implemented and covered by
     cross-object tests; package-managed prebuilt-object workflows need
     separate verification.
   - Priority: low.

22. **TLS/HTTPS runtime**
   - Description: HTTPS is intentionally unsupported.
   - Source: web runtime.
   - Priority: low/advanced.

23. **Concurrent HTTP/ZWeb handlers**
   - Description: handlers are held serially in the current runtime.
   - Source: runtime HTTP/ZWeb.
   - Priority: medium.

24. **Linux standard-library parity**
   - Description: Linux native runtime subset is narrower.
   - Priority: blocked until Linux execution.

25. **Freestanding hosted services**
   - Description: managed and hosted runtime calls are rejected.
   - Source: native generator interrupt/freestanding branches.
   - Priority: intentional restriction.

26. **General inline-assembly coverage**
   - Description: instruction/clobber/constraint subset only.
   - Source: semantic and native inline assembly lowering.
   - Priority: low.

27. **Native atomic CAS edge coverage**
   - Description: atomic intrinsics exist but full parity/architecture edge coverage is limited.
   - Priority: medium.

28. **Native method virtual dispatch**
   - Description: inherited/overridden method behavior needs executable verification.
   - Priority: high.

29. **Native optional array/struct fields**
   - Description: uniform representation absent.
   - Priority: high.

30. **Native tuple aggregate ABI**
   - Description: tuples are partially implemented but not broadly ABI-tested.
   - Priority: medium.

## Correctness risks

1. **Unsupported GC roots**: managed-reference fields inside native-layout
   aggregates and asynchronous/concurrent foreign roots are not supported;
   accepted Windows safepoints use typed liveness-derived masks.
2. **Global aggregate name collisions**: native aggregate address/storage lookup must remain distinct from module-global storage.
3. **C ABI aggregate parameter indirect rules**: fixed arrays, packed layouts, alignment and >8-byte sizes must remain independent of internal ABI.
4. **Sret lifetime**: caller storage must remain alive after nested calls.
5. **Closure register preservation**: indirect targets and aggregate scratch registers must not overwrite live targets.
6. **R11/R12 scratch collisions**: aggregate packing and indirect calls preserve separate call target registers.
7. **`number` stack encoding**: native deferred calls require the same 64-bit slot encoding as interpreter values.
8. **Integer overflow parity**: native fixed-width operations need edge verification.
9. **Floating conversion parity**: NaN, infinities and signed/unsigned boundaries need wider tests.
10. **Pointer lifetime**: expired slots are diagnosed, but integer-derived pointer provenance remains limited.
11. **Native managed frame unwinding**: exception cleanup depends on frame slot state.
12. **Cross-object metadata**: ordinary C objects do not provide `.zpabi`; validation must remain optional.
13. **Duplicate exported symbols**: preflight rejects duplicate export metadata.
14. **Malformed `.zpabi`**: parser rejects unsupported version and malformed entries.
15. **Foreign metadata boundary**: ordinary C objects do not provide `.zpabi`,
   so their declared ABI remains the integrator's responsibility.

## Optimization opportunities

1. Add a general machine IR to separate register allocation from byte emission.
2. Implement target-aware algebraic and conversion simplification.
3. Add loop and branch optimizations.
4. Extend root classification to currently rejected managed aggregate layouts.
5. Improve stack-slot reuse and frame layout.
6. Add inlining of small external/aggregate functions where ABI-safe.
7. Add PGO-independent hot-loop and call benchmark coverage.
8. Implement native debug and profiling metadata.

## Implementation roadmap

### Phase 1: Correctness

- Extend precise GC support to currently rejected managed aggregate root layouts.
- Complete optional/result representation and native edge semantics.
- Complete exception/throw/defer parity.
- Resolve closure nested-scope and return limitations.
- Add integer/float edge conversion tests.

### Phase 2: Fundamental language

- Native tuple parity.
- Native switch edge coverage.
- Class constructor/method/inheritance parity.
- Generic edge and recursive specialization tests.
- Native aggregate global storage, if intended.

### Phase 3: Runtime parity

- Finish runtime parity for arrays, strings, collections, files, networking and HTTP.
- Complete HTTP/ZWeb/SQLite native edge coverage.
- Add precise runtime diagnostics.

### Phase 4: ABI and modules

- Verify `.zpabi` and external-name aliases through package-managed
  prebuilt-object workflows.
- Expand cross-object metadata negative tests.
- Preserve ordinary C object compatibility.

### Phase 5: Test coverage

- Add interpreter/native parity for every feature matrix row.
- Add executable negative native tests.
- Add C ABI object and symbol fixture matrices.
- Add CMake cross-object metadata tests.

### Phase 6: Optimization

- Machine IR/register allocator.
- General peephole and target-aware optimization.
- PGO and benchmark work.

## Verification

Historical audit CTest run: **68/68 passed**.

Duration recorded for that audit run: **868.79 seconds**. The latest recorded
full Debug CTest run on the updated working tree passed **68/68** in
**988.00 seconds**.

Additional targeted:

- `cross_object_abi_alias`: passed.
- `c_aggregate_interop`: passed.
- `external_function_pointer_interop`: passed.
- `generic_language`: passed.

## Remaining limitations

- Linux native parity is not verified in this Windows session.
- C varargs, C header parsing and general machine IR are unsupported.
- Windows x64 precise safepoint roots cover supported locations; managed
  fields inside native-layout aggregates and async/concurrent roots remain
  unsupported.
- Closure and optional completeness is partial.
- Freestanding excludes hosted services and managed allocations.
- HTTPS/concurrent web support remains limited.
