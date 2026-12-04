# Z+ Syntax and Language Design Audit

Audit date: 2026-12-01

Scope: actual Z+ syntax and language design. This report is read-only. It does
not propose implementation details for compiler internals and does not modify
the compiler or standard library.

## 1. Executive summary

Z+ has a recognizable, beginner-oriented syntax, but it is still in a migration
between two language grammars. The brace form is the official form, while the
colon/`end` form remains implemented and partially duplicated in the parser.
This creates an avoidable tension between being approachable and being
coherent.

Z+'s strongest design choices are:

- one explicit program entry block: `start { ... } stop`
- familiar lowercase primitives and `let`/`const`
- explicit function names and block bodies
- parenthesized calls, bracket indexing, and dot member access
- positional struct construction
- explicit `pub` module visibility
- braces plus block-kind terminators that are more verbose but easier to recognize
- range and array `for-in` loops in addition to C-style loops
- a broad standard library with canonical `zp.*` imports

Z+'s largest syntax-design risks are:

1. **Duplicate block grammars.** Braced and colon/`end` forms are both
   supported and can be mixed only with restrictions.
2. **Duplicate function return syntax.** `): number` and `-> number` both exist.
3. **The syntax advertises incomplete features.** Pointer types and operators,
   `public`, dotted custom types, casts, scope resolution, `match`, and legacy
   `import`/`export` create false expectations.
4. **Block termination is more ceremonial than necessary.** Z+ requires both
   `}` and `end fn`, `end if`, `end while`, and similar terminators.
5. **The type system is incomplete.** There are no function types, closures,
   usable nullability, tuples, explicit integer widths, or named-value types.
6. **Declaration syntax is split across functions, variables, structs, classes,
   enums, namespaces, and modules.** The core forms are consistent, but field
   syntax and class visibility have special rules.
7. **String and character syntax is limited.** There is no interpolation, raw
   string, multiline string, multiline comment treatment, or character escape
   database beyond the lexer list.
8. **The standard library has to encode structured values as JSON strings**
   because the language has no general object-literal or record display syntax.

There is no repository file named `SYNTAX.md`. The actual authoritative syntax
reference is [docs/syntax.md](../docs/syntax.md). The language docs and parser
mostly agree, but a few sections are stale: pointer syntax is currently rejected
semantically, and `public` is reserved and partially accepted in class syntax
but not consistently public module syntax.

Overall verdict: Z+ has a coherent beginner-readable core, but it is not yet a
single grammar with a stable professional identity. The immediate goal should
be grammar consolidation and foundational missing types, not more surface
constructs.

## 2. Existing syntax inventory

### 2.1 Program structure

```zp
start {
    say("Hello")
} stop
```

- Exactly one top-level `start` block.
- Executable statements cannot appear at file scope.
- Functions and aggregates belong inside `start` or namespaces.
- `.zh` modules contain declaration-only `start` blocks.
- Braces are official; legacy `start:` / `stop` remains accepted.
- `end <block-kind>` is required after a braced block.

Evidence:

- Program grammar: [docs/syntax.md](../docs/syntax.md):52-82
- Program parser: [Parser.cpp](../compiler/parser/Parser.cpp):772
- Module declaration-only rule: [MODULES.md](../MODULES.md):48-56

### 2.2 Declarations

```zp
let value: number = 10
const name: string = "Z+"
let inferred = value + 1
```

- `let` is mutable.
- `const` requires an initializer.
- Type annotations use `name: type`.
- Array suffixes use `[]`.
- Pointer suffixes use `*`, but pointer syntax is now semantically unsupported.
- A declaration without type or initializer is allowed syntactically and
  becomes a correctness concern rather than a useful dynamic-type feature.

Evidence:

- Syntax: [docs/syntax.md](../docs/syntax.md):135-180
- Variable AST: [AST.hpp](../compiler/parser/AST.hpp):870
- Variable parser/analyzer: [Analyzer.cpp](../compiler/semantic/Analyzer.cpp)

### 2.3 Functions

```zp
fn add(left: number, right: number): number {
    return left + right
} end fn

fn greet(name: string = "friend"): string {
    return "Hello " + name
} end fn
```

- Functions use `fn name(parameters)`.
- Parameters use `name: type`.
- Defaults use `name: type = value`.
- The official return form is `): number`.
- The legacy `-> number` form is also parsed.
- Missing parameter types and missing return annotations produce `unknown` /
  `void` behavior.
- No source-level overload syntax.
- No variadic source functions.
- No function values or lambdas.

Evidence:

