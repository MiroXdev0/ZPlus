# Z+ Language Development Status

This file replaces the superseded language improvement plan with a concise snapshot of implemented behavior and known boundaries. It does not promise future features or a release date. See [syntax.md](./syntax.md) for user-facing syntax and [BACKEND.md](./BACKEND.md) for execution limits.

## Current conventions

- Program entry uses a top-level `fn main(): void { ... }` function.
- All documented blocks use braces and close with `}`.
- Functions use `fn name(arguments): ReturnType { ... }` declarations.
- `let` declares mutable variables; `const` declares immutable values.
- `int`, `number`, fixed-width integers, and booleans remain distinct according to the type system. The compiler does not silently merge integer and floating-point semantics.
- `.zh` modules are loaded with file-scope `use` directives; public module members use `pub`.
- Prefix and postfix `++`/`--` and compound assignments are supported on valid mutable numeric lvalues.

## Implemented pipeline

The C++20 compiler lexes and parses source into an AST, performs semantic analysis, lowers to typed IR, verifies that IR, and applies supported optimizations. `zp run` uses the interpreter. `zp build` uses native x86-64 lowering and linking for the supported subset; unsupported native operations produce errors.

The interpreter and Windows x86-64 native path have executable coverage in this checkout. Linux x86-64 compiler and object paths exist, but Linux execution is not established by this Windows session. The freestanding target is experimental. macOS is not supported.

## Areas with restrictions

- Aggregate declarations and namespaces have declaration-placement restrictions; they cannot be nested inside `fn main`.
- Native support for managed values, runtime services, pointers, and aggregate layouts depends on target. Review the backend guide before claiming portability.
- Function pointers can be represented in some contexts, but indirect native calls are not implemented.
- Hosted services are unavailable in freestanding programs. Freestanding objects and links do not establish bootability.
- The compiler has no string interpolation syntax.

## How to verify a language change

Trace the feature through lexer, parser, semantic analysis, IR construction and verification, interpreter, and native backend as applicable. Add positive and negative regression coverage in the existing test areas, run both execution paths when supported, and update the syntax reference only after verifying behavior. A parser or `zp check` result alone is not evidence of runtime support.
