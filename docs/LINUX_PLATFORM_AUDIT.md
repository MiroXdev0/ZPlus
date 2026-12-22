# Z+ Linux Platform Audit

Audit date: 2026-12-04  
Target exercised: Kali Linux x86-64  
Continuation baseline: branch `v1.4.0`, commit `3210108bb14670a8be3ff2d0bd166176559f9953`

This audit records implementation evidence and tests run on the target host. It
does not equate source presence, successful compilation, or interpreter tests
with native Linux support. The broader compiler and backend designs are
described in [NATIVE_BACKEND_ARCHITECTURE.md](NATIVE_BACKEND_ARCHITECTURE.md),
[NATIVE_BACKEND_ARCHITECTURE_AUDIT.md](NATIVE_BACKEND_ARCHITECTURE_AUDIT.md),
[NATIVE_RUNTIME_ABI.md](NATIVE_RUNTIME_ABI.md), and
[LANGUAGE_AND_COMPILER_AUDIT.md](LANGUAGE_AND_COMPILER_AUDIT.md).

## Platform Snapshot

The repository has a substantial Linux host path: CMake selects X11, builds
the compiler and Linux input/audio/physics runtimes, the native target selects
ELF/System V AMD64, and ZBuild has POSIX process code. The backend is Z+'s own
x86-64 emitter and ELF writers. On the Kali target, a clean isolated build and
all 52 registered CTests pass after the changes recorded here. Linux is still
not feature-identical to Windows: closures, optional aggregate layouts, and
native ZGraphics are not implemented, and ABI/graphics coverage is not
exhaustive.

## Subsystem Findings

| Area | Inspected implementation | Linux status and evidence |
|---|---|---|
| Lexer and source loading | `compiler/lexer`, `compiler/ModuleLoader.cpp` | Shared frontend; Linux build and module integration pass. Terminal input tests cover UTF-8 text and CRLF/final-line handling. Existing compiler audit notes ASCII-oriented identifiers; UTF-8 identifiers and unusual filesystem path cases remain unverified. |
| Parser and AST | `compiler/parser` | Shared frontend; generic-language, brace-syntax, parser semantics parity, module, and diagnostics tests pass. |
| Semantic analysis and types | `compiler/semantic` | Shared types, generics, classes, structs, enums and function checks compile; generic-language and class visibility tests pass. |
| IR, verifier and optimizer | `compiler/ir` | Typed IR verifier, optimizer, native unsupported-IR checks, and ABI metadata tests all pass. Native codegen verifies/optimizes an IR copy; machine IR is not yet the sole active selector. |
| Interpreter | `runtime/Runtime.cpp` | Interpreter integrations for JSON, HTTP, SQLite, data modules, audio, physics, strings, and modules pass. Unicode normalization now uses utf8proc on Linux with an explicit missing-library diagnostic. |
| Native x86-64 backend | `compiler/backend/native/X64CodeGenerator.cpp` | Native executable integration passes. Linux SysV runtime arguments use the integer-register ABI for encoded Z+ values; tests cover mixed calls, deferred stack arguments, recursion/control flow, strings, arrays, structs, JSON, numeric collections, memory, audio, physics, SQLite, and errors. Closures and optional aggregate layouts remain unsupported. |
| ELF executable/object writers | `compiler/backend/native/ELFWriter.cpp`, `ObjectFile.cpp` | ELF64 `ET_EXEC` and `ET_REL` writers exist. Native object test validates with `readelf`/`objdump`, links two objects through `zp link`, and executes the result. `zp link` now supplies `__zplus_entry`. GNU `ld` was exercised; LLD was not. Cross-object named global data remains unsupported per architecture docs. |
| System V ABI | `NativeTarget.cpp`, `X64CodeGenerator.cpp`, `NativeFrame.cpp` | ABI metadata, mixed function arguments, deferred calls, stack overflow arguments, runtime calls, and native execution pass. Exhaustive callee-saved preservation, every boundary count, and LLD remain unverified. |
| Runtime and memory | `runtime/InputRuntime.cpp`, `runtime/Runtime.cpp` | Linux runtime traces managed strings, arrays, and structs through masked roots and nested fields. Unit and native tests cover mutation, memory accounting, threshold control, collection, SQLite, and shutdown. Closures remain unsupported. |
| Standard library | `stdlib/zp/**`, `runtime/StandardLibrary.cpp` | All `zp.json` wrappers, numeric `zp.collections` operations, SQLite integration, and Unicode normalization execute in tests. Filesystem/process/time/crypto and every listed module were not individually tested end to end. |
| Graphics | `ZPGraphics/Platform/X11Window.cpp`, `ZPGraphics/Core` | X11 source compiled after fixing a const-correctness error in color cleanup. Core, module-check and geometry-helper tests passed. No X display or virtual display was verified; CMake does not build the Windows graphics native runtime on Linux, and Linux native graphics calls are not established. |
| Audio and physics | `runtime/audio`, `runtime/physics`, `tests/audio`, `tests/physics` | Headless API, interpreter and native audio/physics integrations pass. Device-specific behavior beyond the headless test configuration is not verified. |
| ZPM | `zpm`, `tests/zpm` | CLI/version and local package/dependency integration tests pass. |
| ZBuild | `zpbuild`, `tests/zbuild` | POSIX `fork`/`execvp`, templates, caching, native backend deployment, SQLite, audio, and physics integration tests pass. |
| CLI, modules and linking | `compiler/main.cpp`, `compiler/ModuleLoader.cpp`, `Linker.cpp` | Module integration passed. ELF object linking passes through public CLI with explicit `__zplus_entry`; Linux linker arguments are shell-quoted and a link-and-run test uses spaces and apostrophes in the output path. |
| Build, install and distribution | `CMakeLists.txt`, `cmake/CopyReleaseCompiler.cmake` | Full Linux build succeeded with GNU C/C++ 16.2.0, CMake 4.3.4 and Ninja. Release packaging previously failed because `file(GET_PERMISSIONS)` is not a valid CMake command; removed the redundant calls because `configure_file(COPYONLY)` preserves source permissions. Build output was isolated under `build-linux` after correcting the initial default destination side effect. Windows build was not run. |

