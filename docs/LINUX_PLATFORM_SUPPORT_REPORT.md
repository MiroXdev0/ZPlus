# Z+ 1.4.0 Linux Platform Support Report

Target: Kali Linux x86-64  
Branch/baseline: `v1.4.0`, `3210108bb14670a8be3ff2d0bd166176559f9953`
Result: the Linux build and registered Linux test suite pass; Linux is **not yet feature-identical to Windows**.

## Environment and Commands

Toolchain: GNU C/C++ 16.2.0, CMake 4.3.4, Ninja, GNU `ld`. The build used the separate `build-linux` directory and directed Release copies into that tree.

```sh
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DZPLUS_RELEASE_BIN_DIR="$PWD/build-linux/release"
cmake --build build-linux -j2
ctest --test-dir build-linux --output-on-failure --parallel 2
```

Final result: **53/53 CTests passed, 0 failed, 0 skipped**. This includes frontend, semantic, IR verifier/optimizer, interpreter, closures, optionals, native executable/object, ZPG, runtime, standard library, graphics core, ZPM, ZBuild, audio, physics, SQLite, and integration tests.

## ELF, Linking, and ABI Evidence

The CTest `native_object_linking` invokes `readelf` and `objdump`, links through
`zp link`/GNU `ld`, and executes the generated programs. Additional direct
inspection commands were:

```sh
readelf -h build-linux/native-object-link-test/multi_object_a.o
nm -g build-linux/native-object-link-test/multi_object_a.o
objdump -dr build-linux/native-object-link-test/multi_object_b.o
readelf -h "build-linux/native-object-link-test/multi object 'quoted'"
stat -c '%A %n' "build-linux/native-object-link-test/multi object 'quoted'"
```

The provider object exposes `phase4Answer` and `phase4Bonus`; the consumer
contains `R_X86_64_PLT32` function-call and `R_X86_64_PC32` data relocations.
GNU `ld` links the objects through `zp link`, which supplies
`-e __zplus_entry` internally.

The linked result was inspected as ELF64 `ET_EXEC` with a nonzero entry point
and filesystem mode `-rwxrwxr-x`. The test executes the generated program. A
second link-and-run case uses an output path containing spaces and apostrophes.

System V coverage includes native mixed-argument calls, deferred calls with stack overflow arguments, runtime calls, control flow, closures, optionals, and actual execution. Runtime numeric arguments are passed in GPRs as encoded Z+ values. `native_abi_metadata` passes. GNU `ld` and LLD 21.1.8 both passed single/multi-object, runtime-import, quoted-path, duplicate, undefined, and missing-symbol tests. Exhaustive callee-saved and every-boundary verification remains residual.

## Feature Classification

| Classification | Features and evidence |
|---|---|
| Implemented and tested | Linux compiler build; lexer/parser/semantic suite; typed IR verifier and optimizer; interpreter; ELF64 executable and relocatable-object generation; GNU `ld` multi-object linking; native numeric/string output; managed strings, arrays, structs, GC roots and memory controls; JSON; numeric `zp.collections`; SQLite; Linux audio and physics runtime calls; ZPM local-package integration; ZBuild native backend/runtime deployment. |
| Implemented but not fully tested | SysV register preservation and all argument-count/type combinations; broad native coverage for every standard-library operation; audio device recovery; full X11 rendering/input/resource lifecycle. X11 code compiles and graphics core/module/geometry tests pass, but no display-server-backed rendering run was performed. |
| Unsupported with explicit diagnostic | Linux native closures; optional aggregate layouts/coalescing/unwrapping; native ZGraphics imports/runtime; native builtins that still require Windows-only graphics/web/data/runtime exports. Cross-object source-level named global data is unsupported. |
| Blocked by external dependency or environment | Unicode normalization dynamically requires `libutf8proc`; it is installed and tested on this Kali host, and absence produces an explicit error. Windows regression tests could not run in this Linux environment. Actual X11 display tests and LLD were not exercised. |

## Runtime and Ecosystem Results

`input_runtime_helpers` covers Linux managed string/array/struct allocation, nested reference tracing, array mutation, collection, and shutdown. Native fixtures verify array indexing/mutation, structs/type checks, JSON operations, and dynamic-array interpreter/native parity including heap accounting and garbage collection.

Audio and physics native integration, their ZBuild integrations, SQLite native deployment, local ZPM package installation, and general ZBuild integration pass. The SysV runtime-call register correction resolved the invalid audio/physics handle failures observed earlier in the campaign.

## Continuation Results

Final Linux CTest result: **53/53 passed, 0 failed, 0 skipped**.

Verified with the final GNU/Ninja build:

- Native closure snapshots, multiple captures, escaped closures, and nested-scope closures execute and print the correct values.
- Primitive optionals pass. Aggregate `Box?` values support null/present checks, reassignment, argument passing, and returns.
- Native Linux ZPG builds and executes under Xvfb. Window creation, drawing, update, hide/show, resize, close, and repeated lifecycle were exercised.
- GNU `ld` and LLD 21.1.8 both passed single-object, multi-object, runtime-import, quoted-path, duplicate-symbol, and undefined/missing-symbol tests.
- GNU/Ninja Release, GCC/Unix-Makefiles Release, Clang 21/Ninja Release, and GNU/Ninja Debug builds passed.
- ZPBuild integration, ZPM local-package integration, SQLite, audio, physics, JSON, Unicode, HTTP, parser, modules, and native runtime suites passed.
- Release package copied outside the repository executed `zp`, `zpbuild`, `zpm`, native numeric output, and native ZPG.
- The Windows toolchain/runner was not available locally. The existing matrix CI includes `windows-latest`; actual Windows execution remains unverified in this session.

## Cross-Platform Feature Matrix

| Area | Linux | Windows | Evidence/status |
|---|---|---|---|
| Compiler frontend and semantics | Supported | Supported | Shared frontend; Linux CTests pass. |
| Typed IR/verifier/optimizer | Supported | Implemented | Linux pass; Windows not run here. |
| Interpreter | Supported | Supported | Linux CTests pass. |
| Native code generation | Partially supported | Implemented | Linux closures, optionals, arrays, structs, JSON, collections, memory and runtime calls execute. General aggregate/closure coverage is not exhaustively complete. |
| System V/Microsoft ABI | Implemented subset | Implemented subset | Linux pass; full callee-saved and boundary matrix is residual. |
| ELF/COFF object and executable | ELF implemented/tested | COFF implemented/tested | GNU ld and LLD pass Linux object/executable tests; Windows PE not run locally. |
| Managed strings/arrays/structs | Supported subset | Supported | Linux GC and native fixtures pass. |
| Closures | Implemented/tested | Implemented subset | Snapshot, escaped, nested, and multiple captures pass Linux native execution. |
| Primitive optionals | Supported/tested | Supported | Linux primitive and aggregate optional fixtures pass. |
| Aggregate optionals | Implemented subset/tested | Implemented subset | Null/present, pass/return and reassignment pass; unwrapping/coalescing remains outside documented semantics. |
| ZPG | Implemented/tested under X11/Xvfb | Implemented | Linux core/native CTests pass under Xvfb; real desktop rendering was not required but the display is available. |
| Audio/physics | Supported/tested | Implemented | Linux native and ZBuild integrations pass. Device-specific hotplug limits remain. |
| SQLite | Implemented/tested | Implemented | Linux native ZBuild/runtime tests pass. |
| ZPBuild | Supported/tested | Implemented | Linux build, cache, templates, native/runtime deployment pass. |
| ZPM | Supported/tested | Implemented | Linux local package/dependency integration passes. |
| Standard library | Partially supported | Broad | Linux CTests cover JSON, collections, Unicode, SQLite, HTTP, web, files, crypto/runtime areas; modules not exercised end-to-end remain partially verified. |

## Standard-Library Matrix

| Module area | Linux status | Evidence |
|---|---|---|
| Arguments/environment/system/time | Partial | Interpreter/native/runtime CTests include input, environment, HTTP, and time-adjacent paths; exhaustive process matrix remains. |
| Audio/physics | Supported subset | Headless, interpreter, native, and ZBuild CTests pass. |
| Collections | Supported | Native sum and array mutation/index/contains tests pass. |
| Crypto | Partial | Shared interpreter/runtime tests; native-end-to-end coverage not complete. |
| Files/filesystem/paths/process | Partial | ZPBuild/process and runtime tests pass; no exhaustive native matrix for every module API. |
| Graphics | Supported subset under X11 | Native ZPG and Xvfb CTests pass; image/font/device edge cases remain residual. |
| HTTP/web/JSON | Supported subset | HTTP/web/JSON CTests pass. |
| Logging/random/registry/math | Partial or implemented subset | Module source exists and interpreter coverage exists; native-end-to-end coverage is not complete for every API. |
| Memory | Supported subset | Rooting, array/struct/closure tracing, heap accounting, collection and threshold controls pass. |
| SQLite | Supported | Native ZBuild/runtime CTests pass via dynamic loading. |
| Strings/Unicode | Supported subset | String native operations and utf8proc normalization pass; platform-specific edge cases remain. |

## Remaining Work

- Exhaustively test all System V caller/callee-saved registers and every ABI boundary count.
- Expand closure capture semantics to all advanced lifetime/interleaved GC cases beyond the passing snapshot, escape, nested, and multiple-capture fixtures.
- Expand optional aggregate unwrapping/coalescing if/when the existing language semantics add those operations; no new syntax was invented here.
- Run real Windows PE, graphics, linker, object, and native parity suites; the existing matrix workflow is prepared but actual Windows execution was unavailable locally.
- Run broad native standard-library matrices beyond passing interpreter/runtime modules; LLD and GNU linker execution are verified.
- Continue X11 real-desktop, image/font, resize/input, and resource stress tests beyond Xvfb smoke coverage.
