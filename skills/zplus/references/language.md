# Z+ language

Z+ is a statically typed, brace-based language. A `.zp` file is an executable
program; `.zh` files hold reusable module declarations. Each program has one
entry point: a top-level `start { ... } stop` block, or `fn main()` with no
parameters and return type `void`, `number`, or `int` (omitted means `void`).
Do not combine the two. Main's numeric return is the hosted process exit code.

Modern blocks require their matching terminator: `} end fn`, `} end if`,
`} end while`, `} end for`, `} end repeat`, `} end switch`,
`} end struct`, `} end class`, `} end enum`, `} end namespace`, or `} stop`.
An `else` belongs to its `if`. Semicolons separate the clauses of C-style
`for`, not ordinary statements. Do not mix legacy colon blocks inside a
modern brace block; `start:` is rejected.

Declare mutable values with `let name: Type = value`; annotations and
initializers may be omitted independently. `const` requires an initializer
and cannot be reassigned. An unannotated initializer infers its type; a bare
declaration without a type is `unknown`, not a deferred inference variable.
Strings use double quotes, characters single quotes, booleans are `true` and
`false`, and `null` is a null value.

Functions use `fn name(parameter: Type): ReturnType { ... } end fn`. Types
may be omitted but are then `unknown`; missing return annotation means
`void`, not inferred return type. Return values must match the declared type.
Trailing default arguments are supported. Function values have `fn(Args):
Return`; lambdas use the same function body form and capture lexical values
by snapshot. Generics work on functions, structs, and classes; implemented
constraints are `T: number` and `T: equatable`.

Structs have typed fields and positional construction. Enums are nominally
typed numeric members. Classes have fields, methods and `this`, with
`pub`, `private`, or `protected` visibility. Construction uses declared
fields; explicit constructors, inheritance, and class callbacks are not
implemented.

Arrays use `[a, b]` and `T[]`; nested arrays can use repeated `[]`. They are
mutable reference values. Built-ins `length`, `push`, `pop`, `clear`,
`insert`, `remove`, and `contains` operate on arrays. `for value in array`
iterates in order. Standard-library collection classes are described in
[stdlib.md](stdlib.md).

Control flow includes `if`/`else if`/`else`, `while`, C-style `for`,
start-inclusive/end-exclusive range `for`, array `for-in`, `repeat(count)`,
`switch` with `case`/`default`, `break`, and `continue`. Logical `and`/`or`
and `&&`/`||` short-circuit. Operators include arithmetic `+ - * / %`,
comparisons `< <= > >= == !=`, struct-instance type test `is`, assignments
`= += -= *= /= %= &= |= ^= <<= >>=`, bitwise `& | ^ ~ << >>`, logical
`and/or`, `&&/||`, unary `+ - ! not ~`, prefix/postfix `++/--`, conditional
`?:`, indexing, member access, and calls. String `+` concatenation is for
string operands; there is no string interpolation. `switch` arms do not fall
through. Operator tiers/precedence are detailed in
[the compiler syntax reference](../../../docs/syntax.md).

Use `throw value` and `try { ... } catch error { ... } end try`; the caught
`Error` currently exposes `message`. `defer` supports exactly one direct
named call, captured when registered and run in last-in-first-out order on
scope exit. Nullable types use `T?`; compare with `null` explicitly. Null is
not false, zero, or an integer address.

Modules are imported at file scope using `use "relative.zh" as alias` or
canonical `use zp.module as alias`. Paths resolve relative to the importing
file. Imported modules declare members at file scope or inside one
declaration-only `start { ... } stop` block. `pub` exports a declaration;
unmarked declarations are private. `export` and legacy `import` do not
replace these forms.

Output: `say(value)` emits one value and a newline; `printz(string, ...)`
concatenates strings without a newline. `printm` is a deprecated alias.
Consult [types.md](types.md) for numeric, pointer, and nullable details and
[cli.md](cli.md) for validation.
