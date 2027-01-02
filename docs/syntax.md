# The Z+ Language Guide

This guide describes the language implemented by the current 1.4.x compiler in this repository. It is organized as a tutorial first, then a reference. Examples use `.zp` source files and canonical brace syntax. A construct being accepted by the parser does not imply that semantic analysis accepts every use or that every target can execute it. Backend and platform differences are called out below.

## 1. Your first Z+ program

Z+ is a statically typed, compiled programming language. The compiler checks types and lowers programs to typed intermediate representation (IR). A program can run in the interpreter or be compiled to native x86-64 code. Z+ uses explicit declarations and typed function signatures, while local variables can often infer their type from their initial value.

Create `hello.zp`:

```zp
fn main(): void {
    say("Hello, Z+!")
}
```

`fn` begins a function declaration; `main` is the hosted program entry point; `(): void` means no parameters and no result; braces delimit its body. `say` writes its argument and a line ending. Run with `zp run hello.zp`, check with `zp check hello.zp`, or build a native executable with `zp build hello.zp -o hello` (the output suffix depends on the platform).

The alternative entry form is `start { ... } stop`. It is still supported and useful for short scripts and freestanding-style programs. `stop` ends the entry block after its closing brace:

```zp
start {
    say("Hello from start")
} stop
```

Use one entry point. A `main` function may return `void`, `number`, or `int`; it takes no parameters and cannot be generic. A top-level `start` block is another entry form. Declarations such as functions and types belong at module scope, not inside `main` or `start`.

Statements usually end at a newline. A semicolon is also accepted as a statement separator in many contexts. Braces and newlines are significant; indentation is for readers and does not create scope.

### Comments

Both line comments and block comments are recognized. Block comments do not nest.

```zp
// A line comment ends at the newline.
/* A block comment can span
   more than one line. */
fn main(): void {
    say("comments do not run")
}
```

An unterminated block comment is a lexical error.

## 2. Values, variables, and expressions

### Variables and constants

`let` creates a mutable binding. `const` creates a binding that cannot be assigned again and must have an initializer. Give a type after `:` or let the compiler infer one from the initializer.

```zp
fn main(): void {
    let name: string = "Ada"
    let visits = 3              // inferred as the integer literal's integer type
    let price: number = 2.50
    const taxRate: number = 0.08
    visits += 1
    say(name + " has " + to_string(number(visits)) + " visits")
    say(price * (1 + taxRate))
}
```

An uninitialized mutable local needs a type (`let count: int`). It receives that type's default zero value in the interpreter/runtime. Do not rely on an uninitialized value for meaningful program state. `const answer = 42` is valid; `const answer: int` is invalid. A binding's type does not change after initialization. Array and class values have reference-like behavior; assigning one binding to another does not necessarily copy the underlying object.

### Types and literals

The primitive types are:

| Type | Meaning |
|---|---|
| `number` | IEEE-754 64-bit floating-point value |
| `int` | signed 64-bit integer language type |
| `i8`, `i16`, `i32`, `i64` | signed fixed-width integer types |
| `u8`, `u16`, `u32`, `u64` | unsigned fixed-width integer types |
| `isize`, `usize` | signed and unsigned pointer-sized integers |
| `string` | UTF-8 string value |
| `char` | one Unicode scalar character |
| `bool` | `true` or `false` |
| `void` | function result type meaning no value |

`boolean` aliases `bool`, and `character` aliases `char`. Prefer the short names. `int` and `i64` are distinct types even though both are 64 bits. Integer and floating-point values are distinct; conversions are explicit. Integer literals may be written decimal, hexadecimal (`0x2a`), or binary (`0b101010`). Decimal literals with a fractional part or exponent are floating point. Malformed digits and prefixes are errors; octal literals and digit separators are not supported.

```zp
fn main(): void {
    let whole: int = 42
    let wide: u64 = 0x2a
    let fraction: number = 1.25e1
    let letter: char = 'Z'
    let text: string = "Z+ uses UTF-8: λ"
    let enabled: bool = true
    say(whole)
    say(wide)
    say(fraction)
    say(letter)
    say(text)
    say(enabled)
}
```