- Function syntax: [docs/syntax.md](../docs/syntax.md):276-350
- Dual return parser: [Parser.cpp](../compiler/parser/Parser.cpp):1423
- Function AST: [AST.hpp](../compiler/parser/AST.hpp):1145

### 2.4 Control flow

```zp
if value > 0 {
    say("positive")
} else if value == 0 {
    say("zero")
} else {
    say("negative")
} end if

while value < 10 {
    value++
} end while

for index in 0..10 {
    say(index)
} end for

for (let i: number = 0; i < 10; i++) {
    say(i)
} end for
```

- `if`, `else if`, and `else`.
- `while`.
- `repeat(count)`.
- Range and array `for-in`.
- C-style `for`.
- `break` and `continue`.
- `switch` without fallthrough.
- `try` / `catch` / `throw`.
- `defer` for one direct call.

Evidence:

- Syntax examples: [docs/syntax.md](../docs/syntax.md):351-445
- Loop parsers: [Parser.cpp](../compiler/parser/Parser.cpp):919
- Switch parser: [Parser.cpp](../compiler/parser/Parser.cpp):3771

### 2.5 Types

Implemented source types:

- `number`
- `string`
- `char` / `character`
- `boolean` / `bool`
- `void`
- arrays: `number[]`, `number[][]`
- custom structs/classes/enums
- generic types
- pointer spelling `T*` in grammar

Not implemented:

- a real integer/floating type split
- optional / nullable types
- tuples
- named record literals
- function types
- closures
- traits/interfaces
- operator overloads
- explicit casts
- sum types

Evidence:

- Primitive spellings: [docs/syntax.md](../docs/syntax.md):159-170
- Number-as-double semantics: [docs/syntax.md](../docs/syntax.md):198-213
- Pointer status: [docs/syntax.md](../docs/syntax.md):597-609
- Missing inheritance and function values: [docs/syntax.md](../docs/syntax.md):593-595

### 2.6 Expressions

Z+ supports:

- assignment and compound assignment
- ternary `?:`
- logical keywords and symbols
- bitwise operators
- equality and comparisons
- arithmetic and modulo
- prefix and postfix increment/decrement
- function calls
- array indexing
- dot member access
- pointer-member spelling `->`

Evidence:

- Operator inventory: [docs/syntax.md](../docs/syntax.md):215-268
- Precedence: [docs/syntax.md](../docs/syntax.md):768-788
- Expression parser: [Parser.cpp](../compiler/parser/Parser.cpp):2004

### 2.7 Modules

```zp
use zp.math as math
use "helpers.zh" as helpers

start {
    say(math.sqrt(144))
    say(helpers.value)
} stop
```

- `use` is file-based.
- Standard imports use dotted names.
- Aliases use `as`.
- Relative `.zh` imports resolve from the importing file.
- Module declarations live in declaration-only `start` blocks.
- Public declarations use `pub`.
- Legacy `import` and `export` are parsed but do not provide modern loading
  or export semantics.

Evidence:

- Module syntax: [MODULES.md](../MODULES.md):1-46
- Standard modules: [stdlib/README.md](../stdlib/README.md):1-20
- `use` parser: [Parser.cpp](../compiler/parser/Parser.cpp):4633
- Legacy import parser: [Parser.cpp](../compiler/parser/Parser.cpp):4567

### 2.8 Literals

Z+ supports:

- decimal, fraction, scientific, hex, and binary numbers
- double-quoted strings
- single-quoted character literals
- lowercase booleans
- `null` and `nullptr`
- array literals
- enum and struct construction expressions

It does not support:

- string interpolation
- raw strings
- multiline strings
- numeric separators
- explicit integer/floating literals
- object/map literals
- tuple literals
- byte literals
- named struct literals

Evidence:

- Literal forms: [docs/syntax.md](../docs/syntax.md):197-213
- String and character lexer: [Lexer.cpp](../compiler/lexer/Lexer.cpp):535
- No interpolation: [docs/syntax.md](../docs/syntax.md):268-270

## 3. Actual syntax problems

### Critical 1 — Z+ has two block grammars

**Existing syntax**

Official:

```zp
start {
    fn add(a: number, b: number): number {
        return a + b
    } end fn
} stop
```

Legacy:

```zp
start:
    fn add(a: number, b: number): number:
        return a + b
    end
stop
```

**Why problematic**

The parser implements both forms, but the migration rule forbids mixing styles
within one block. That means Z+ is not simply one grammar with optional syntax;
it is two grammars that share AST nodes but have separate parser paths.

Consequences:

- Beginners must learn two meanings of `end`.
- Tools and formatters need to support both.
- Parser recovery differs between forms.
- Tests and examples can drift.
- New syntax will need to be implemented twice unless the parser is refactored.

Evidence:

- Migration rules: [docs/syntax.md](../docs/syntax.md):80-126
- Separate braced and legacy branches: [Parser.cpp](../compiler/parser/Parser.cpp):772

**Proposal**

- Make braces the canonical grammar.
- Internally parse legacy syntax as a compatibility frontend or migration mode.
- Deprecate colon/`end` syntax in diagnostics.
- Do not require users to keep converting blocks between two styles.

**Compatibility**

Non-breaking if legacy remains temporarily. Removing legacy is breaking for
existing `.zp` and `.zh` files.

**Worth implementing**

Yes. This is the highest-leverage syntax cleanup.

### Critical 2 — No function types or closures

**Existing syntax**

Z+ can declare named functions:

```zp
fn transform(value: number): number {
    return value * 2
} end fn
```

But this is not a first-class value:

```zp
let callback = transform
```

is not a complete language feature, and the AST contains function declarations
but no lambda node.

**Why problematic**

Without first-class functions, Z+ cannot express:

- callbacks
- higher-order APIs
- event handlers
- functional collections
- async continuations
- dependency injection through values
- concise command/strategy patterns

The standard library consequently must expose operations through names or JSON
configuration instead of callbacks.

Evidence:

- Function values are explicitly absent: [docs/syntax.md](../docs/syntax.md):593-595
- AST function declarations exist, but no lambda/closure node exists in
  [AST.hpp](../compiler/parser/AST.hpp)
- `TypeKind::Function` exists internally, but source syntax has no function
  type grammar.

**Proposal**

Add function types after the existing declaration style is stabilized:

```text
fn(number): number
fn(number, number): number
fn(string, number): void
```

And a Z+-style lambda:

```zp
let double = fn(value: number): number {
    return value * 2
} end fn
```

The exact lambda syntax is a maintainer decision. Z+ should avoid introducing
a second incompatible `fn` grammar if function declarations remain `fn name`.

**Compatibility**

Additive.

**Dependencies**

- closure capture rules
- function type representation
- managed captures
- native ABI for function handles
- exact callback root tracking

### Critical 3 — Null, pointers, and references have no coherent language model

**Existing syntax**

```zp
let value = null
let pointer: number* = &value
```

Z+ has `null` and `nullptr`, pointer AST types, unary `&` and `*`, and `->`
tokens. The implementation now rejects pointer syntax semantically.

**Why problematic**

Three concepts are blurred:

- a null literal
- pointer/reference types
- optional values
- no documented ownership or lifetime rules

This is a public false syntax surface. It leaves no safe null-safe model and
makes it unclear whether `null` is an optional, an untyped value, or a pointer
constant.

Evidence:

- Null literals: [Lexer.cpp](../compiler/lexer/Lexer.cpp):69
- Pointer AST grammar: [AST.hpp](../compiler/parser/AST.hpp):269
- Pointer parser: [Parser.cpp](../compiler/parser/Parser.cpp):2863
- Documentation currently claims partial pointer support:
  [docs/syntax.md](../docs/syntax.md):597-609

**Proposal**

- Remove public `T*`, `&`, `*`, and `->` syntax unless a complete pointer model
  is implemented.
- Keep `null` only if paired with an explicit optional or nullable type.
- Prefer `T?` or a named `optional<T>` model, not raw pointer semantics.

**Compatibility**

Pointer code did not pass the compiler before the syntax correction and should
not be considered supported. Removing stale grammar is therefore low practical
risk, though existing source that intended pointers should be migrated.

**Worth implementing**

Yes, but optional types are more valuable than raw pointers.

## 4. High-priority findings

### High 1 — Return-type spellings should be unified

**Existing syntax**

```zp
fn add(a: number, b: number): number {
    return a + b
} end fn
```

The parser also accepts:

```zp
fn add(a: number, b: number) -> number:
    return a + b
end
```

**Why problematic**

Z+ has one concept, a return type, written in two syntaxes. This is not a strong
identifying feature and forces documentation, tooling, and examples to handle
both.

**Proposal**

Canonicalize to `fn name(...): returnType`.

Keep `-> returnType` as a deprecated compatibility spelling outside the brace
grammar. If a future style chooses `->`, use it consistently for functions,
closures, and function types.

**Compatibility**

Non-breaking if `->` remains accepted.

### High 2 — Missing return types mean `void` by convention

**Existing syntax**

