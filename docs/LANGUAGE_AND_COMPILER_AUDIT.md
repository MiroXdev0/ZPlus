# Z+ Language and Compiler Architecture Audit

Audit date: 2026-12-01

## Correctness-fix status update

Status update date: 2026-12-01

The confirmed correctness fixes below are implemented and have interpreter/native
Windows regression coverage:

| Original finding | Status | Fix |
|---|---|---|
| D1 uninitialized typed variables | Fixed | Semantic definite-assignment state tracks assignments and merges branch/loop/catch/switch paths |
| D2 unknown declarations leaking into native compilation | Fixed | Unknown is not assignable or equality-compatible with arbitrary types; unresolved calls/operators/assignments report E2001 |
| D3 pointer syntax accepted but unsupported | Fixed | Pointer types, address-of, dereference, and `->` are rejected semantically instead of reaching IR |
| D4 missing fallthrough returns | Fixed | Source control-flow analysis rejects non-void functions that can normal-fallthrough; literal-true loops return directly in IR |
| D9 native precise GC stack maps | Not reproduced as a proven defect; separate architecture remains | Final-use root clearing, liveness, temporary roots, and GC stress tests are retained; precise per-instruction maps remain a separate project |

This is an implementation-derived audit of the Z+ repository. It does not treat
documentation claims as evidence unless the lexer, parser, analyzer, IR builder,
interpreter, native backend, runtime, or tests confirm the behavior.

## 1. Executive summary

Z+ has progressed beyond a prototype language. It has a real lexer/parser,
typed semantic analysis, shared typed IR, IR verification and optimization,
basic block-based interpreter, Windows PE and Linux ELF emitters, modules,
generics, structs, classes, enums, exception/defer handling, and a broad
standard library.

The strongest result is architectural consistency: source declarations are
resolved into a shared `Type` representation, lowered into a named opcode IR,
verified, specialized for generic arguments, and consumed by both execution
paths. The native backend has meaningful ABI, unwind, array, struct, deferred
call, and managed-memory implementation.

The most important limitations are also architectural:

1. Z+ is not yet a stable professional compiler architecture. Module loading,
   semantic analysis, IR construction, interpreter execution, and native
   lowering are still highly coupled, with mutable analyzer state and large
   stage-specific source files.
2. The type system is nominal only in limited areas, has no true optional type,
   no null-safe design, no function types, no usable pointer model, and treats
   unknown declarations differently between checking and native execution.
3. The language has no first-class functions or closures. This is a fundamental
   obstacle for callbacks, functional collections, event APIs, and several
   professional library designs.
4. The native backend is not a general register allocator. It has block-local
   XMM allocation and stack-slot lowering, not cross-block GPR/XMM allocation,
   callee-saved reuse, or complete managed-reference stack maps.
5. Inheritance, traits/interfaces, concurrency, async, macros/attributes,
   pattern matching, lambdas, real casts, and module artifacts are missing or
   only parsed.
6. Debug information is absent. Generated binaries have machine code but no
   stable source maps, line tables, local metadata, or debugger symbolization.
7. Diagnostic quality is useful but stage-fragmented. Source spans exist, JSON
   diagnostics exist, and parser recovery exists, but diagnostics have no
   stable internal diagnostic model, IDE/LSP protocol, fix-it system, or
   incremental multi-edit recovery strategy.

Overall priority: complete type and ownership semantics before adding more
surface syntax. Z+ can add features, but the current unknown/pointer/function
gaps and undefined uninitialized-variable behavior are larger correctness risks
than convenience features.

## 2. Source-to-executable architecture

```text
                       Z+ source (.zp/.zh)
                                |
                                v
                         Lexer (Lexer.cpp)
                                |
                                v
                         Parser (Parser.cpp)
                                |
                                v
                         AST (AST.hpp)
                                |
                                v
                  ModuleLoader dependency graph
                                |
                                v
                    Semantic Analyzer (Analyzer.cpp)
                    type + scope + visibility + generics
                                |
                                v
                    IR Builder (IRBuilder.cpp)
                                |
                                v
                   Typed IR module / basic blocks
                                |
                     +----------+-----------+
                     |                      |
                     v                      v
          IR verifier / optimizer       Interpreter
          IRAnalysis / IROptimizer       Runtime.cpp
                     |                      |
                     v                      v
          Native PE/ELF code generation   RuntimeValue
          PEWriter / ELFWriter           managed GC
                     |
                     v
             Native executable
```

The interpreter and native backend are separate consumers of the same IR module
after verification and generic specialization. [Runtime.cpp](../runtime/Runtime.cpp)
executes `Module -> Function -> BasicBlock` and has a separate standard-library
dispatch layer. [NativeCodeGenerator.cpp](../compiler/backend/native/NativeCodeGenerator.cpp)
selects PE on Windows and ELF on Linux.

Important architectural point: native generation verifies and optimizes a copy
of the IR, while interpreter execution uses the original module. This can hide
transform bugs, but it also ensures that optimization cannot mutate interpreter
state. It is not yet an immutable compilation-context model.

## 3. Stage assessment

### 3.1 Lexer

Evidence:

- `Lexer::lexIdentifierOrKeyword`, `lexNumber`, whitespace/comment skipping,
  string/character lexing, and UTF-8-oriented column tracking are in
  [Lexer.cpp](../compiler/lexer/Lexer.cpp).
- Tokens and keywords are defined in [Token.hpp](../compiler/lexer/Token.hpp).
- Numeric parsing is delegated to [NumericLiteral.hpp](../compiler/NumericLiteral.hpp).

Assessment:

- Fully implemented: keywords, comments, decimal/scientific/hex/binary numbers,
  quoted strings, character literals, Unicode scalar validation, source file,
  line and column metadata.
