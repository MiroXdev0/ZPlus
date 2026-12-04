# Z+ Language Improvement Plan

Plan date: 2026-12-01

This plan addresses five coordinated language evolution findings: canonical
blocks, function types and closures, null/reference semantics, return-type
syntax, and the larger type-system foundation.

## Implementation status

- **Finding 1 — block grammars: Completed.** Brace syntax is canonical; legacy colon/`end` syntax
  remains accepted with deprecation warnings and cannot be mixed with braces.
- **Finding 4 — return syntax: Completed.** `: returnType` is canonical; `-> returnType` remains
  temporarily accepted with deprecation warnings.
- **Finding 2 — function types/closures: Partially completed.** Function types are implemented in parsing, semantic analysis, IR lowering,
  interpreter execution, and named-function native dispatch. Lambdas and
  snapshot-capture closures execute in the interpreter. Windows x64 supports
  closures in function/root scopes, but deliberately rejects closure creation
  in nested scopes and function-returning closures. Linux native compilation
  rejects closure creation.
- **Finding 3 — null/reference model: Partially completed.** `T?` parsing, semantic type representation, dedicated
  runtime null handling, equality, interpreter execution, and Windows x64
  primitive lowering are implemented. Optional coalescing/unwrapping and
  native aggregate optional handling remain future work.
- **References:** Deferred. Raw `T*`, address-of, dereference, and `->` remain
  unsupported and are rejected semantically. Struct and array alias semantics
  remain supported without exposing raw pointers.
- **Finding 5 — type system: Partially completed.** Strict Unknown boundaries and function/optional TypeKinds
  are implemented, but explicit numeric type families, traits, tuples, and sum
  types remain future work.

## 1. Verified current behavior

### 1.1 Block grammars

The brace grammar is documented as the official form:

```zp
start {
    fn add(a: number, b: number): number {
        return a + b
    } end fn
} stop
```

The parser in [Parser.cpp](../compiler/parser/Parser.cpp) still implements
legacy colon/`end` branches for `start`, `if`, `while`, `repeat`, `for`,
`switch`, `try`, `defer`, `struct`, `class`, `enum`, `namespace`, and functions.
The parser rejects mixing brace and legacy styles in nested blocks.

Relevant files:

- [Parser.cpp](../compiler/parser/Parser.cpp)
- [Parser.hpp](../compiler/parser/Parser.hpp)
- [AST.hpp](../compiler/parser/AST.hpp)
- [docs/syntax.md](../docs/syntax.md)
- [MODULES.md](../MODULES.md)

### 1.2 Return-type syntax

Function declarations currently accept both:

```zp
fn add(a: number, b: number): number {
    return a + b
} end fn
```

and, in legacy parsing:

```zp
fn add(a: number, b: number) -> number:
    return a + b
end
```

The canonical colon form is already used in current examples and standard
library declarations. `->` is only an alternative in the parser.

### 1.3 Function types and closures

Function types and named function values are implemented. AST lambda expressions
lower to synthetic named functions, and the runtime represents named functions
and closures as distinct values. Named function values and lambdas execute in
the interpreter and Windows x64 native backend for supported scopes. Captures
are copied by value when a closure is created; captured heap handles are traced
by both managed heaps. Each invocation receives its own copy of the captured
values, so assignments to captures do not update the source variable or persist
across invocations. The Windows backend rejects closure creation in nested
scopes because native invocation from those CFG scopes is not yet reliable.
Linux native compilation rejects all closure creation because it does not yet
have the Windows managed-runtime closure ABI.

### 1.4 Null and reference model

The lexer recognizes `null` and `nullptr`. The semantic type system has
`TypeKind::Null`, `TypeKind::Pointer`, and `TypeKind::Optional`; optional `T?`
types are lowered by the IR and represented distinctly from false in the
runtime. `T? == null` is checked semantically and executed in interpreter/native
primitive probes.

Pointer syntax is recognized in:

- AST and parser type suffix `T*`
- unary `&` and `*`
- `->` member access

The implementation now rejects pointer types and pointer operations at semantic
analysis. It should not be described as partially implemented until a dedicated
runtime and lifetime model exists.

### 1.5 Incomplete type architecture

The current type representation contains:

- Unknown
- Number
- String
- Character
- Boolean
- Void
- Null
- Array
- Pointer
- Function
- Custom
- TypeParameter

Unknown is now strict for assignments and operators, but there is no explicit
dynamic type node. Numeric values are double-only. Generic constraints are
limited to `number` and `equatable`. Function types exist internally but are
not emitted by source type parsing.

Relevant files:

- [Type.hpp](../compiler/semantic/Type.hpp)
- [Type.cpp](../compiler/semantic/Type.cpp)
- [Analyzer.cpp](../compiler/semantic/Analyzer.cpp)
- [IR.hpp](../compiler/ir/IR.hpp)
- [Runtime.cpp](../runtime/Runtime.cpp)