```zp
fn announce(message: string) {
    say(message)
} end fn
```

This function is void. Z+ does not infer whether the body returned a value.

**Why problematic**

Omitting a return annotation is explicit, and Z+ favors explicitness, so this
is defensible. However, large professional codebases benefit from a clear rule:

- a missing return type means void
- a function that returns a value must declare it

Z+ already follows this in its docs. The issue is not the convention but the
fact that ordinary examples do not show whether omitted return types are void
or inference.

**Proposal**

- Keep omitted return annotations meaning void.
- Add a clear diagnostic for a value return in a void function.
- Consider `infer` or `: auto` only in a later type-system revision.

**Compatibility**

Mostly non-breaking. `infer` would be additive.

### High 3 — `catch` binding syntax has two spellings

**Existing syntax**

```zp
catch error {
}
```

and:

```zp
catch(error) {
}
```

**Why problematic**

One construct has two spellings with no semantic benefit. The legacy form also
uses different grammar behavior.

**Proposal**

Standardize on `catch error { ... }`, with no parentheses.

**Compatibility**

Keep parenthesized catch as a deprecated alias.

### High 4 — `defer` accepts only one direct call

**Existing syntax**

```zp
defer {
    cleanup()
} end defer
```

This is restricted to one direct named call and no arbitrary statements.

**Why problematic**

The syntax implies a general cleanup block, but its semantics are deliberately
limited.

**Proposal**

Add arbitrary statements once closure/block semantics and cleanup failure
rules are ready. Until then, keep `defer call(...)` as the only syntax or
document it as deliberately minimal.

**Compatibility**

Arbitrary statements are additive. The restricted syntax can remain accepted.

### High 5 — Switch is verbose and nested

**Existing syntax**

```zp
switch value {
    case 1 {
        say("one")
    }
    default {
        say("other")
    }
} end switch
```

**Why problematic**

The switch already has no fallthrough, so each case should not need another
block unless Z+ explicitly wants a block-scoped value.

**Proposal**

Keep it for now. A future switch should support:

- direct case bodies without redundant braces
- pattern matching separate from switch
- exhaustiveness for enum types

Do not replace switch with match prematurely until sum types and enum
exhaustiveness exist.

**Compatibility**

Add direct case syntax; retain braced case syntax.

### High 6 — `pub` and `public` are inconsistent

**Existing syntax**

- Module declarations use `pub`.
- Class member parser also treats `public` as an alias for `pub`.
- Module parser consumes `pub` only in `parsePublicDeclaration`.
- Documentation says `public` is reserved but not supported.

**Why problematic**

The language presents two spellings for one concept, and module declarations
do not use both in exactly the same way.

**Proposal**

- Standardize on `pub` for Z+'s established compact syntax.
- Optionally reserve `public` for deprecation compatibility.
- Never document `public` as a supported alternative unless it is accepted
  consistently by module and class declarations.

**Compatibility**

Keep `public` accepted in class syntax temporarily; add module `public`
consistency only if it is unambiguously adopted.

### High 7 — Legacy `import` and `export` are misleading

**Existing syntax**

```zp
import math
export fn
```

The actual compiler only treats these as parsed constructs. `use` is the real
module-loading mechanism.

**Proposal**

- Deprecate `import` and `export`.
- Keep `use` and `pub` as the canonical module system.
- Remove or reject legacy constructs after a migration period.

**Compatibility**

Breaking only after a migration period.

### High 8 — The language docs still advertise unsupported pointers

**Existing documentation**

The syntax reference describes pointer types and address-of syntax, but the
current semantic analyzer rejects `T*`, `&`, `*`, and `->`.

**Proposal**

- Immediately update the syntax reference to say pointer syntax is unsupported.
- Remove pointer examples.
- Add optional types or references only in a later language proposal.

**Compatibility**

Low practical compiler risk because pointer programs do not pass `zp check`.
Documentation compatibility is the main issue.

## 5. Medium-priority findings

### Medium 1 — Variable declaration form is inconsistent across aggregate types

```zp
let name: string = "Z+"
const title: string = "Z+"
```

but:

```zp
struct Box {
    value: number
} end struct

class Player {
    health: number = 100
    fn heal() { }
} end class
```

Struct fields and class fields omit `let`/`const`, but classes alone accept
optional `let` before a field:

```zp
let health: number = 100
```

This is understandable because fields are declarations, not locals, but the
grammar should choose one style.

**Proposal**

- Keep struct fields and class fields declaration-only.
- Remove optional `let` from class fields.
- Use visibility plus `: type`/initializer consistently.

**Compatibility**