- Partially implemented: identifier lexing is ASCII-oriented in the `C locale`
  classification path; Unicode outside the identifier shape is not treated as
  a first-class identifier character.
- The lexer advances UTF-8 continuation bytes correctly for display columns,
  but source positions are integer line/column approximations rather than an
  immutable source-span model.
- It has no string prefixes, raw strings, multiline strings, byte literals,
  numeric separators, or Unicode escape forms.
- Block comments are non-nested, as documented.

Critical issue:

- Numeric, malformed escape, unterminated comment, and string diagnostics retain
  source locations, but the lexing stage and parser do not share one snapshot
  abstraction or stable token span. This will complicate IDE ranges and
  incremental lexing.

### 3.2 Parser

Evidence:

- [Parser.cpp](../compiler/parser/Parser.cpp) contains separate methods for the
  start block, declarations, control flow, expressions, imports, structs,
  classes, enums, namespaces, switch, try/catch, and defer.
- [AST.hpp](../compiler/parser/AST.hpp) includes a large structural AST and
  statement/expression node kinds.

Assessment:

- Fully implemented: block and legacy syntax, precedence, assignment
  right-associativity, ternary expressions, calls, indexing, member access,
  arrays, loops, switch, try/catch, defer, structs/classes/enums/generics.
- Partially implemented: both brace and colon/`end` grammar styles remain
  mutually validated but are duplicate grammar paths. The parser accepts legacy
  syntax and maintains migration compatibility, but duplicated parsing and
  block recovery increase maintenance cost.
- Error recovery exists, including synchronization and duplicate-location
  suppression, but recovery is local and ad hoc. Missing constructs often
  produce cascaded syntax/type/IR errors.
- The parser is large and procedural. It contains numerous special cases for
  reserved words in qualified positions.
- `switch` braced case bodies have their own braces and explicit switch end,
  adding two levels of block syntax.
- Statements are newline or semicolon separated, while expressions generally
  cannot be continued across lines.

Confirmed design defects:

- The parser allows `&` and `*` unary syntax and `->` member syntax, but
  implementation is incomplete. A direct source probe with
  `let p: number* = &x` failed IR generation with `unsupported unary operator`.
- Reserved keyword handling leaks into ordinary grammar. `repeat`, `number`,
  `boolean`, `stop`, and similar words require parser exceptions for qualified
  member or function names.
- There is no parser AST dump as a normal compiler API. AST and diagnostics are
  coupled to in-memory parser state.

### 3.3 Semantic analyzer

Evidence:

- [Analyzer.cpp](../compiler/semantic/Analyzer.cpp) registers built-ins, resolves
  scopes, checks expressions/statements, validates visibility, generics,
  defaults, modules, classes, structs, and enums.
- [Type.hpp](../compiler/semantic/Type.hpp) and [Type.cpp](../compiler/semantic/Type.cpp)
  implement type kinds, assignment, unification, substitution, and constraints.
- [BuiltinRegistry.cpp](../compiler/semantic/BuiltinRegistry.cpp) stores
  signatures and interpreter/native availability.

Assessment:

- Core primitive and aggregate checking is real and substantial.
- Symbol resolution uses binding names and nested scopes.
- Built-ins are registered centrally during analysis.
- Generic specialization is handled through the IR builder and concrete module
  specialization.
- Visibility is checked semantically for classes and modules.
- Unknown values are accepted in declarations and expressions but are marked
  as a separate type rather than an optional/definite initialization state.

Confirmed defects:

1. `let x: number` followed by `say(x)` successfully runs and prints numeric
   zero. There is no definite-assignment check. Initialization is a runtime
   slot default rather than a source-level guarantee.
2. A function declared to return `number` with a conditional return and no
   fallthrough return is rejected by IR verification with
   `function 'missing' returns without a value`. This is stronger than source
   analysis but makes code validity depend on IR lowering details.
3. `let x` or `say(x)` where no type exists is accepted by `zp check`.
   The native backend later rejects unknown `say` values. This is inconsistent:
   the language does not enforce one meaning of unknown across stages.
4. Type inference is expression-local and not a constraint-solving flow.
   Nested generic inference is implemented, but arbitrary context-driven
   inference and function-type inference remain unavailable.
5. `typesEqual` treats an Unknown value as equal to every type. This is useful
   for propagation but makes Unknown less of an explicit, nullable, or
   uninitialized state and more of an unchecked wildcard.
6. `isAssignable` only grants null-to-pointer assignability. Pointer semantics
   are otherwise incomplete and no actual null/pointer runtime exists.
7. Custom enums and structs are nominal enough for source operations, but
   nominal identity and module-qualified type identity are distributed across
   module names, binding names, and string custom type names rather than a
   stable `TypeId`.

### 3.4 Intermediate representation

Evidence:

- [IR.hpp](../compiler/ir/IR.hpp) centralizes opcode metadata, result behavior,
  control-flow role, values, instructions, basic blocks, parameters, and modules.
- [IRBuilder.cpp](../compiler/ir/IRBuilder.cpp) lowers AST into basic blocks.
- [IRVerifier.cpp](../compiler/ir/IRVerifier.cpp) validates shape and types.
- [IRAnalysis.cpp](../compiler/ir/IRAnalysis.cpp) builds liveness and CFG
  information.
- [IROptimizer.cpp](../compiler/ir/IROptimizer.cpp) implements constant,
  copy, unreachable-block, CSE, DCE, and other local transformations.

Assessment:

- High-value improvements: opcode metadata is centralized and no longer
  duplicated by string switching. Basic blocks have explicit successors and
  exception-handler edges. Generic specialization happens before verification.
