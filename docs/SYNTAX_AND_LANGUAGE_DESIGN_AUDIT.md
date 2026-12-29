# Z+ Syntax and Language Status

This document records current implementation findings. It replaces earlier syntax design questions with a source-backed status summary. It does not describe unimplemented proposals as working features.

## Canonical source form

Complete programs use a top-level `fn main(): void { ... }` entry function. Blocks are delimited by braces and naturally close with `}`. Function declarations use `fn name(arguments): ReturnType { ... }`; mutable locals use `let`, constants use `const`, and types may be inferred from initializers. The full reference is [syntax.md](./syntax.md).

## Implemented language areas

- Primitive types include `int`, `number`, fixed-width integers, `string`, `char`, `bool`, nullable types, and `void` return types. `int` and `number` remain distinct.
- Functions, trailing default parameters, constrained generics, function values, lambdas, and snapshot captures are implemented within documented scope.
- `if`/`else`, `while`, C-style `for`, range/array iteration, `repeat`, `switch`, exceptions, and the `break`, `continue`, and `return` statements are parsed and lowered.
- Prefix and postfix increment/decrement and compound assignment are implemented for supported mutable numeric lvalues.
- Arrays are mutable reference values. The supported operations include `length`, `push`, `pop`, `insert`, `remove`, and `contains`.
- Modules use `.zh` files, file-scope `use` directives, and `pub` visibility for exported declarations.
- Structs, classes, enums, namespaces, raw pointers, and memory intrinsics have target and placement restrictions described in the syntax and backend guides.

## Backend and execution limits

The interpreter and native x86-64 backend consume typed IR but support different subsets. Windows x86-64 interpreter and native PE execution are exercised in this checkout. Linux native paths exist but are not verified on Linux here. macOS is unsupported. The freestanding target is experimental. A successful `zp check` does not prove execution support; use `zp run` and `zp build` for the relevant path.

## Verification sources

Grammar and parser behavior are covered by `tests/parser/`. Type and IR behavior are covered by `tests/compiler/`; runtime and backend behavior are covered under `tests/runtime/`, `tests/native/`, and other component test directories. Root CMake registers the tests. See [BACKEND.md](./BACKEND.md) for target-specific limits and [LANGUAGE_AND_COMPILER_AUDIT.md](./LANGUAGE_AND_COMPILER_AUDIT.md) for the pipeline map.