Deprecate optional `let` first.

### Medium 2 — Duplicate aliases for the same concept

Z+ has:

- `char` / `character`
- `boolean` / `bool`
- `and` / `&&`
- `or` / `||`
- `not` / `!`
- `nullptr` / `null`
- `say` / `printz`
- `pub` / `public`

Some aliases improve readability and compatibility. Others duplicate syntax
without a clear policy.

**Recommendation**

Keep short and long spellings only when there is a demonstrated readability or
migration benefit. Do not add further aliases.

### Medium 3 — Character literals and character type are underused

Z+ separates `char`/`character` and treats character values as strings in
some runtime contexts. It has no character operations and no Unicode scalar
model in source syntax beyond one-character literals.

**Proposal**

- If `char` means one Unicode scalar, establish that in the type system.
- If it means a one-character string, remove `char` and keep string.

### Medium 4 — No explicit numeric width or conversion syntax

All numeric literals and source-level arithmetic use a double-oriented model.
There is no:

- `int32`
- `int64`
- `float32`
- `float64`
- explicit cast
- overflow declaration

**Proposal**

Add explicit numeric types before a numeric conversion syntax. Z+ should first
define semantics, then add `as` or constructor conversion.

### Medium 5 — `repeat(count)` is isolated in the loop family

`repeat(count)` has no equivalent in C/Java/C#/Go/Rust, and its utility is
small because a range loop can express it.

**Proposal**

Keep `repeat` as beginner-friendly shorthand, but document it as a range
loop's convenience form.

### Medium 6 — The ternary expression is early but no alternative branch syntax exists

`?:` is implemented and familiar.

It is useful, but Z+ already has `if` expressions? No, `if` is statement-only.
The syntax can be confusing in large expressions.

**Proposal**

Keep `?:` for short expressions. Do not add a second ternary spelling.
Eventually add `if expression` only if blocks become expression-capable.

### Medium 7 — Reserved keywords block ordinary names

Z+ reserves words such as `repeat`, `number`, `boolean`, and `stop`, then adds
special parser cases to allow qualified APIs.

**Proposal**

- Preserve qualified-member access.
- Minimize special cases.
- Add reserved-word escaping or contextual keyword handling where compatibility
  permits.

### Medium 8 — No named arguments

Calls are positional.

```zp
greet("Z+", true)
```

is less readable for configuration-heavy APIs.

**Proposal**

Add named arguments only after parameter names and default-parameter semantics
are stable:

```zp
greet(name: "Z+", excited: true)
```

Z+ should choose one `:` convention, not mix named arguments with type
annotations ambiguously.

## 6. Low-priority findings

1. Block comments are not nested.
2. Numeric separators are missing.
3. Raw/multiline strings are missing.
4. String interpolation is missing.
5. Hex/base64 for literals is missing.
6. There is no attribute/annotation syntax.
7. `#` and `@` are tokenized but unused.
8. `::` is tokenized but no scope syntax is implemented.
9. Semicolon and newline statement separation is context-sensitive.
10. `public` as a keyword should be removed or standardized.

## 7. Missing language features

### 7.1 First-class functions and closures

**Problem**

Callbacks and composable APIs cannot be represented by values.

**Fit**

Fundamental for a general-purpose language.

**Dependencies**

- function types
- capture/ownership rules
- native calling convention
- GC roots

**Complexity**

Very high.

### 7.2 Optional types and null safety

**Problem**

`null` is currently ambiguous and pointer syntax is unsupported.

**Fit**

High for professional applications.

**Proposed shape**

```text
T?
optional<T>
```

Keep `null` only inside optional values. Do not mix it with raw pointers.

**Dependencies**

- sum types or a dedicated optional representation
- result types
- definite initialization
- pattern matching or `is null`

### 7.3 Pattern matching

**Problem**

Z+ has switch but no binding, enum payload matching, type matching, or
exhaustiveness.

**Fit**

High after enums and sum types exist.

**Dependencies**

- sum/variant types
- enum payloads
- exhaustiveness analysis

### 7.4 Interfaces or traits

**Problem**

Classes have public methods but no polymorphic contract.

**Fit**

High. Traits are more composable and less coupled than inheritance.

**Dependencies**

- function types
- type constraints
- virtual dispatch

### 7.5 Tuples and destructuring

**Problem**

Struct values require declaring a struct just to return several values.

**Fit**

Useful, but tuples can weaken named-domain modeling.

**Dependencies**

- tuple types
- destructuring syntax
- pattern matching

### 7.6 Named arguments

**Problem**