- IR has typed values and instruction result types.
- IR verification checks shape and key type contracts.
- The verifier is not yet a complete invariant engine. It does not prove
  dominance, SSA validity, all paths return, every branch target exists,
  exception dispatch scope invariants, managed GC-root invariants, or data
  initialization.
- The IR is not SSA. It uses named temporary and binding values plus basic
  blocks, which is workable but makes aliasing and some optimization analyses
  more conservative.
- `ScopePush`, `ScopePop`, `TryPush`, `TryPop`, and `DeferPush` are imperative
  runtime metadata opcodes rather than explicit structured CFG/cleanup regions.
- The IR has no explicit conversion opcode. Numeric, enum, character, string,
  pointer, and runtime conversions are encoded by lowering-specific inference
  and backend branches.
- The IR has no phi nodes or structured dominance frontiers.
- Module-only `import` is rejected inside functions, so module semantics remain
  preprocessing/resolution concerns rather than IR entities.

Confirmed architectural risk:

- Optimizations receive mutable IR without an immutable pass contract or pass
  manager. Verification exists, but pass invalidation and analysis dependencies
  are manual.

### 3.5 Native backend

Evidence:

- [NativeCodeGenerator.cpp](../compiler/backend/native/NativeCodeGenerator.cpp)
  chooses PE/ELF emitters and copies required runtimes.
- [X64CodeGenerator.cpp](../compiler/backend/native/X64CodeGenerator.cpp)
  emits machine code.
- [PEWriter.cpp](../compiler/backend/native/PEWriter.cpp) builds Windows PE,
  imports, exceptions, and unwind metadata.
- [ELFWriter.cpp](../compiler/backend/native/ELFWriter.cpp) builds ELF.

Assessment:

- Windows and Linux x86-64 ABI-specific lowering exists.
- PE unwind metadata and exception-directory support have been implemented.
- ELF generation has dynamic-loader/import support, but Linux runtime coverage
  is intentionally limited.
- Native arrays/structs/strings use runtime imports and tracing GC on Windows.
- The backend has exact runtime and ABI tests for stack arguments and unwind
  metadata according to the repository evidence.
- Native `say/print` does not support arbitrary runtime values and is numeric-
  limited outside supported string/boolean paths.
- There is no machine-level object-file emission, symbol table, linker,
  separate compilation, or cross-unit function calls.
- Windows is not `-ffunction-sections` or incremental artifact based.
- The native backend generates complete executables only, not libraries or
  relocatable objects.

Critical confirmed architecture limit:

- [BACKEND.md](BACKEND.md) states that general-purpose register allocation is
  not implemented and that volatile XMM temporary allocation is block-local.
  Thus native code quality remains limited for integer cross-block reuse,
  callee-saved values, and call-live values.
- Managed references use slot masks and final-use clearing, not precise
  per-instruction GC stack maps.

### 3.6 Interpreter

Evidence:

- [Runtime.cpp](../runtime/Runtime.cpp) defines `RuntimeValue`, managed heap,
  environments, functions, basic blocks, calls, exceptions, deferred calls,
  modules, and built-in dispatch.
- Execution is a basic-block interpreter with runtime environments and
  `RuntimeFrameScope`.
- Built-in dispatch has prefix groups for standard, JSON, HTTP, web, SQLite,
  audio, physics, and data modules.

Assessment:

- Interpreter behavior is direct and testable.
- It has richer runtime type behavior than native: character is a string,
  unknown values can remain dynamic, arrays print, and runtime exceptions carry
  source frames.
- It has no bytecode JIT or compiled interpreter dispatch optimization.
- Runtime values are variants, not a typed runtime object model.
- Scope environments are independent of typed semantic scopes.
- Exception/defer handling is duplicated between interpreter and native and
  has significant state code in each backend.
- The interpreter is not a formal reference implementation. It has runtime
  coercions not promised by the analyzer, for example dynamic string/number
  concatenation behavior.

## 4. Complete syntax feature matrix