Strings use double quotes and characters use single quotes. Escapes include the usual newline, tab, carriage return, slash, and quote escapes, plus supported Unicode escapes in the lexer. A character literal must decode to one Unicode scalar. Source strings are UTF-8; `char` indexing and string indexing have distinct rules, described under strings.

### Operators and precedence

The expression grammar supports calls, indexing, member access, prefix and postfix increment/decrement, unary operators, arithmetic, shifts, comparisons, equality, bitwise operations, short-circuit boolean operations, assignment, and the conditional `?:` expression.

| Precedence (high to low) | Operators / forms |
|---|---|
| postfix | call `f(x)`, index `a[i]`, member `a.b`, postfix `a++`, `a--` |
| unary | `+ - ! not ~ ++ -- & *` |
| multiplicative | `* / %` |
| additive | `+ -` |
| shifts | `<< >>` |
| relational | `< <= > >=`, `is` |
| equality | `== !=` |
| bitwise AND, XOR, OR | `&`, `^`, `|` |
| logical AND, OR | `and` / `&&`, `or` / `||` |
| conditional | `condition ? valueA : valueB` |
| assignment | `= += -= *= /= %= &= |= ^= <<= >>=` |

Assignment associates to the right; the conditional's false branch associates to the right. Parentheses group expressions. `and`/`&&` and `or`/`||` short-circuit. `is` tests a runtime value against a named type in supported interpreter/runtime cases; it is not a general pattern-matching operator.

```zp
fn main(): void {
    let n: int = 7
    let doubled = n * 2 + 1
    let label = doubled > 10 ? "large" : "small"
    let mask: u32 = 0b1100
    mask = mask >> 1
    say(label)
    say(mask)
}
```

`+` adds numbers and concatenates strings when the operands are strings. Relational operators require compatible numeric operands. Equality supports compatible values; aggregate/object equality behavior is type-specific. Prefix/postfix `++` and `--` require a mutable numeric lvalue. Compound assignments likewise require a writable target and an operation valid for that type. Do not assume C-style implicit numeric conversions.

### Output and input

`say(arguments...)` prints each argument followed by a newline. `printz(arguments...)` writes values consecutively without adding a newline. They are variadic and are the clearest beginner-facing output forms. `print` and `println` are also registered legacy built-ins; their availability differs by backend. `printm` is a platform/runtime built-in. Prefer `say` and `printz` for portable source.

`read(prompt)` returns a `string`. `read<T>(prompt)` requests conversion to a supported type; current built-in typed reads support `string`, `int`, `number`, and `bool`. Dedicated `read_number`, `read_integer`, and `read_boolean` helpers take a prompt. Invalid input and end-of-input can produce runtime diagnostics. Native terminal input is implemented for Windows and Linux x86-64, subject to the selected runtime/target.

```zp
fn main(): void {
    let name = read("Your name: ")
    say("Hello, " + name)
    let age = read<int>("Age: ")
    say(age + 1)
}
```

### Conversions

Call a numeric type name with one argument for an explicit conversion: `number(x)`, `int(x)`, `i32(x)`, `u8(x)`, `isize(x)`, and the other integer types. `string(value)` is registered as a string identity operation; it does not convert arbitrary scalars. `to_string` accepts a `number`; convert an integer explicitly with `number(value)` first. Narrowing or signedness-changing numeric conversions can lose information or wrap according to their runtime implementation; check bounds when they matter. `as` is parsed as an operator token but is not the general conversion syntax; use the type-call form. Pointer casts require `unsafe`.

## 3. Decisions, loops, and scope

### Conditions

Conditions require boolean expressions. Parentheses around a condition are optional. `else if` chains are supported; braces are required in canonical syntax.

```zp
fn main(): void {
    let score = 82
    if score >= 90 {
        say("A")
    } else if score >= 70 {
        say("pass")
    } else {
        say("retry")
    }
}
```

### Loops

`while condition { ... }` repeats while true. `repeat(count) { ... }` repeats the requested number of times (a nonnegative numeric count is expected). C-style `for` has an initializer, optional condition, and optional increment separated by semicolons. `for item in iterable` iterates array elements; `for index in lower .. upper` iterates an integer range with inclusive lower and exclusive upper bounds. The iterable/range endpoints are evaluated once when the loop begins. A `for-in` loop variable is local to each loop's generated body.