Calls with many configuration values become positional and opaque.

**Fit**

Moderate.

**Dependencies**

- parameter names and default arguments
- stable call syntax

### 7.7 Variadic source functions

**Problem**

Only built-ins expose variadic behavior.

**Fit**

Useful for formatting, logging, and constructors.

**Dependencies**

- array or tuple parameter representation
- function ABI

### 7.8 String interpolation

**Problem**

String construction requires concatenation:

```zp
let message = "Hello " + name
```

**Fit**

High, especially for beginners.

**Proposed shape**

```zp
let message = $"Hello {name}"
```

or:

```zp
let message = "Hello \(name)"
```

Z+ currently has no interpolation syntax, so either choice is additive. The
first shape is less likely to conflict with existing string escaping.

### 7.9 Raw and multiline strings

**Problem**

Regexes, SQL, JSON examples, and file templates require many escapes.

**Fit**

High for standard-library-heavy applications.

**Dependencies**

- lexer extension
- indentation semantics
- newline normalization policy

### 7.10 Explicit casts/conversions

**Problem**

`as` is reserved but not a cast operator.

**Fit**

Medium.

**Dependencies**

- numeric primitive type decision
- conversion safety rules
- runtime/native parity

### 7.11 Operator overloading

**Problem**

Custom types cannot define arithmetic or indexing semantics.

**Fit**

Lower priority than traits and function values.

**Dependencies**

- traits or constrained generics
- explicit operator table

### 7.12 Async/await and generators

**Problem**

Z+ has no coroutine or future model.

**Fit**

Low-to-medium for beginner applications until HTTP, UI, and callback infrastructure
are mature. Not urgent as syntax.

**Dependencies**

- closures
- promises/futures
- runtime scheduler
- cancellation and error propagation

### 7.13 Compile-time programming

**Problem**

Z+ has no macros or compile-time evaluation.

**Fit**

Low priority until generics and modules stabilize.

**Dependencies**

- AST/type reflection
- sandboxed compiler execution
- stable code-generation hooks

### 7.14 Iterators

**Problem**

Z+ has only built-in range and array `for-in`.

**Fit**

High for collections and professional libraries.

**Dependencies**

- function types or iterator protocol
- generics
- loop lowering

### 7.15 Result/error propagation

**Problem**

Z+ has exceptions and `defer`, but no typed success/failure value.

**Fit**

High for file, network, parsing, and database APIs.

**Dependencies**

- generics
- optional types
- sum types
- pattern matching

Z+ can keep exceptions for severe/unrecoverable failures and adopt a `Result`
type for ordinary I/O and validation once sum types exist.

## 8. Comparison with established languages

### Z+ vs C / C++

Z+ is clearer for beginners because it:

- requires an explicit start block
- has GC-managed arrays and structs
- avoids semicolon-heavy statement parsing
- has a unified module name

C/C++ are stronger in:

- integer precision and numeric types
- ownership and low-level control
- objects, templates, overloads, and ABI tools
- mature build ecosystems

Z+ should not copy C++ pointer syntax or inheritance complexity. It should,
however, adopt explicit integer/floating types and an explicit cast/conversion
model before serious systems work.

### Z+ vs Rust

Z+ has more approachable syntax and GC semantics.

Rust is stronger in:

- ownership and lifetime safety
- traits and sum types
- pattern matching
- first-class closures
- explicit error values

Z+ should learn from Rust conceptually: make return types, nullability,
ownership, and exhaustiveness explicit. It should not adopt Rust punctuation or
syntax complexity merely for rigor.

### Z+ vs Go

Z+ is more object-oriented and declaration-heavy. Go is stronger in:

- minimal syntax
- package identity
- interfaces
- explicit single-purpose control
- first-class functions

Z+ should retain names and braces, but reduce:

- block terminators
- duplicate grammars
- alternate return syntax
- unnecessary aliases

Z+ can adopt Go's preference for clear, flat APIs and small modules.

### Z+ vs Java

Z+ is less ceremonial in its entry and output syntax. Java is stronger in:

- constructors
- interfaces
- overloaded methods
- package tools
- mature type and ABI systems

Z+ should not copy Java's inheritance-first model. It needs function values,
constructors, and interfaces before class abstraction becomes complete.

### Z+ vs C#

Z+ shares a readable method/member style and may feel familiar to C# developers.
C# is stronger in:

- generics
- lambdas
- async
- nullable types
- operator overloads
- record types

Z+ should consider C#-style optional, function, and async APIs only after
closures and sum types exist. Z+'s `start` block should remain distinctive.

### Z+ vs Swift