| Feature | Status | Evidence/limitation |
|---|---|---|
| `start { } stop` program block | Fully implemented | [Parser.cpp](../compiler/parser/Parser.cpp), [syntax.md](syntax.md) |
| Functions | Fully implemented for ordinary functions | No function values |
| Parameters, return types, default arguments | Fully implemented | Every control-flow path need not return; IR rejects missing fallthrough |
| Function overloading | Not implemented | Names are declarations, no overload set |
| Generic functions | Implemented with specialization | Limits cross-context inference |
| Variadic arguments | Built-ins only | No source variadic syntax |
| Recursion | Implemented and tested | Native/interpretive |
| `let` / `const` | Implemented | Definite initialization missing |
| Primitive number/string/bool/char/void | Implemented | Number is double |
| Arrays | Implemented Windows/interpreter | Unsupported Linux native |
| Nested arrays | Implemented Windows/interpreter | Identity and element semantics are limited |
| Structs | Implemented Windows/interpreter | Reference semantics, declaration-order fields |
| Classes | Implemented Windows/interpreter | No inheritance or constructors |
| Enums | Implemented Windows/interpreter | Integer-backed nominal type |
| Generics | Implemented for functions/structs/classes | No generic callbacks |
| Generic constraints | Partial | Only `number` and `equatable` |
| Pointers/references | Parsed/partial | Address-of fails IR generation |
| Null | Parsed and runtime literal | No null-safe type model |
| Type inference | Partial | Local expression inference only |
| Explicit casts | Not implemented | `as` is reserved but not lowered |
| `?:` conditional | Fully implemented | Conditional else arm recurses |
| Logical `and/or/not` | Fully implemented | Short-circuit |
| Arithmetic | Fully implemented for doubles | Integer semantics are simulated through casts/bit ops |
| Bitwise | Implemented | Signed 64-bit conversion rules |
| Compound assignment | Implemented | Indexed/member compound assignment has native coverage |
| `if / else if / else` | Fully implemented | Boolean/unknown conditions |
| `while` | Fully implemented | |
| C-style `for` | Fully implemented | Semicolons mandatory |
| Range `for` | Implemented | Start inclusive, end exclusive |
| Array `for` | Implemented | Collection once |
| `repeat` | Implemented | Numeric count |
| `break / continue` | Implemented in loops | Switch-only break is rejected |
| `switch` | Implemented | No fallthrough |
| Pattern matching | Not implemented | `match` absent |
| `try / catch / throw` | Implemented interpreter/Windows | Linux not validated |
| `defer` | Implemented interpreter/Windows | One direct call, capture semantics |
| Modules/imports | Implemented | Duplicate aliases/canonical graph, package integration |
| Namespaces | Partial | Qualified function calls, limited types/values |
| Legacy `import/export` | Parsed only | Documented as not active |
| `pub/private/protected` | Implemented for declarations/members | Protected awaits inheritance |
| `this` | Implemented class methods | No `super` |
| Inheritance | Not implemented | |
| Interfaces/traits | Not implemented | |
| Static members | Not implemented | |
| Function values/callbacks | Not implemented | |
| Lambdas/closures | Not implemented | |
| Async/await | Not implemented | |
| Concurrency primitives | Not implemented | |
| Attributes/annotations | Not implemented | |
| Pattern macros/compile-time code | Not implemented | |
| Inline assembly | Not implemented | |
| Documentation comments | Not implemented | Only line/block comments |
| Preprocessor | Not implemented | |
| Scope resolution `::` | Not implemented | Noted as tokenized/reserved |
| `is` type relation | Partial | Struct instances only |

## 5. Type-system assessment

The type system is based on `TypeKind`, custom names, arrays, pointers,
functions, and type parameters. [Type.cpp](../compiler/semantic/Type.cpp)
implements structural equality for arrays, pointers, custom generics,
function signatures, and type parameters.

### 5.1 Implemented

- Primitive types, arrays, custom aggregate types, enums, generics.
- Type inference for variables and many expressions.
- Generic unification and substitutions.
- Numeric and equatable constraints.
- Exact enum integer bounds.
- Default argument type checking.
- Array element compatibility.
- Function parameter/return compatibility.
- Module visibility and custom type visibility.

### 5.2 Missing or weak

- No nullability lattice. `null` can only be assigned to pointers by
  `isAssignable`, and pointer values do not exist.
- No definite initialization analysis.
- No function type in source syntax. The `TypeKind::Function` representation
  exists, but no lambda, callback, or function declaration type is usable.
- No union, sum, or algebraic type.
- No optional or result type as language types.
- No nominal `TypeId` independent of name strings.
- No integer or floating-point primitive widths.
- Number is always IEEE-754 double. Exact integer behavior stops at
  2^53-1 and bitwise operations use signed 64-bit conversion rules.
- Character is implemented as a string-like runtime value in places and a
  separate TypeKind, increasing conversion ambiguity.
- Generic constraints are closed to two names. Equatable does not encode
  method requirements or custom equality.
- Array alias/mutability semantics are strong, but arrays are mutable
  covariant-looking runtime containers with only element compatibility checks.
- The unknown type is both an inference failure and a declaration state.
- No data-race/alias analysis is needed yet, but will become necessary when
  mutable aggregate APIs grow.

### 5.3 Unsound or inconsistent cases

1. A declaration with no initializer and no type becomes unknown.
   `zp check` accepts it, while native `say` rejects the unknown binding.
2. Typed variables with no initializer receive runtime numeric zero.
   A `string` or `bool` declaration is not guaranteed to receive a corresponding
   default; it is not initialized semantically and can default through runtime
   slot fallback.
3. Semantic analysis does not require a number-returning function to return on
   every path. The IR builder rejects missing fallthrough because the IR return
   instruction has no value. This means validity is stage-dependent.
4. The interpreter and native backend differ for unknown/dynamic values and
   string concatenation behavior.
5. String concatenation is semantically limited to both strings, but interpreter
   runtime code includes dynamic string behavior. The native backend has its own
   lower-level string rules.
6. `is` accepts struct instance checks but not a general reflection model.

## 6. Parser and lexer findings

### Critical

- None of the core lexer/parser paths has a confirmed memory corruption issue
  during the audit. The critical risk is architectural rather than an observed
  crash.

### High

1. **Duplicate brace/legacy grammar**: maintenance burden, two block parsers,
   inconsistent recovery, and mixed-style restrictions.
2. **Incomplete pointer grammar**: parser and analyzer accept forms that IR
   rejects. This is confirmed by source probe.
3. **Reserved-keyword parsing leaks**: identifiers and qualified API names
   require special-case parser exceptions.
4. **Unknown declarations**: accepted through analysis but invalid in native
   lowering.
5. **No first-class source span type**: locations are line/column/file fields,
   not byte/character ranges.

### Medium

- Lexer uses `std::isalpha`/`std::isalnum` with `unsigned char`; Unicode
  identifiers are not a full language feature.
- No documentation comments or annotation syntax.
- No raw/multiline string syntax.
- Numeric literal grammar has no separators or suffixes.
- Block comments are not nested.
- Expression line continuation is intentionally limited and poorly discoverable.

## 7. IR and optimizer assessment

Confirmed capabilities:

- Central opcode metadata.
- Result and control-flow contracts.
- Basic-block CFG.
- Exception-handler and defer metadata.
- IR liveness for blocks and instructions.
- Generic specialization.
- Verifier tests and optimizer tests.
- Constant folding/propagation, unreachable blocks, DCE, CSE, copy and branch
  simplification.

Confirmed weaknesses:

1. No SSA means copy propagation and register reuse require extra ad hoc
   analysis.
2. No explicit conversion nodes.
3. No structured exception region in the CFG; try/defer are metadata side tables.
4. No dominance or phi model.
5. No per-instruction managed-GC stack map.
6. `mayThrow` and call-like classification are conservative but hand-maintained,
   creating maintenance risk as new opcodes are added.
7. Optimizer pass contracts and pass ordering are not independently modeled.
8. Verification can reject a missing return after lowering, but the language
   should reject or prove this in semantic analysis.
9. The verifier does not prove all terminator targets exist for every CFG edge
   or every exception/defer scope invariant.

Estimated complexity:

- SSA introduction: Very high, but likely necessary for a serious optimizer.
- Explicit conversion and phi/region IR: High.
- Precise GC maps: High.
- Pass manager and analysis caching: Medium.
- Semantic all-paths-return validation: Low to medium.

## 8. Native backend and interpreter assessment

### Native backend

Strong areas:

- PE and ELF emitters.
- Windows unwind metadata.
- System V and Windows calling conventions.
- Stack arguments and deferred calls.
- Array/struct/enum runtime support.
- Exception/defer dispatch.

Weak areas:

- Limited register allocation.
- No object files or separate compilation.
- No debugging symbols.
- Native value types are inferred dynamically with hand-written lowering
  branches rather than a formal machine IR.
- Runtime dependencies are copied beside the executable.
- Linux native support is still limited and not equivalent to Windows.
- `native` is an executable generator, not a reusable compiler backend.

### Interpreter

Strong areas:

- Directly executes IR and basic blocks.
- Rich built-in and module dispatch.
- Runtime exceptions/defer and source frames.

Weak areas:

- Interpreter has no separate runtime IR or bytecode stability contract.
- Runtime type coercion can differ from semantic typing.
- No async/concurrency runtime.
- No formal GC barrier API or precise object model independent of C++ runtime.
- Unknown types can execute dynamically even though native rejects them.

## 9. Standard-library integration assessment

The standard library is implemented through several tightly coupled stages:

- Public `.zh` declarations under `stdlib/zp/*`.
- Built-in names registered in `Analyzer.cpp`.
- Interpreter dispatch in `executeStandardLibraryBuiltin`.
- Native imports in `X64CodeGenerator.cpp` and `zgraphics_runtime.dll`.
- C++ implementations under `runtime/`.

The data serialization modules are a good example of complete integration:
CSV, XML, binary, compression, and ZIP have public `.zh` APIs, semantic
registration, interpreter dispatch, native DLL exports, C++ implementations,
unit tests, and CTest integration.

Inconsistencies:

1. Module APIs are represented through generated JSON strings because nested
   arrays/objects are not native ABI values.
2. Array and struct APIs are still platform-specific for native execution.
3. Several public API groups are synchronous and module-oriented but could
   benefit from language-level collections/iterator/function support.
4. Native imports are hard-coded to runtime DLL names and function names.
   There is no generated ABI declaration file or checked import manifest.
5. The interpreter and native backends include many prefix-specific dispatch
   branches. This is maintainable only for a limited builtin set.

Recommendation:

- Define a builtin/FFI declaration table with name, signature, ownership,
  platform availability, interpreter implementation, native library, and
  exception behavior. Generate all registration and dispatch where practical.

## 10. Diagnostics and developer experience

### Strengths

- Diagnostic codes distinguish lexical, syntax, semantic, module, IR, backend,
  and runtime failures.
- Source file, line, and column are attached to most compiler diagnostics.
- Console diagnostics print source lines and carets.
- JSON line diagnostics are available for editor integrations.
- Parser errors identify the unexpected token and expected construct.
- Module diagnostics include owning source files.

### Weaknesses

1. Diagnostic location is not a byte or character span.
2. Suggestions are hard-coded only for a few parser messages.
3. No fix-it, hint, note, secondary-location, or error-chain model.
4. JSON diagnostics do not expose structured sub-diagnostics or related locations.
5. Parser recovery can emit unrelated secondary type/IR errors.
6. Runtime exceptions have frames and source locations, but native runtime
   diagnostics are not generated from a single source-mapped debug artifact.
7. Warnings are not a complete warning policy. The compiler lacks warning
   categories, default levels, or warning-as-error settings.
8. No language server protocol implementation is established in this repository.

## 11. Testing and correctness assessment

The repository has substantial CTest coverage:

- Lexer/parser and semantic fixtures.
- IR verifier and optimizer unit tests.
- Generic, module, native ABI, unwind, array, struct, enum, and GC tests.
- Interpreter/native parity tests.
- Standard-library modules.
- HTTP, SQLite, audio, physics, web, and installer tests.

The full Windows Release CTest run in this audit passed 59/59.

Missing coverage:

1. Many features are tested by compilation but not native execution.
2. Definite-assignment and fallthrough-return negative tests are incomplete.
3. Unknown-type behavior needs a matrix: `zp check`, `zp run`, and `zp build`.
4. Pointer syntax needs explicit expected-negative tests rather than a partial
   example.
5. Function values, closures, async, inheritance, and interfaces have no
   implementation tests because they do not exist.
6. Optimizer correctness is covered in unit tests, but loop, exception, alias,
   GC, and cross-block edge coverage should be expanded.
7. IR verification does not fuzz malformed CFG edges, unreachable terminators,
   or every exception/defer scope invariant.
