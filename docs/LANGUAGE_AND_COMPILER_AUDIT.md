# Z+ Language and Compiler Implementation Overview

This document summarizes the implementation in the current repository. It is not a feature proposal or a guarantee of equal support across backends. For source syntax, see [syntax.md](./syntax.md); for target limits, see [BACKEND.md](./BACKEND.md).

## Compiler pipeline

Z+ is implemented in C++20. `.zp` and `.zh` source passes through the lexer, recursive-descent parser and AST, semantic analyzer, typed IR builder and verifier, and optimizer. The compiler then runs the IR in the interpreter or lowers supported operations to native x86-64 code and links an executable. The interpreter and native compiler share typed IR, but do not share identical feature coverage.

Important implementation locations are `compiler/lexer/`, `compiler/parser/`, `compiler/semantic/`, `compiler/ir/`, `runtime/`, and `compiler/backend/native/`. The command-line entry and diagnostics are in `compiler/main.cpp`; module graph resolution is in `compiler/ModuleLoader.cpp`.

## Language implementation

The canonical program entry is a top-level `fn main(): void { ... }` function. Blocks use braces and close with `}`. Functions, conditionals, loops, switch arms, exception handlers, and unsafe regions use that block form. Variables support explicit and inferred types, mutability, and constants. `int` is signed 64-bit and distinct from binary64 `number`; fixed-width integers and explicit conversions remain distinct from floating-point values.

The compiler implements functions, constrained generics, closures, arrays, structs, classes, enums, namespaces, nullable types, modules, exceptions, and typed pointers. Their exact availability depends on scope and target. Aggregate declarations have placement restrictions and cannot be placed inside `fn main`; the syntax reference calls out that limitation. Arrays are mutable reference values and use the built-in collection functions documented there.

## Backends and platform evidence

Windows x86-64 interpreter and native PE execution are exercised in this checkout. Linux x86-64 ELF object and executable paths are present, but Linux execution is not verified by this Windows session. Native Linux runtime coverage is narrower than Windows. macOS is not a supported target. `x86_64-freestanding` is experimental and does not provide hosted Z+ services.

`zp check` validates compilation through IR generation. `zp run` executes through the interpreter. `zp build` invokes native compilation and reports unsupported IR; it does not switch to interpretation. Backend claims should be backed by an executable test on the target or suitable object inspection.

## Tooling and verification

The compiler version is defined in the root `CMakeLists.txt`; ZPBuild and ZPM have separate version constants. CMake registers the C++ unit tests and Z+ integration fixtures. Consult [CONTRIBUTING.md](../CONTRIBUTING.md) for the development workflow and the component guides for ZPBuild, ZPM, standard-library, graphics, audio, physics, and web APIs.