```zp
fn main(): void {
    let n = 0
    while n < 2 {
        say(n)
        n++
    }
    for (let i: int = 0; i < 3; i++) {
        say(i)
    }
    for value in [4, 5, 6] {
        say(value)
    }
    for value in 2 .. 5 {
        say(value) // 2, 3, 4
    }
    repeat(2) {
        say("again")
    }
}
```

`break` exits the nearest loop or switch; `continue` advances the nearest loop. They are errors outside a valid loop context. `return` exits the current function. Loop syntax does not include `do/while`, labels, or a foreach key/value form.

### `switch`

`switch expression { case value { ... } default { ... } }` selects a matching case. Each arm is a separate braced body; there is no fallthrough syntax. `break` may leave a switch. At most one `default` is allowed. Case value types must be compatible with the switched expression.

```zp
fn main(): void {
    let code = 2
    switch code {
        case 1 { say("one") }
        case 2 { say("two") }
        default { say("other") }
    }
}
```

### Scope and visibility

Function bodies, nested blocks, branches, loop bodies, and exception handlers create lexical scopes. A local is visible from its declaration through its enclosing scope, not before declaration. Inner declarations can shadow outer names where semantic rules permit. A `let` binding is mutable; `const` is not. Functions and type declarations are module-level declarations. `pub` controls module visibility for supported declarations; class members have their own visibility modifiers.

## 4. Functions and callable values

### Functions, parameters, and results

Declare a function with `fn name(parameters): ResultType { ... }`. Parameter types can be inferred in some contexts, but explicit types make public APIs clear. A regular function with no result annotation has `void` result. Parameters can have defaults; required parameters must come before defaulted parameters. Calls provide arguments positionally; named arguments are not supported.

```zp
fn greet(name: string, punctuation: string = "!"): string {
    return "Hello, " + name + punctuation
}

fn main(): void {
    say(greet("Ada"))
    say(greet("Lin", "."))
}
```

`return` may be bare in a `void` function and must supply a compatible value in a value-returning function. Top-level functions can be called before their source definition. Recursion is supported. Function types are written `fn(ParamType, ...): ResultType`.

### Lambdas and closures

A lambda uses `fn(parameters): ResultType { ... }` as an expression. Its type can be written explicitly on a variable. Captured local values are captured when the closure is created; the language/runtime's closure behavior should not be mistaken for a reference capture of every later local mutation. The interpreter supports closure execution. Native indirect calls through function-valued variables are not implemented in all native backend paths; test the target before relying on them.

```zp
fn main(): void {
    let factor = 3
    let scale: fn(number): number = fn(value: number): number {
        return value * factor
    }
    factor = 4
    say(scale(5))
}
```

The sample's captured `factor` demonstrates capture-at-creation behavior (the result uses the captured value). Lambdas have statement bodies and use `return`; expression-bodied lambdas are not part of the grammar.

## 5. Arrays, strings, and optional values

### Arrays and collections

Array literals use brackets: `[first, second]`; `[]` needs a contextual or explicit element type because it contains no element from which to infer one. Dynamic array types use `T[]`. Fixed-size array types use `T[length]`; this type syntax does not make the bracket literal a fixed-size constructor. Indexing begins at zero and is bounds checked in supported runtime paths. Arrays are mutable and reference-like.

Built-ins include `length(array)`, `push(array, value)`, `pop(array)`, `insert(array, index, value)`, `remove(array, index)`, `clear(array)`, and `contains(array, value)`. `pop` returns the removed element and fails on an empty array. Invalid indices/positions fail at runtime. Additional `zp.collections` APIs include numeric aggregation and helpers; consult the module's declarations for exact signatures.

```zp
fn main(): void {
    let values: int[] = [int(10), int(20)]
    push(values, int(30))
    insert(values, 1, int(15))
    say(length(values))
    say(values[1])
    say(pop(values))
}
```

### Strings and UTF-8

Strings support concatenation, equality, and indexed access in the implementation. Standard-library `zp.string` offers Unicode-aware operations, including code-point length and access, byte length/offset helpers, UTF-8 validity checks, code-point construction, case conversion, trimming, searching, replacement, splitting/joining, slicing, normalization, regular expressions, hex/base64/URL encoding, JSON escaping, and number formatting. Read the actual `.zh` signatures for optional arguments and return types. String indexing in the core language must not be confused with UTF-8 byte offsets; use the module's explicit byte/code-point operations when indexing user text.