## Test Evidence

Final Linux CTest result: 53/53 passed, 0 failed, 0 skipped.

Commands:

```sh
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release \
   -DZPLUS_RELEASE_BIN_DIR="$PWD/build-linux/release"
cmake --build build-linux -j2
ctest --test-dir build-linux --output-on-failure --parallel 2
```

`native_object_linking` validates ELF headers/sections/symbols/relocations with
`readelf`, disassembles with `objdump`, generates and links multiple objects
through `zp link`/GNU `ld`, and executes them. It also executes native fixtures
for numeric output, strings, arrays/collections, structs, and JSON. `native`
integration tests exercise runtime calls and interpreter/native parity. ABI
metadata, deferred stack arguments, audio, physics, SQLite, ZBuild, and ZPM
tests pass. `nm -g` lists the provider symbols `phase4Answer` and `phase4Bonus`;
`objdump -dr` shows `R_X86_64_PLT32` and `R_X86_64_PC32` relocations. The linked
program is ELF64 `ET_EXEC`, has an entry point, has executable permissions,
and ran successfully. LLD, Windows regressions, and actual display-server
rendering/input were not run.

## Continuation Audit Update

Verified continuation work:

- Linux native closure snapshot, escaped closure, nested-scope closure, and multiple-capture closures execute.
- Dynamic call IR return types now preserve callee/function signatures rather than contextual `say` types.
- Optional aggregate assignment/return now passes semantic and IR verification; primitive optionals and `Box?` fixtures execute.
- Linux ZPG native runtime exports wrap the existing X11 `zplus::graphics::Application` and pass native and Xvfb tests.
- GNU `ld` and LLD 21.1.8 pass single/multi-object, runtime import, quoted path, missing/duplicate/undefined symbol tests in the native object CTest.
- Release staging now includes `libzplus_graphics_runtime.so`.

Still unverified or unsupported:

- Full Windows PE/COFF native regression execution.
- Exhaustive native coverage for every standard-library module API.
- Real-desktop X11 stress tests beyond Xvfb smoke coverage.
- Exhaustive closure/optional lifetime combinations and precise GC stack maps.

## Priority Blockers

1. Implement or clearly diagnose native Linux closures and optional aggregate
   layouts; expand runtime exports beyond the implemented string/array/struct
   and selected standard-library operations.
2. Expand ABI conformance tests for full caller/callee-saved preservation,
   stack alignment, external calls, and boundary argument counts.
3. Add display-server-backed X11 graphics tests (for example with Xvfb) and
   test resource cleanup and input events.
4. Test LLD and run Windows regression tests in a Windows environment before
   claiming platform parity.

This audit is a working document. It records confirmed evidence without
classifying untested behavior as complete.