## 2. Coordinated final design

### Finding 1: canonical blocks

**Final behavior**

- Brace syntax is canonical.
- Matching terminators remain required.
- Legacy colon syntax remains accepted for compatibility until a deprecation
  policy is adopted.
- Legacy syntax emits a warning instead of appearing silently equivalent.
- Parser mismatches identify the opened block and expected closing form.
- No new grammar should be added to both colon and brace paths.

**Canonical examples**

```zp
start {
    if true {
        say("brace syntax")
    } end if
} stop
```

**Migration**

- Legacy `start:` -> `start {` + `} stop`
- Legacy function colon -> `{` + `} end fn`
- Legacy `if`/`while`/`for` colon -> `{` + matching `end`
- Legacy `struct`, `class`, `enum`, and `namespace` similarly gain braces.

**Implementation**

- Keep legacy parser branches temporarily, but route them to braced AST/body
  construction where practical.
- Add parser warnings for legacy block entry.
- Add a warning policy for exact terminators.
- Add negative tests for mismatched, missing, duplicated, and unexpected
  terminators.

**Unresolved maintainer decision**

- When should legacy syntax stop being accepted?
- Recommended: deprecate now, remove only in a future major language version.

### Finding 2: function types and closures

**Final syntax**

Use Z+'s existing `fn` and `:` style:

```zp
fn(number): number
fn(number, string): boolean
fn(): void
```

For lambda expressions:

```zp
let transform: fn(number): number =
    fn(value: number): number {
        return value * 2
    } end fn

say(transform(10))
```

This uses Z+'s existing `fn` declaration vocabulary instead of introducing a
separate arrow-lambda or pipe syntax.

**Capture semantics**

- Captures are snapshot-by-value.
- Captured mutable variables keep their value at closure creation, not a live
  reference to the original variable.
- Each invocation receives a fresh copy; mutation inside one invocation is
  local to that invocation and does not persist to later calls.
- Captured values remain live until the closure is collected.
- Capturing loop variables captures the lexically distinct binding, not a
  reused implementation slot.

**Runtime representation**

The interpreter closure object contains:

- synthetic function name
- an ordered list of captured values

Named function values require a function-reference variant or direct function
descriptor.

The Windows x64 native backend uses:

- tagged closure handles containing a function index and ordered captures
- indirect-call dispatch to the synthetic lambda function
- hidden capture parameters with unique lexical bindings
- managed roots and GC tracing for closures and captured managed handles

Linux remains unsupported for closures: it has no equivalent closure runtime
ABI or managed closure-handle implementation, and compilation is rejected.

Windows/interpreter basic lambda invocation and one-value/multiple-value
snapshot captures have parity coverage. Escaping closures have interpreter
coverage. The Windows backend rejects nested-scope closure creation and
functions that return a closure instead of generating code that can crash.
Linux closures, native escaping/heap-capture stress, and nested closure
environments remain incomplete.

### Finding 3: null/reference model

**Final behavior**

Z+ should have a dedicated null value and explicit nullable types.

Source syntax:

```zp
let name: string? = null
let fallback: string = name ?? "Z+"
```

But Z+ has no null-coalescing operator today. An optional implementation
should introduce `T?` and `optional<T>` only after the runtime and native ABI
support it. Raw pointer syntax will not be enabled without a complete ownership
model.

For this implementation phase:

- `null` and `nullptr` remain literals.
- Null is stored distinctly in the runtime variant rather than false.
- Null is assignable only to an explicitly nullable/pointer type.
- `T?` should be the canonical source syntax.
- `optional<T>` may be the internal representation and future public name.
- Raw `T*`, `&`, `*`, and `->` remain unsupported and report semantic errors.
- Struct and array references retain the language's existing reference semantics.
- Mutation through a struct/array alias remains supported.

**Diagnostics**

- `cannot assign null to non-nullable 'T'`
- `dereference of non-nullable or missing optional value`
- `optional value was not checked before use`
- `pointer syntax is not implemented`

**Runtime**

- Add an explicit null variant instead of treating null as false.
- Add optional tagging or an internal optional variant.
- Keep native managed handles separate from null handles.
- Reject pointer operations before IR generation.

**Known limitation**

Full `T?` semantics require sum/optional runtime representation. Raw pointers
remain intentionally unsupported until a lifetime and unsafe-context model
exists.

### Finding 4: return-type syntax

**Canonical syntax**

Use the established Z+ form:

```zp
fn add(a: number, b: number): number
```

Omitted return types mean `void`.

**Compatibility**

- Keep `-> number` accepted only temporarily.
- Emit a deprecation warning.
- Do not permit `->` in new brace code documentation or examples.
- Recommend removal in the next major syntax policy.

**Function types**

The canonical function type syntax will use the same return form:

```zp
fn(number, number): number
fn(): void
```

**Diagnostics**