```zp
use zp.string as text

fn main(): void {
    say(text.upper("héllo"))
    say(text.length("λ"))
    say(text.byteLength("λ"))
    say(text.base64Encode("Z+"))
}
```

The encoding module also provides data-format helpers (hex, base64, and URL percent encoding among them). Unicode normalization depends on the platform runtime; on Linux it may require `libutf8proc`. Do not assume every standard-library API is available on every target.

### Optionals and `null`

Append `?` to a type to form an optional type, for example `string?`. `null` is the null literal and can initialize a compatible optional local. Optional locals can be compared with `null`. The language does not provide a `?.` safe-navigation operator or a general `??` coalescing operator. Keep optional values in local bindings unless you have checked the specific function parameter/return path with the compiler; those paths have tighter semantic limitations than the basic local form.

```zp
start {
    let label: string? = null
    if label == null { say("no label") }
    label = "ready"
    if label != null { say(label) }
} stop
```

## 6. Errors and cleanup

Z+ has exceptions, not implicit `Result` propagation. `throw value` raises a value; runtime handlers expose an `Error` object with a `message` member. `try { ... } catch name { ... }` catches exceptions from its body. A catch variable name is required and exposes an `Error` value. Parentheses around the name are also accepted: `catch (name) { ... }`. A new `throw` in a catch propagates outward. Uncaught exceptions become runtime errors.

`defer { directFunctionCall(...) }` schedules direct named function calls for scope exit, including normal return, loop-control exits, and error unwinding. A defer body may contain multiple call statements; arguments are evaluated when the defer is registered and the calls run in last-in, first-out order. Other statements and indirect calls are rejected. A deferred failure can replace or propagate over an earlier failure according to runtime unwinding.

```zp
fn fail(): void {
    throw "missing data"
}

fn main(): void {
    try {
        fail()
    } catch problem {
        say(problem.message)
    }
}
```

`Result<T>` is a standard-library type in `zp.result`, not a language keyword. It carries success/failure data using the module's constructors and methods; it does not automatically catch exceptions or unwrap with special syntax.

```zp
use zp.result

fn main(): void {
    let outcome = Result<number>([42], [])
    if outcome.isSuccess() { say(outcome.unwrap()) }
}
```

## 7. Modules and the standard library

Put reusable module code in `.zh` files and entry programs in `.zp` files. `use "relative/path.zh" as alias` loads a source file; `use zp.math as math` selects a standard-library module. `import name as alias` is legacy/module-loader syntax and is not interchangeable with every `use` path form. `pub` exposes supported declarations from a module. Module loading resolves dependencies and reports missing or invalid modules before execution. See repository module-loading behavior for project search paths and re-export details.

```zp
// helpers.zh
pub fn twice(value: int): int {
    return value * 2
}
```

```zp
// main.zp
use "helpers.zh" as helpers
fn main(): void {
    say(helpers.twice(21))
}
```

Namespaces are lexical declaration groups: `namespace Math { fn ... }`, accessed with `Math.name`. They are not a package manager or a separate runtime object. The standard library modules currently include `zp.args`, `zp.archive`, `zp.audio`, `zp.binary`, `zp.collections`, `zp.compression`, `zp.crypto`, `zp.csv`, `zp.env`, `zp.file`, `zp.filesystem`, `zp.graphics`, `zp.http`, `zp.json`, `zp.log`, `zp.math`, `zp.memory`, `zp.path`, `zp.physics`, `zp.process`, `zp.random`, `zp.registry`, `zp.result`, `zp.sqlite`, `zp.string`, `zp.system`, `zp.time`, `zp.web`, and `zp.xml`. Their presence in the source tree does not guarantee target availability. Common examples:

```zp
use zp.time as clock
use zp.math as math

fn main(): void {
    let began = clock.monotonic()
    let root = math.sqrt(81)
    say(root)
    say(clock.elapsedSince(began))
}
```

The time module exposes wall-clock and monotonic time, elapsed duration, date/time fields, formatting/parsing, and sleep. Durations and timestamps are represented as `number` according to the module API. Check module declarations for exact names, units, and platform caveats.