8. Native backend lacks a cross-platform full-suite host for Linux in this
   Windows environment.
9. No property/fuzz testing for numeric literals, Unicode, parser recovery,
   module cycles, or runtime deserialization.
10. No test verifies symbol/debug metadata because no symbol/debug metadata
   exists.

## 12. Prioritized findings

### Critical

#### C1. No definite-assignment guarantee

- Evidence: declarations set `Symbol.initialized` from whether an initializer
  exists, but the analyzer does not reject reads of uninitialized symbols.
- Consequence: typed variables have implicit runtime values. Observed probe
  `let x: number` printed `0`.
- Solution: define definite initialization. Reject reads before a path assigns
  a value. Decide whether declarations require initialization or whether typed
  variables have explicit optional defaults.
- Complexity: Medium.
- Compatibility: potentially breaking but necessary for correctness.

#### C2. Unknown type leaks into native execution

- Evidence: unknown declarations pass `zp check`; native code rejects unknown
  `say` values.
- Consequence: stage-dependent success and dynamic native behavior.
- Solution: represent unknown/inferable types separately. Require resolution
  or explicit dynamic type support. Never use Unknown as a wildcard in public
  assignment compatibility.
- Complexity: Medium to high.
- Compatibility: breaks programs relying on dynamic declarations.

#### C3. Pointer syntax is publicly accepted but unusable

- Evidence: parser recognizes `&`, `*`, `T*`, and `->`; IR/semantic lowering
  has no runtime pointer representation. Source probe failed.
- Consequence: false language promise and misleading native diagnostics.
- Solution: either implement a complete pointer/reference model or remove
  pointer syntax from accepted type/expression grammar and documentation.
- Complexity: High for safe pointer semantics.
- Compatibility: removal is safer than a partially fake implementation.

#### C4. No precise managed-memory stack maps

- Evidence: native GC uses slot masks and final-use clearing rather than
  per-instruction stack maps.
- Consequence: GC reachability can become conservatively incorrect as register
  allocation and call lowering evolve.
- Solution: model GC roots in typed IR and emit stack maps for each safe point.
- Complexity: High.
- Compatibility: internal, but native ABI layout may change.
- Status: no reproducible GC reachability defect was identified in the existing
  cycle/array/struct stress tests. Precise per-instruction maps remain a
  separate architectural project.

### High

#### H1. No first-class function values

- Evidence: AST and TypeKind include function types, but source syntax and
  runtime call targets do not create closures or callbacks.
- Consequence: callbacks, event APIs, functional collections, observers,
  dependency injection, and coroutines are blocked.
- Solution: implement typed function values and closures with explicit capture
  rules before async APIs depend on them.
- Complexity: Very high.
- Compatibility: additive.

#### H2. Incomplete nullability model

- Evidence: `null`/`nullptr` exist, pointer assignment accepts null, but no
  pointer runtime exists and other custom types have no optional semantics.
- Consequence: null cannot be used as a principled language concept.
- Solution: introduce explicit optional types or reject null outside pointers.
- Complexity: High.
- Compatibility: potentially breaking.

#### H3. Missing all-paths-return validation

- Evidence: analyzer checks the return statement against the return type but
  does not prove every CFG path returns.
- Consequence: source can pass analysis, fail IR verification, or return
  runtime default data if lowering changes.
- Solution: CFG/DFA return analysis in semantic or IR validation.
- Complexity: Medium.
- Compatibility: reject invalid programs earlier.

#### H4. Native backend lacks general register allocation

- Evidence: block-local XMM reuse only.
- Consequence: integer and cross-block values remain stack-oriented; performance
  and code quality do not scale.
- Solution: typed live intervals, GPR/XMM linear scan or graph coloring,
  callee/caller save policy, and register-aware lowering.
- Complexity: Very high.
- Compatibility: internal.

#### H5. No object-file/linked-module architecture

- Evidence: native backend emits standalone PE/ELF executables.
- Consequence: packages cannot produce reusable libraries, incremental
  compilation is absent, and module rebuild work is duplicated.
- Solution: implement IR module artifacts or COFF/ELF object emission and a
  linker abstraction.
- Complexity: Very high.
- Compatibility: additive.

#### H6. No source-map/debug metadata

- Evidence: no DWARF/PDB emission or line table contract.
- Consequence: native breakpoints, locals, stack names, and crash source maps
  are unavailable.
- Solution: source IDs, stable spans, compiler line programs, PE PDB or ELF
  DWARF generation.
- Complexity: High.
- Compatibility: additive.

#### H7. Duplicated brace/legacy syntax implementation

- Evidence: parser branches for both syntax styles and block syntax stack.
- Consequence: bugs require fixes in two grammars and mixed-style restrictions
  are awkward.
- Solution: retain legacy syntax as a compatibility frontend rewrite, while
  parsing one canonical AST grammar.
- Complexity: Medium.
- Compatibility: preserve legacy syntax.

#### H8. Interpreter/native semantic drift

- Evidence: unknown values, string concatenation, character representation,
  native output limits, array support, Linux support.
- Consequence: a successful interpreter run can differ from native behavior.
- Solution: shared type/runtime feature policy and a generated backend capability
  matrix. Expand parity tests.
- Complexity: Medium to high.
- Compatibility: may reject previously dynamic programs.

#### H9. Module and builtin architecture is coupled

- Evidence: prefix dispatch and hard-coded builtin signatures in analyzer,
  interpreter, native lowering, runtime DLL exports, and `.zh` wrappers.
- Consequence: adding a builtin requires changes in several files and can leave
  interpreter/native inconsistency.
- Solution: a central builtin manifest generates or validates all stages.
- Complexity: Medium.
- Compatibility: internal.