Z+ and Swift both aim to be approachable, typed, and safe.

Swift is stronger in:

- optionals
- closures
- protocol-oriented abstractions
- string interpolation
- pattern matching
- named values and destructuring

Z+ should adopt Swift's emphasis on predictable default behavior, but not
Swift's amount of syntax sugar unless it can be proven simpler.

### Z+ vs Kotlin

Z+ is less compact but may be easier to recognize for beginners.

Kotlin is stronger in:

- type inference
- null safety
- data classes
- lambdas
- named arguments
- coroutine syntax

Z+ should consider Kotlin-style named arguments, data types, null safety, and
function types. Z+'s explicit block terminators would need to be reduced,
otherwise Kotlin-style expressiveness will remain trapped behind ceremony.

## 9. Z+ design philosophy assessment

Z+ appears to be designed around these principles:

1. Explicit entry block.
2. Explicit declarations.
3. Beginner-readable keywords.
4. Braces and matching block-kind terminators.
5. Typed variables and aggregates.
6. Modules and aliases instead of package syntax.
7. Small built-in keywords and standard-library functions.
8. Compatibility between interpreter and native execution.

These are valuable. Z+ should protect:

- `start` / `stop` as the visible entry model.
- `let` / `const`.
- `fn name(...)`.
- braces and explicit blocks.
- dot member and module access.
- `pub` for module visibility.
- positional struct construction.
- range and array for-in loops.

Z+ should remove or postpone:

- two block grammars.
- duplicate return syntax.
- public as a special alias.
- unsupported pointer grammar.
- legacy `import` / `export`.
- reserved punctuation that has no grammar.
- JSON-as-result APIs when a real collection/object model exists.

Z+ should be explicit rather than implicit. It does not need to imitate Go
minimalism or C punctuation to become professional.

## 10. Proposed syntax evolution

### 10.1 Non-breaking improvements

#### A. Standardize return syntax

**Current**

```zp
fn add(a: number, b: number): number
fn add(a: number, b: number) -> number
```

**Proposed**

```zp
fn add(a: number, b: number): number
```

**Reason**

One canonical style.

**Compatibility**

Keep `->` deprecated; existing files remain valid.

#### B. Standardize catch syntax

**Current**

```zp
catch error { }
catch(error) { }
```

**Proposed**

```zp
catch error { }
```

**Compatibility**

Keep parenthesized catch temporarily.

#### C. Standardize public declarations

**Current**

```zp
pub fn add(...) { } end fn
public fn add(...) { } end fn
```

**Proposed**

```zp
pub fn add(...) { } end fn
```

Keep `public` only as a deprecated class/module alias until a policy decision.

#### D. Document and remove pointer syntax

**Current**

```zp
let p: number* = &value
```

**Proposed**

```zp
let p: optional<number> = optional(value)
```

Only after an optional/reference model exists.

### 10.2 Backward-compatible additions

#### E. String interpolation

**Current**

```zp
let message = "Hello " + name
```

**Proposed**

```zp
let message = $"Hello {name}"
```

Keep concatenation.

#### F. Raw strings

**Current**

```zp
let json = "{\"name\":\"Z+\"}"
```

**Proposed**

```zp
let json = r#"{"name":"Z+"}"#
```

Need a Z+-owned delimiter policy.

#### G. Named arguments

**Current**

```zp
createWindow("Title", 640, 360)
```

**Proposed**

```zp
createWindow(title: "Title", width: 640, height: 360)
```

Keep positional calls.

#### H. String, collection, and object literals

Z+ needs less structured data serialization through JSON strings. Add:

- array literals already exist
- named struct construction already exists
- map/record literals should be a later language feature

#### I. Function types and lambdas

Add only after closure capture and native ABI are specified.

### 10.3 Deprecations

Deprecate:

- colon/`end` parser form
- `->` return syntax
- `catch(error)`
- `public` inconsistency
- legacy `import`
- legacy `export`
- pointer syntax if no implementation is planned

### 10.4 Breaking syntax changes

Breaking changes should be delayed unless Z+ reaches a major version and
provides migration tooling.

Candidates:

1. Remove colon/`end` form after a compatibility window.
2. Remove `->` return syntax.
3. Remove pointer/reserved operator syntax if it will never exist.
4. Remove `import`/`export`.
5. Make unknown declarations invalid or require an explicit dynamic type.
6. Add integer/floating types, potentially changing `number`.

The last item is significant and should not be done quickly.

## 11. Compatibility and migration risks