## 8. Types, generics, and aggregates

### Inference and static checking

Z+ checks types before IR execution. An initializer usually determines a local's type; an annotation constrains it. Function calls check argument count and compatible argument types; return statements check the declared result type. Arrays infer a common element type, and an empty array needs context. There are no general implicit conversions between `number` and integer types. A successful parse only establishes grammatical structure; semantic checking and target lowering can still reject the program.

### Generics and constraints

Functions, structs, and classes can declare type parameters: `fn identity<T>(value: T): T`. Type arguments can be inferred from call arguments, or provided explicitly as `identity<string>("x")`. Constraints currently recognized are `number` (also spelled `numeric`) and `equatable` (also `equality`). Combine constraints with `&`, as in `T: number & equatable`. Every listed constraint must be satisfied, including when a constrained type parameter is passed to another generic function. `number` constrains a generic to numeric types; `equatable` constrains values usable by equality. Other constraint names are rejected during semantic analysis. Constraints are not user-defined protocols or trait implementations.

```zp
fn same<T: equatable>(left: T, right: T): bool {
    return left == right
}

fn main(): void {
    say(same<string>("Z+", "Z+"))
}
```

Generic substitution and native specialization are subject to backend support. A generic declaration parsing successfully does not guarantee all instantiations compile natively.

### Structs

Structs are named record types. Fields may have types and default values. A value constructor uses the type name and positional field values in declaration order; trailing fields with defaults can be omitted. Members are accessed with `.`, and fields can be assigned when the value is writable. Generic structs use `<T,...>`.

```zp
start {
    struct Point {
        x: number
        y: number = 0
    }
    let point = Point(2)
    point.y = 5
    say(point.x + point.y)
} stop
```

Fields without defaults are required in constructor calls. Struct declarations are allowed at program scope, including in the top-level `start` body, but not inside an ordinary function body. Layout modifiers are available for native interop (see the reference). The Windows x64 native backend supports native-layout struct construction, copying, field access, address-taking for local values, and tested by-value parameters and returns. Native-layout globals remain unsupported. The interpreter supports native-layout local storage through tracked byte storage and pointer provenance.

### Tuples

Tuple values use parenthesized comma-separated expressions, and tuple types use the same shape: `(int, string)`. Tuples contain two or more elements, may nest, and use constant zero-based indexing such as `pair[0]`. Tuple element types are checked independently, including through generic function parameters and return values. Tuple storage uses the managed aggregate runtime, so tuple values can be copied, returned, and passed by value.

### Enums

Enums declare named integer-like values, optionally assigned explicit integer expressions. Unassigned members receive successive values. Refer to a member as `EnumName.member`. Enums do not declare payload-bearing variants.

```zp
start {
    enum State {
        New
        Active = 4
        Closed
    }
    let current = State.Active
    switch current {
        case State.Active { say("active") }
        default { say("other") }
    }
} stop
```

### Classes, methods, and `this`

Classes contain fields and methods. Fields can have types and initializers. Methods use ordinary `fn` syntax and access the current instance through `this`. Visibility modifiers `pub`/`public`, `private`, and `protected` may precede a member; omitted visibility is public in the parser's class-member default. A class instance is constructed using its class name and field constructor arguments according to semantic constructor rules. There is no separate `constructor` keyword. Class declarations can appear at program scope, including inside the top-level `start` body, but not inside an ordinary function body. The parser stores a base-class slot but inheritance syntax/semantics are not a supported user feature; do not assume inheritance or virtual dispatch.

```zp
start {
    class Counter {
        private value: int

        pub fn add(amount: int): void {
            this.value += amount
        }

        pub fn current(): int {
            return this.value
        }
    }
    let counter = Counter(int(0))
    counter.add(int(3))
    say(counter.current())
} stop
```

Field and method access is checked against visibility. Class behavior and method calls vary across native targets; validate a real build for the target rather than treating parser success as proof.

### Pointers, references, and unsafe code