### Medium

#### M1. Limited generic constraint system
- No user constraints, traits, associated types, or variance.
- Solution: introduce named constraints and structural trait checks.

#### M2. No overload resolution
- Source names cannot have overload sets.
- Solution: implement overload resolution only after function types and
  stable type-identity work.

#### M3. No integer primitive widths
- Number is a double.
- Solution: add explicit integer types only after integer semantics, literals,
  promotion, overflow, and native ABI are fully specified.

#### M4. Duplicate function and class declaration syntax
- The keyword-heavy block scheme is readable for beginners but inconsistent
  with expression/function type concepts.
- Solution: keep syntax, normalize declaration grammar and remove legacy parser
  duplication.

#### M5. Scope and declaration syntax inconsistencies
- Declarations and executable statements share many AST containers.
- Solution: separate module, declaration, and statement parsers; preserve
  source syntax.

#### M6. No structured diagnostic model
- Source locations are enough for text diagnostics but not IDE tooling.
- Solution: spans, notes, suggestions, error codes, severity, and fix-its.

#### M7. No macro/compile-time facility
- This is a large future feature and not necessary for the first professional
  release.
- Solution: postpone until modules and type APIs are stable.

#### M8. No C ABI/FFI
- Native Windows and Linux backends are standalone executables.
- Solution: define a stable ABI, extern declarations, and platform calling
  convention metadata.

### Low

- Numeric literal separators.
- Raw/multiline strings.
- Documentation comments.
- String interpolation.
- Better formatting/syntax highlighting metadata.
- Warning categories.
- Optional semicolon style cleanup.
- Consistent `public`/`pub` naming, but do not break compatibility.

## 13. Standard-library issues

High-priority API consequences:

- JSON, CSV, XML, archive, binary, and collections expose strings or stringified
  JSON because the type system and native ABI have no generic data objects.
- Header-based CSV requires equal row widths and duplicate-header rejection,
  which is strong but only available through JSON text.
- XML is pugixml-based and bounded, but namespace URI resolution and XPath are
  not public features.
- Binary buffers use hexadecimal strings. This avoids NUL/string ABI problems,
  but is awkward and allocates heavily.
- Compression and archive APIs are synchronous and complete-buffer based.
- Archives are extraction-per-entry rather than recursive extraction.
- Standard-library dispatch is platform and builtin-name specific.

Recommended evolution:

1. First-class byte/buffer and immutable object types.
2. Generic collections and iterators.
3. Function values before callback-based APIs.
4. Centralized builtin ABI metadata.
5. A separate streaming I/O interface before claiming streaming APIs.
6. Optional/resource types before `Result`-style APIs are standardized.

## 14. Comparison with established languages

| Area | Z+ today | Established languages | Matters? | Recommendation |
|---|---|---|---|---|
| Numeric model | Double plus signed 64-bit bit operations | C/C++ fixed widths; Rust fixed widths; Java/C# larger primitive set | High | Add explicit integer/floating types before double-only semantics limit applications |
| Type checking | Typed local declarations plus unknown wildcard | Static languages separate inference and null/unknown | High | Make Unknown explicit only for inference and reject native-unsupported unknown values |
| Generics | Source specialization | Java erasure, C#/CLR, C++ templates/Rust monomorphization | High | Monomorphize existing generics consistently, but cache/analyze specializations |
| Modules | Canonical file graph and standard namespace | Go packages, Rust crates, C# assemblies, Java modules | High | Add manifests, artifacts, cycles, versioned APIs |
| Functions | Top-level/nested declarations | Functions are values in C#, Java, Rust, Go, Swift | Critical | Implement function types and closures |
| Objects | Struct/class without inheritance | C++/Java/C#/Swift inheritance or Rust traits | High | Choose interfaces/traits before inheritance |
| Memory | Tracing GC in interpreter/native supported subsets | Rust ownership, Go GC, C++ resources | High | Keep GC initially, but add explicit ownership and precise roots |
| Errors | Exceptions + defer | Rust Result, C++/Java/C# exceptions, Go errors | High | Keep exceptions short term; add language result types later |
| Pattern matching | Absent | Rust/Swift/C#, limited Java | Medium | Add only after sum types and function values |
| Concurrency | Absent | Goroutines/tasks/Rust ownership/C# async | High | Defer until runtime ownership and closures exist |
| Build system | ZPBuild and ZPM | Cargo, MSBuild, CMake, Gradle | High | Add artifact model and incremental module compilation |
| Diagnostics | Text + JSON, one line at a time | IDE diagnostics with ranges and hints | High | Introduce spans and diagnostic context |
| Native backend | Handwritten x86-64 PE/ELF | LLVM/GCC/MSVC | Medium | Consider LLVM only after IR/type/ABI contracts stabilize |

Z+ should retain its beginner-friendly `start`, `end fn`, and explicit blocks.
It should not imitate C++'s pointer syntax or Java's inheritance system merely
for familiarity. The concrete additions that matter are function values,
definite initialization, explicit numeric types, nullability, ownership,
modules/artifacts, and diagnostics.

## 15. Confirmed defects