| Change | Existing programs | Migration risk | Recommendation |
|---|---|---|---|
| Remove legacy block syntax | `.zp/.zh` with colon/`end` | High | Keep indefinitely or use format migration |
| Remove `->` return syntax | Small subset | Low | Deprecate first |
| Remove pointer syntax | Few or none that compile | Low | Document before removal |
| Standardize `catch` | Some try/catch files | Low | Accept both temporarily |
| Remove `import/export` | Legacy projects | Medium | Deprecate and migrate |
| Add integer types | Numeric programs | Medium to high | Add alongside `number`, do not replace first |
| Add optional types | Null-heavy code | High | Separate task with migration and no implicit conversions |
| Change uninitialized variables | Typed declarations | Medium | Reject or require explicit initialization |
| Add function values | No existing valid syntax | Low | Additive |
| Remove JSON-only standard APIs | None directly | Medium | Introduce typed collections first |

## 12. Prioritized language evolution roadmap

### Phase 1 — Syntax consolidation

1. Declare brace syntax canonical.
2. Deprecate colon/`end`.
3. Canonicalize function return syntax.
4. Canonicalize catch syntax.
5. Remove pointer syntax from public docs and grammar surface.
6. Unify `pub`/`public`.
7. Deprecate legacy `import`/`export`.

### Phase 2 — Foundational type safety

1. Add explicit unresolved/dynamic type policy.
2. Add nullable/optional types.
3. Add explicit numeric types.
4. Add explicit conversion syntax.
5. Add result values for recoverable errors.

### Phase 3 — First-class abstractions

1. Function types.
2. Lambdas and closures.
3. Traits/interfaces.
4. Named arguments.
5. Operator constraints or overload policy.

### Phase 4 — Expressive syntax

1. String interpolation.
2. Raw/multiline strings.
3. Tuple/destructuring syntax.
4. Enum payload pattern matching.
5. Named struct literals.
6. Iterators and collection protocols.

### Phase 5 — Advanced execution

1. Async/await.
2. Generators.
3. Compile-time expressions.
4. Macros or annotations.
5. Native ABI/FFI syntax.

## 13. Cross-cutting design principles for Z+

Z+ should not use syntax from another language merely because it is familiar.
It should follow these principles:

1. One canonical spelling for one concept.
2. Explicit types at public boundaries.
3. Braces and terminators should not both be semantically required if one can
   become optional.
4. Reserved words should not leak special cases into ordinary identifiers.
5. Modules and standard-library APIs should use the same namespace behavior.
6. Null/optional/reference semantics must be decided before pointer syntax
   is introduced.
7. Function values must come before callback-heavy APIs.
8. Numeric widths must come before numeric interoperability.
9. Pattern matching must follow sum types, not precede them.
10. Additive syntax should be preferred until a major compatibility window.

## 14. Maintainer decisions required

1. Should Z+ keep its distinctive `start { } stop`, or should entry remain but
   use a conventional `fn main` eventually?
2. Should braces remain official, and should explicit `end fn`/`end if`
   terminators remain indefinitely?
3. Should `): number` or `-> number` become canonical?
4. Should `pub` remain canonical instead of `public`?
5. Should legacy `import` and `export` be retained or removed?
6. Should Z+ adopt raw pointers or a safe optional/reference model?
7. Should `number` remain IEEE-754 double, or should integer types be introduced?
8. Is Z+ intended to add closures and callbacks in the next major language phase?
9. Should structs and classes both remain, or should structs become lightweight
   record types and classes become trait-based?
10. Should exceptions remain the primary error model, or should `Result` be
    introduced for ordinary recoverable errors?
11. Should `catch error` and `catch(error)` be unified?
12. Should `defer` remain a direct call or become a block once closures exist?
13. Should Z+ support named arguments?
14. How much C-family familiarity should be preserved in operator precedence?

## 15. Final assessment

Z+ is more coherent than a collection of unrelated keywords, but its grammar
is not yet settled. The core syntax is readable and recognizable: `start`,
`let`, `fn`, braces, and explicit terminators give beginners a clear mental
model. The design is at its weakest where it tries to preserve old and new
forms simultaneously.

The recommended language strategy is not to copy another language wholesale.
Z+ should preserve:

- explicit block structure
- `start` / `stop`
- `let` / `const`
- `fn`
- `pub`
- dot-qualified module and member access
- braces and explicit data declarations

Z+ should next remove grammar duplication, make public feature claims accurate,
and add the missing type-model foundations. The most valuable additions are
function types/closures, optional types, explicit numeric types, traits,
interpolation, tuples/named arguments, pattern matching, and typed error values.