Pointer types accept prefix or suffix stars (`*u8`, `u8*`, `**int`, `int**`). Prefix `&value` takes an address and prefix `*pointer` dereferences it. Pointer indexing and pointer arithmetic are recognized; member access through a pointer uses `->`. Pointer casts and raw address manipulation require an `unsafe { ... }` block. `unsafe` marks a lexical block, not a proof of safety. Interpreter-supported accesses validate known allocation/slot boundaries, but cannot make arbitrary addresses safe. Native pointer lifetimes, mapping, alignment, and provenance remain the programmer's responsibility.

```zp
fn main(): void {
    let value: int = 9
    unsafe {
        let address: int* = &value
        say(*address)
    }
}
```

Restrictions include no general automatic reference borrowing/lifetime system, and pointer operations are backend dependent. Hosted allocations and managed strings/arrays are not freestanding-safe. Read the target support matrix before using pointers, raw allocation, or native layout.

## 9. Native declarations and specialized forms

`extern fn` declares a function implemented outside Z+; it has no Z+ body. The optional ABI is `extern(systemv) fn ...` or `extern(microsoft) fn ...`; otherwise the target ABI is selected. `extern let`/`extern const` declare module-level foreign globals. ABI compatibility, supported types, link inputs, and platform availability are native-linker concerns.

An imported or exported declaration may use `as "external_symbol"` after the Z+ name:

```zp
extern(microsoft) fn localName as "C_externalName"(value: u32): u32

pub extern(microsoft) fn exportedName as "C_exportedName"(): u32

extern(microsoft) struct ForeignName as "C_ForeignName" native {
    value: u32
} end struct
```

`interrupt fn` and `interrupt(N) fn` mark an interrupt handler. This is specialized freestanding/native syntax: handlers must be module-scope, non-generic, return `void`, and accept either no parameters or the required `u64` hardware error code for the specified vector. They cannot use exceptions, hosted services, managed values, or ordinary calls. Vector values range from 0 through 255. This is not a portable hosted feature.

`struct Name native`, `struct Name packed`, `struct Name align(N)`, and field `field: Type align(N)` request native layout/alignment. `N` must be a positive representable power of two. Windows x64 supports local native-layout values, copies, and tested aggregate parameters/returns under its native ABI; native-layout globals remain unsupported. Interpreter locals use tracked storage, with pointer dereferences restricted to addresses whose provenance and lifetime can be established. `packed` changes layout and can create unaligned accesses.

## 10. Complete syntax reference

This section collects the grammar's user-visible forms. It is a guide to parser shape; semantic and backend restrictions above still apply. `identifier`, `type`, `expression`, and `statement` below mean the corresponding valid language forms.

### File and declaration forms

```text
program       := { top-level-statement }
entry         := "fn" "main" "(" ")" [ ":" type ] block
               | "start" block "stop"
function      := [ "pub" ] "fn" identifier [ generic-parameters ] parameters
                 [ ":" type | "->" type ] block
parameters    := "(" [ parameter { "," parameter } ] ")"
parameter     := identifier [ ":" type ] [ "=" expression ]
type          := { "*" } type-base { "[" [ integer-literal ] "]" } [ "?" ] { "*" }
type-base     := primitive | identifier [ "<" type-list ">" ]
               | "fn" "(" [ type-list ] ")" ":" type
               | "(" type-list ")"
generic-parameters := "<" identifier [ ":" constraint ]
                      { "," identifier [ ":" constraint ] } ">"
constraint    := "number" | "numeric" | "equatable" | "equality"
```

`->` function results are accepted as legacy syntax and produce a deprecation warning; write `: Type`. A colon result annotation requires a braced function body. Some parser branches accept omitted parameter annotations, but semantic checking may reject them outside inference-capable contexts. Pointer stars may prefix a type or follow the existing array and optional suffixes. Generic type and call arguments support nested `>>` closing tokens.

Top-level declaration statements also include `let`/`const`, `struct`, `class`, `enum`, `namespace`, `use`, `import`, `export`, `extern`, and interrupt declarations. `pub` may precede supported functions, variables, structs, classes, and enums. `export declaration` is recognized for module exports, with supported declaration kinds determined by module analysis.

### Statements and blocks

