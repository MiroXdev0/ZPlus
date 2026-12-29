# Z+ Repository Guide for AI Agents

This guide maps the implementation and gives the verified development workflow for this checkout. Treat source code, tests, and current component documentation as the source of truth. Do not infer backend support from a roadmap or an old audit.

## Project overview

Z+ is a statically typed programming language implemented in C++20. Its compiler pipeline is:

```text
.zp/.zh -> lexer -> parser/AST -> semantic analysis -> typed IR
        -> verification/optimization -> interpreter or native x86-64 backend
```

The interpreter and native compiler share typed IR, but their feature coverage is not identical. `int` is signed 64-bit and `number` is IEEE-754 binary64; they are distinct. The current compiler version is `1.4.1-lowlevel-beta`. ZPM and ZPBuild are separately versioned at `1.0.0` in CMake. Windows x86-64 is exercised for interpreter and native PE builds here. Linux x86-64 ELF paths and compiler tests exist but need Linux execution to verify; macOS is unsupported. `x86_64-freestanding` is experimental.

New programs should use brace blocks and `start { ... } stop` or `fn main()`. Matching `end <kind>` terminators remain accepted after blocks for compatibility; `stop` remains the entry-block terminator. Consult [docs/syntax.md](./docs/syntax.md) for implemented grammar and limits.

## Repository map

| Area | Important locations | Inspect when |
|---|---|---|
| CLI and module loading | `compiler/main.cpp`, `compiler/ModuleLoader.cpp` | Changing commands, imports, source graph, or top-level diagnostics |
| Lexer and tokens | `compiler/lexer/` | Changing tokenization, keywords, or operators |
| Parser and AST | `compiler/parser/Parser.cpp`, `Parser.hpp`, `AST.hpp` | Changing grammar, syntax recovery, or source spans |
| Semantic analysis and types | `compiler/semantic/Analyzer.cpp`, `Type.hpp`, `Type.cpp`, `BuiltinRegistry.*` | Changing name resolution, typing, built-ins, or constraints |
| Typed IR | `compiler/ir/IR.hpp`, `IRBuilder.cpp`, `IRVerifier.cpp`, `IROptimizer.cpp` | Lowering AST, validating operations, or preserving optimization semantics |
| Interpreter and runtime | `runtime/Runtime.cpp`, `Runtime.hpp`, `StandardLibrary.cpp`, `InputRuntime.cpp` | Runtime behavior, built-ins, errors, or hosted services |
| Native backend | `compiler/backend/native/` | Machine IR, x86-64 emission, object writing, linking, and target support |
| Diagnostics | `compiler/main.cpp`, parser/semantic diagnostic code, `runtime/Runtime.cpp` | Error codes, source excerpts, spans, or formatting; preserve JSON output |
| Standard library | `stdlib/zp/`, `stdlib/README.md` | Module APIs, signatures, or platform caveats |
| ZPM | `zpm/main.cpp`, `zpbuild/Packages.*`, `RegistryClient.*`, `docs/ZPM.md` | Package commands, resolution, archives, or registry behavior |
| ZPBuild | `zpbuild/`, `docs/ZBUILD.md` | Project configuration, build graph, templates, or test targets |
| VS Code extension | `ZPlus_VS_code_extension/` | Highlighting, snippets, editor commands, or extension tests |
| Tests | `tests/`, root `CMakeLists.txt` | Finding regression coverage and test registration |
| Docs and examples | `docs/`, `MODULES.md`, `examples/`, `test_program/` | Confirming user-facing syntax, known limits, and working patterns |
| Graphics | `ZPGraphics/`, `runtime/graphics/`, `stdlib/zp/graphics/` | ZPG API and native/interpreter rendering behavior |

Useful focused references include [backend support](./docs/BACKEND.md), [syntax](./docs/syntax.md), [standard library](./stdlib/README.md), [ZPBuild](./docs/ZBUILD.md), [ZPM](./docs/ZPM.md), [freestanding](./docs/FREESTANDING.md), and [ZGraphics](./ZPGraphics/README.md). The root [README](./README.md) is the user-facing project introduction.

## Build and test workflow

Requirements are CMake 3.20+, a C++20 compiler, and Git. The first CMake configure fetches pinned Box2D and miniaudio sources, so it needs network access unless they are already cached. Windows uses the Visual Studio C++ toolchain and Windows SDK. Linux also requires libcurl and X11 development files.

Visual Studio multi-configuration workflow from the repository root:

```powershell
cmake -S . -B build
cmake --build build --config Debug --parallel 8
ctest --test-dir build -C Debug --output-on-failure
cmake --build build --config Release --parallel 8
```

The compiler and tool executables are under `build/Debug/` or `build/Release/` for Visual Studio. With a single-configuration generator, omit `--config Debug` or `--config Release`; executables are directly under `build/`. Use the freshly built `zp`, not an unrelated executable on `PATH`.

CTest includes compiler/IR, interpreter, native, standard-library, graphics, package, project-build, and other integration tests. Confirm exact names with `ctest --test-dir build -C Debug -N`. Useful focused invocations in this checkout:

```powershell
ctest --test-dir build -C Debug -R "^(generic_language|freestanding_language|parser_brace_syntax)$" --output-on-failure
ctest --test-dir build -C Debug -R "^(zgraphics_core|zgraphics_framebuffer_api)$" --output-on-failure
ctest --test-dir build -C Debug -R "^(zpm_local_package_integration|zbuild_integration|zbuild_templates)$" --output-on-failure
```

For a compiler change, trace it through lexing/parsing, semantics, IR, verification, interpreter, and native lowering as applicable. Add positive and negative regression cases, then execute both interpreter and native paths when supported. `zp check` or parser success alone does not establish runtime or native support. Do not run freestanding ISO/QEMU boot workflows or modify existing boot assets unless the user specifically asks.

### VS Code extension

The extension is a separate Node project. Its `package.json` defines `check` and `test` scripts. From its directory, install dependencies and run both:

```powershell
cd ZPlus_VS_code_extension
npm ci
npm run check
npm test
```

These commands check JavaScript syntax and run the extension's Node tests; they do not build or install the Z+ compiler.

## Coding rules

- Read the affected implementation and nearby component references before editing. Trace actual behavior instead of guessing where a feature lives.
- Inspect related tests before changing behavior. Preserve existing syntax and behavior unless the request explicitly authorizes a breaking change.
- Follow the existing architecture and local coding style. Avoid unrelated refactors, speculative features, and unnecessary dependencies.
- Keep `int` and `number` distinct. Do not add implicit conversions without an explicit language decision.
- Preserve JSON diagnostic compatibility and source spans. Report unsupported native IR clearly; never route native builds through interpretation.
- Keep hosted services out of freestanding targets. Verify each claimed backend and platform with an executable test or suitable object inspection.
- Add regression tests and update user documentation when behavior changes. Keep comments useful and limited.
- Do not modify generated binaries, build outputs, or unrelated files unnecessarily. Never discard or overwrite unrelated user changes in a dirty worktree.
- Do not commit, push, publish packages, deploy, or release unless explicitly authorized.

## Agent checklist

1. Read the relevant source, tests, and component documentation.
2. Check worktree status and preserve all pre-existing changes.
3. Implement the smallest complete change across affected pipeline stages.
4. Build and run focused tests, then broader tests when scope warrants.
5. Review the diff and report exactly what changed, what passed, what was not run, and remaining limitations.