| ID | Defect | Evidence | Severity |
|---|---|---|---|
| D1 | Uninitialized typed variables read numeric zero | Direct interpreter probe; **Fixed** by definite assignment | Critical |
| D2 | `let x` passes check but native `say` rejects unknown | Direct check/build probe; **Fixed** by strict Unknown rejection | Critical |
| D3 | Address-of/pointer syntax reaches parser/semantic but fails IR | Direct pointer probe; **Fixed** by semantic rejection | Critical |
| D4 | Return fallthrough passes analysis but fails IR | Direct source probe; **Fixed** with semantic CFG validation and IR literal-true loop lowering | High |
| D5 | No function values despite function type representation | AST/semantic/runtime search | High |
| D6 | Native Linux and Windows aggregate support differs | `docs/BACKEND.md`, native lowering guards | High |
| D7 | Interpreter/native unknown and concatenation behavior differs | Runtime and analyzer code | High |
| D8 | No source/debug metadata | Native writers emit no line tables/PDB/DWARF | High |
| D9 | Managed native GC has no precise instruction stack maps | [BACKEND.md](BACKEND.md), X64 lowering; no reproducible defect found, status remains architectural | Critical |
| D10 | Legacy and brace grammars are duplicated | [Parser.cpp](../compiler/parser/Parser.cpp) | Medium |

## 16. Future architecture

### 16.1 Prerequisites

Before LLVM or an incremental compiler:

1. Stable source snapshots and spans.
2. Stable diagnostic context.
3. Separate declaration analysis from execution lowering.
4. Explicit initialization and type resolution states.
5. All-paths return and exhaustiveness analysis.
6. Stable typed IR invariants.
7. Runtime ABI and GC-root metadata.
8. Capability declarations for interpreter/native features.

### 16.2 LLVM decision

LLVM is not justified merely for PE/ELF generation. Z+'s immediate backend
problems are:

- No general register allocator.
- No SSA IR.
- No machine-independent lowering for conversions.
- No stable object/module format.
- No ABI metadata.
- No debugger/GC integration.

Once SSA, explicit conversions, a GC contract, and platform-independent machine
lowering exist, LLVM or another mature backend can improve optimization and
code generation. Before those prerequisites, replacing PE/ELF writers with LLVM
would hide language and runtime bugs behind a larger dependency.

### 16.3 Cross-platform architecture

- Separate language semantics from host runtime capabilities.
- Provide one capability manifest for arrays, GC, string, file, networking,
  audio, physics, graphics, and native ABI.
- Reject unsupported native combinations in one backend gate.
- Do not maintain separate truth tables in parser/analyzer/lowering/stdlib.

### 16.4 Memory model

The current tracing GC is a valid starting point. It should evolve through:

1. Typed root metadata.
2. Per-instruction stack maps.
3. Managed/primitive type separation.
4. Resource types or explicit `defer` discipline.
5. Optional/movable ownership for later native performance.

### 16.5 Module artifacts

ZPBuild and ZPM should remain separate from compiler module resolution initially.
The compiler needs:

- Canonical module IDs.
- Reusable semantic summaries.
- IR/module artifacts.
- Dependency/interface hashes.
- Incremental invalidation.
- Stable ABI hashes.

## 17. Recommended implementation roadmap

### Phase 1: Correctness (0-2 months)

1. Implement definite-assignment diagnostics.
2. Remove pointer syntax or implement a complete pointer model.
3. Eliminate Unknown wildcard assignment behavior.
4. Add all-paths-return validation.
5. Expand negative tests for unknown/uninitialized/missing-return/pointer cases.
6. Centralize capability checks for interpreter/native/Linux/Windows.

### Phase 2: Core language (2-5 months)

1. Function types and closures.
2. Structured source spans and diagnostic notes/fix-its.
3. Explicit numeric primitive families.
4. Optional/nullability decision.
5. Remove parser legacy duplication behind a compatibility frontend.
6. Central builtin manifest.

### Phase 3: Professional abstractions (5-9 months)

1. Traits/interfaces or a final inheritance model, not both by accident.
2. Generic constraints tied to traits.
3. Overload resolution after function types stabilize.
4. Iterators and collection protocol.
5. Result/error model.
6. C ABI declarations and FFI.

### Phase 4: Compiler infrastructure (9-15 months)

1. SSA or equivalent data-flow IR.
2. General liveness and GPR/XMM register allocation.
3. Explicit conversions.
4. Precise GC stack maps.
5. Pass manager and analysis cache.
6. Object-file emission and module artifacts.

### Phase 5: Toolchain and portability (ongoing)

1. Debug source maps/DWARF/PDB.
2. Incremental compilation.
3. Language server protocol.
4. Cross-platform runtime capability matrix.
5. Profiler and test tooling.
6. LLVM evaluation after prerequisites.

## 18. Testing recommendations

Add dedicated suites for:

- Lexer Unicode and malformed numeric literals.
- Parser recovery and mixed brace/legacy syntax.
- Definite assignment on all CFG paths.
- Missing fallthrough returns.
- Unknown declarations across `check`, `run`, and `build`.
- Pointer accepted/accepted-negative matrix.
- Generic recursive and conflicting specialization.
- Function type and closure capture once implemented.
- IR dominance, terminator targets, exception edges, and GC roots.
- Optimizer alias and GC regressions.
- Interpreter/native output and runtime parity.
- Linux and Windows backend capability parity.
- Native crash/debug symbol source mapping.
- Module cycle, ambiguous name, alias, and package resolution.
- Standard-library runtime exceptions and platform availability.

## 19. Final assessment

Z+ has a complete enough front end and runtime to be used for focused programs,
but it is not yet at a professional language stability threshold. The
repository's recent work is materially advanced: IR verification, generics,
native ABI, PE unwind, managed arrays/structs, standard library, ZPBuild, and
ZPM are substantial.

The next language development should not be adding syntax breadth. It should
be eliminating semantic ambiguity:

1. Unknown and uninitialized values.
2. Pointers and nulls.
3. Return-path correctness.
4. Function values.
5. Precise memory/GC semantics.
6. A formal builtin/ABI manifest.

After those foundations, Z+ can safely add inheritance/traits, async,
concurrency, object artifacts, debugger support, and a mature backend.