- Arrow syntax warning.
- Missing or mismatched return type diagnostic.
- No ambiguity between parameter colon and return colon.

### Finding 5: type-system foundation

**Representation**

Retain the existing `Type` model but refine:

- remove Unknown-from-valid wildcard matching
- distinguish unresolved type, omitted type, and dynamic type
- separate nullability from custom/pointer kinds
- add function types
- add optional types
- add explicit numeric type families in a separate stage

**Numeric types**

Phase:

1. Preserve `number` as IEEE-754 double for compatibility.
2. Add explicit integer/floating suffixes or constructors only after conversion
   semantics are documented.
3. Add `int32`, `int64`, `float32`, `float64` only with overflow and promotion
   rules.
4. Add explicit conversion syntax such as `number(...)`, but only after all
   conversion paths are typed.

**Generic constraints**

- preserve `number` and `equatable`
- prepare for named traits/interfaces
- never let Unknown satisfy a constraint
- preserve substitution and unresolved diagnostic paths

**Future compound types**

- tuples
- records/objects
- sum types
- traits/interfaces

These should be AST/TypeKind additions, not ad hoc parser-special cases.

## 3. Implementation stages

### Stage A: grammar and diagnostics

Changes:

- parser legacy warning support
- canonical brace behavior already established
- return syntax canonicalization
- pointer/null syntax semantic rejection
- mismatched terminator diagnostics

Tests:

- mixed block syntax
- mismatched terminators
- missing terminators
- unexpected terminators
- arrow return syntax deprecation
- canonical return syntax

### Stage B: type foundation

Changes:

- introduce explicit null/optional type states
- add AST function-type nodes
- reject unresolved types in assignments, calls, operators, and generics
- keep defaulted struct initialization tracked

Tests:

- invalid null assignments
- unresolved function targets
- invalid generic call signatures
- function signature mismatch

### Stage C: function references

Changes:

- named function value identifiers
- function-value type assignment
- passing named functions as arguments
- returning named functions
- direct-call optimization for known targets

Tests:

- named function to parameter
- named function return
- incompatible signature
- generic function value

### Stage D: closures

Changes:

- lambda AST and parser syntax
- synthetic lambda functions
- capture analysis
- interpreter closure variant
- native closure handles and indirect calls
- GC closure roots

Tests:

- immutable capture
- mutable capture
- nested closure
- closure passed and returned
- closure lifetime and collection
- interpreter/native parity

### Stage E: optional/null runtime

Changes:

- dedicated runtime null variant
- optional/nullable representation
- null checks
- native null ABI

Tests:

- null literal
- null assignment
- `T?` initialization
- invalid dereference
- optional generic and array behavior

## 4. Compatibility policy

| Item | Policy |
|---|---|
| Colon/`end` blocks | Accepted with deprecation warnings |
| `->` return type | Accepted temporarily with warning |
| Pointer syntax | Rejected semantically; no compatibility promise |
| Named function values | Additive |
| Lambdas | Additive |
| Closure captures | By immutable value or mutable reference, documented |
| `T?` optional | Additive, no nullable defaults |
| `number` | Preserved as double |
| Unknown declaration | Rejected for native use and undefined operators |
| Legacy `import/export` | Existing parser-only compatibility, not loading |

## 5. Required tests

### Blocks

- brace canonical examples
- legacy warning
- mismatched `end fn`
- missing terminator
- duplicate terminator
- unexpected terminator
- no mixed-style nested blocks

### Return syntax

- canonical colon return
- arrow compatibility warning
- omitted void return
- missing non-void return
- all branch/switch/while paths

### Function types

- parameter function type
- return function type
- function type mismatch
- passing named function
- returning named function
- generic function value

### Closures

- immutable capture
- mutable capture
- nested capture
- escaping closure
- closure in array/struct
- closure collection
- interpreter/native parity

### Null/optional

- null literal
- non-null assignment rejection
- nullable assignment
- optional generic type
- null array/struct field
- interpreter/native parity

## 6. Known risks

- Closure native lowering requires a runtime closure ABI and GC roots.
- Captured mutable variables may require heap-backed environment slots.
- Optional representation will interact with arrays, structs, functions, and
  native ABI.
- Legacy parser removal will be the only high-risk language migration.
- Returning closures from native functions will require indirect call metadata.
- Linux native support should remain explicit and should not claim parity before
  runtime closure support is executed on Linux.

## 7. Maintainer decisions

1. Should legacy colon syntax remain indefinitely or end with a major version?
2. Should mutable captures be explicit, for example `capture value byRef`,
   rather than automatic?
3. Should `T?` or `optional<T>` be canonical?
4. Should null coalescing be `??`, `or`, or a standard-library helper?
5. Should pointers remain permanently unsupported?
6. Should closures use immutable captures by default?
7. Should lambda syntax use `fn(...)` as proposed or a different Z+ spelling?
