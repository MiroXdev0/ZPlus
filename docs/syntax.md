# Z+ Syntax Reference

This reference describes syntax accepted by the current compiler. It follows the lexer, parser, semantic analyzer, IR, interpreter, and native backend. A successful `zp check` confirms compilation through IR generation; it does not prove that a program runs in every backend.

## Program entry and blocks

The program entry point is a top-level `main` function with no parameters and a `void`, `number`, or `int` return type. The canonical form is:

```zp
fn main(): void {
    say("Hello, Z+!")
}
```

Blocks use braces and close with `}`. Functions, conditionals, loops, switch arms, exception handlers, and unsafe regions use this same brace form. Semicolons between ordinary statements are optional.

## Variables and primitive types

`let` declares a mutable variable. Its type is inferred from an initializer unless an annotation is supplied. `const` requires an initializer and cannot be reassigned. A typed declaration may omit its initializer; such a local receives a numeric zero runtime default and is not inferred from later use.

```zp
fn main(): void {
    let count: int = 12
    let ratio: number = 1.5
    let label = "items"
    let ready: bool = true
    const limit: u32 = 20
    say(count)
    say(ratio)
    say(label)
    say(ready)
    say(limit)
}
```

Primitive types include `number` (IEEE-754 binary64), `int` (signed 64-bit), fixed-width signed and unsigned integers (`i8` through `i64`, `u8` through `u64`), `isize`, `usize`, `string`, `char`, `bool`, and `void` for function results. `int` and `i64` are distinct types. `boolean` aliases `bool`, and `character` aliases `char`; use `bool` and `char` in new code. Numeric conversions are explicit where types differ; mixed integer and `number` arithmetic produces `number`.

Array types use `ElementType[]`; nullable types use `Type?`. `unknown` is an internal inferred type for a declaration without an initializer or annotation and is not a source type name. A function type has the form `fn(ArgumentType): ReturnType`.

## Functions, generics, and closures

Use `fn name(arguments): ReturnType { ... }`. Omitting the return annotation means `void` for ordinary functions. Default values are supported for trailing parameters. Top-level functions can be called before their definition.

```zp
fn double(value: int): int {
    return value * 2
}

fn identity<T: equatable>(value: T): T {
    return value
}

fn main(): void {
    say(double(3))
    say(identity("Z+"))
}
```

The currently implemented generic constraints are `T: number` and `T: equatable`. Lambdas use function syntax and capture values by snapshot. Indirect calls through function-pointer values are not implemented in the native backend.

## Conditions and loops

`if` supports `else if` and `else`. Supported loops are `while`, C-style `for`, range iteration, array iteration, and `repeat`. Prefix and postfix `++` and `--`, plus `+=`, `-=`, `*=`, and `/=`, are supported for mutable numeric lvalues. Increment and decrement expressions preserve their prefix or postfix result semantics.

```zp
fn main(): void {
    let count: int = 0
    count++
    if count < 2 {
        count += 1
    } else if count == 2 {
        count--
    } else {
        count = 0
    }

    while count > 0 {
        count--
    }

    for (let index: int = 0; index < 3; index++) {
        say(index)
    }

    for item in [4, 5] {
        say(item)
    }

    repeat(1) {
        count++
    }
}
```

Range iteration uses an inclusive lower bound and exclusive upper bound; both expressions are evaluated once. Array iteration visits elements in index order. `switch` uses `case` and `default` arms. `break`, `continue`, and `return` are supported.

## Arrays and standard library calls

Arrays are mutable reference values. The built-in functions `length`, `push`, `pop`, `insert`, `remove`, and `contains` operate on arrays. Indices and insertion positions are checked at runtime. Empty-array `pop` and invalid positions report runtime errors. Backend coverage is listed in [BACKEND.md](./BACKEND.md).

## Modules and imports

Source files use `.zp`; importable modules use `.zh`. A `use` directive appears at file scope. Import a relative module with `use "helpers.zh" as helpers` or a standard-library module with `use zp.math as math`. Public module declarations use `pub`. The full loading and visibility rules are in [MODULES.md](../MODULES.md).

## Aggregate declarations and placement

The compiler implements structs, classes, enums, and namespaces, but their declaration-placement rules do not allow declarations inside `fn main`. The canonical complete-program examples in this guide therefore do not include aggregate declarations. Their construction, member access, layout, and backend limits are described in [BACKEND.md](./BACKEND.md), [FREESTANDING.md](./FREESTANDING.md), and the corresponding tests.

## Exceptions and unsafe operations

`try { ... } catch error { ... }` handles Z+ exceptions. `throw` raises a value. `defer` accepts one direct named function call. Pointer address-of, dereference, indexing, arithmetic, and casts require `unsafe { ... }`. The interpreter checks supported accesses against live allocations and slots; native pointer casts cannot validate address mapping or lifetime. See [FREESTANDING.md](./FREESTANDING.md) for target limits.

## Input and output

`say(value)` writes one value and a newline. `printz(values...)` writes string arguments consecutively without adding a newline. `read<T>(prompt)` reads and converts `string`, `int`, `number`, or `bool`; `read(prompt)` returns a string. Invalid typed input reports a runtime diagnostic.

## Diagnostics and commands

`zp check file.zp` checks imports, syntax, semantics, and IR generation. `zp run file.zp` executes with the interpreter. `zp build file.zp -o output` compiles a native executable; unsupported native operations are errors and do not fall back to interpretation. `--diagnostics=json` emits JSON diagnostics for supported checking commands. Human-readable diagnostics include source excerpts when a source span is available.

## Verified limits

The compiler version is defined in the root `CMakeLists.txt`. Windows x86-64 interpreter and native PE execution are exercised in this checkout. Linux x86-64 ELF paths exist, but this Windows session does not verify Linux execution. macOS is not a supported target. The `x86_64-freestanding` target is experimental; see [FREESTANDING.md](./FREESTANDING.md).