```text
block         := "{" { statement } "}"
variable      := "let" identifier [ ":" type ] [ "=" expression ]
               | "const" identifier [ ":" type ] "=" expression
if            := "if" [ "(" ] expression [ ")" ] block
                 { "else" "if" [ "(" ] expression [ ")" ] block }
                 [ "else" block ]
while         := "while" [ "(" ] expression [ ")" ] block
repeat        := "repeat" "(" expression ")" block
for-c         := "for" "(" [ variable | expression ] ";"
                 [ expression ] ";" [ expression ] ")" block
for-in        := "for" identifier "in" expression block
for-range     := "for" identifier "in" expression ".." expression block
switch        := "switch" [ "(" ] expression [ ")" "{"
                   { "case" expression block | "default" block } "}"
try           := "try" block "catch" [ "(" ] identifier [ ")" ] block
defer         := "defer" block
return        := "return" [ expression ]
throw         := "throw" expression
```

The parser also accepts legacy colon blocks: `if condition: ... end`, `while condition: ... end`, `for (...): ... end`, `repeat (n): ... end`, and `fn f(...): ... end`. Legacy forms can use typed terminators such as `end if`, `end fn`, `end repeat`, `end struct`, and `end try`; an untyped `end` remains accepted in legacy parsing. Do not mix colon and brace block styles in one enclosing block. Canonical blocks close with `}`; selected outer blocks additionally require their explicit terminator: `start { ... } stop`, and braced function/if/loop/struct/class/enum/namespace forms accept their matching `stop`/`end <kind>` terminator as implemented. For clarity, examples use the repository's normal brace form and matching forms shown in tests.

`unsafe { ... }` creates an unsafe block. `break` and `continue` take no label or value. A standalone expression may be a statement. Newlines and optional semicolons separate statements; commas separate lists. `case` and `default` bodies require braces in braced `switch` syntax. Duplicate `default` is rejected.

### Aggregate and module declarations

```text
struct        := [ "pub" ] "struct" identifier [ generic-parameters ]
                 [ "native" | "packed" | "align" "(" integer ")" ]
                 "{" { field [ "align" "(" integer ")" ] [ "=" expression ] } "}"
class         := [ "pub" ] "class" identifier [ generic-parameters ]
                 "{" { [ visibility ] ( field | function ) } "}"
enum          := [ "pub" ] "enum" identifier "{"
                   { identifier [ "=" expression ] [ "," ] } "}"
namespace     := "namespace" identifier block
use           := "use" ( string-literal | module/path ) [ "as" identifier ]
import        := "import" ( string-literal | identifier ) [ "as" identifier ]
visibility    := "pub" | "public" | "private" | "protected"
```

Struct fields may omit their type syntactically, but semantic analysis must resolve a usable type. Struct fields can have defaults and alignment. `native` and `packed` are identifier-spelled modifiers, not reserved words. Class fields optionally accept `let` before the field name. Classes support methods and fields, not a constructor keyword. Enum values are integer-like and do not carry associated data. A namespace body can contain declarations supported by module analysis. `use` paths can be quoted or unquoted module paths; quoted paths are safest for filesystem names.

### Expressions

```text
primary       := number | string | character | "true" | "false" | "null"
               | identifier | "this" | "(" expression ")"
               | "[" [ expression { "," expression } ] "]" | lambda
lambda        := "fn" parameters [ ":" type | "->" type ] block
postfix       := primary { call | index | "." identifier | "->" identifier
                  | "++" | "--" }
call          := [ "<" type-list ">" ] "(" [ expression-list ] ")"
index         := "[" expression "]"
conditional   := expression "?" expression ":" expression
assignment    := unary-target assignment-operator expression
```

Calls, index, member access and postfix increment/decrement chain left to right (`items[i].field`). Generic calls use `f<T>(...)`; angle-bracket parsing is only selected when it can be recognized as a call. Assignment targets must be writable identifiers, members, or indices as allowed by semantic analysis. There is no object literal, tuple literal, range expression outside `for-in` range parsing, `match`, `await`, `yield`, or interpolation syntax in the current grammar.

### Lexical forms and operators

Identifiers are ASCII-style letter/underscore followed by letters, digits, or underscores in the lexer. Keywords are reserved. Whitespace separates tokens; newline is preserved for statement parsing. The lexer recognizes `//` and `/* ... */` comments, decimal and prefixed-base numbers, quoted strings, and single-quoted characters. Operators include:

```text
+ -- + - * / % = += -= *= /= %= &= |= ^= <<= >>= == != < > <= >=
&& || ! & | ^ ~ << >> -> :: ? . .. , : ; ( ) [ ] { } # @ \
```

`::`, `#`, `@`, and backslash are tokenized, but tokenization alone does not mean they form supported general-purpose expressions. `as` is tokenized but is not a general cast. `is` is accepted in comparison expressions with semantic restrictions. The type checker, not the lexer, determines whether an operator is meaningful for operand types.

## 11. Progressive complete programs

Each sample below is a separate complete source file. Examples are written in current brace syntax and use only features documented above.

### 1. Hello World

```zp
fn main(): void {
    say("Hello, world!")
}
```

### 2. Variables and calculations

```zp
fn main(): void {
    let width: number = 8
    let height: number = 3
    const area = width * height
    say(area)
}
```

### 3. Conditions

```zp
fn main(): void {
    let temperature = 18
    if temperature < 0 {
        say("freezing")
    } else if temperature < 20 {
        say("cool")
    } else {
        say("warm")
    }
}
```

### 4. Loops

```zp
fn main(): void {
    for value in 1 .. 4 {
        if value == 2 { continue }
        say(value)
    }
}
```

### 5. Functions

```zp
fn area(width: number, height: number): number {
    return width * height
}
fn main(): void {
    say(area(4, 2.5))
}
```

### 6. Arrays and collections

```zp
fn main(): void {
    let scores: int[] = [int(8), int(5), int(10)]
    push(scores, int(7))
    let total: int = int(0)
    for score in scores { total += score }
    say(total)
    say(contains(scores, int(10)))
}
```

### 7. Structs and enums

```zp
start {
    enum Phase { Ready, Running, Done }
    struct Job {
        id: number
        phase: Phase
    }
    let job = Job(12, Phase.Ready)
    job.phase = Phase.Running
    say(job.id)
    say(job.phase == Phase.Running)
} stop
```

### 8. Classes

```zp
start {
    class Meter {
        private value: number = 0
        pub fn add(amount: number): void { this.value += amount }
        pub fn read(): number { return this.value }
    }
    let meter = Meter()
    meter.add(2.5)
    say(meter.read())
} stop
```

### 9. Generics

```zp
fn first<T>(items: T[]): T {
    return items[0]
}
fn main(): void {
    say(first<number>([6.0, 9.0]))
}
```

### 10. Closures

```zp
fn main(): void {
    let offset: number = 2
    let addOffset: fn(number): number = fn(value: number): number {
        return value + offset
    }
    say(addOffset(5))
}
```

### 11. Error handling

```zp
fn parseRequired(): void {
    throw "required value was missing"
}
fn main(): void {
    try {
        parseRequired()
    } catch error {
        say(error.message)
    }
}
```

### 12. A small application combining features

```zp
start {
    enum Status { Open, Closed }
    struct Task {
        title: string
        status: Status
    }
    let tasks: Task[] = [Task("write guide", Status.Open), Task("review examples", Status.Open)]
    let openCount = 0
    for task in tasks {
        if task.status == Status.Open {
            openCount++
            say("open: " + task.title)
        }
    }
    let report: fn(number): string = fn(count: number): string {
        return "Open tasks: " + to_string(number(count))
    }
    say(report(openCount))
    try {
        if openCount == 0 { throw "no open work" }
    } catch error {
        say(error.message)
    }
} stop
```

## 12. Backend and platform reality

The interpreter and native compiler share typed IR, but do not have identical coverage. The checkout exercises Windows x86-64 interpretation and native PE output. Linux x86-64 ELF support and tests exist but need Linux execution for verification. macOS is unsupported. `x86_64-freestanding` is experimental and excludes hosted services. Graphics, audio, physics, filesystems, networking, SQLite, and other standard-library modules have platform-specific runtime/link requirements.

Native lowering can reject otherwise valid typed IR, including unsupported indirect calls, built-ins, aggregate operations, or target-specific features. A native build never silently switches to the interpreter. Use `zp check` to check imports, grammar, semantics, and IR generation, `zp run` to exercise interpreter behavior, and `zp build` plus execution to validate native behavior. Source availability and parser acceptance are not a support guarantee. See `docs/BACKEND.md` and `docs/FREESTANDING.md` for current target matrices and runtime constraints.
