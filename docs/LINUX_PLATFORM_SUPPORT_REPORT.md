# Z+ 1.4.0 Linux Platform Support Report

Historical verification report for the named 1.4.0 baseline. It does not
certify Linux behavior in the current checkout; see [BACKEND.md](./BACKEND.md).

Target: Kali Linux x86-64  
Branch/baseline: `v1.4.0`, `e4add8a7ea37c8c31b7fd0d2036bfd7b9ab2e64c`  
Result: the Linux build and registered Linux test suite pass; Linux is **not yet feature-identical to Windows**.

## Environment and Commands

Toolchain: GNU C/C++ 16.2.0, CMake 4.3.4, Ninja, GNU `ld`. The build used the separate `build-linux` directory and directed Release copies into that tree.

```sh
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DZPLUS_RELEASE_BIN_DIR="$PWD/build-linux/release"
cmake --build build-linux -j2
ctest --test-dir build-linux --output-on-failure --parallel 2
```

Final result: **52/52 CTests passed, 0 failed, 0 skipped**. This includes frontend, semantic, IR verifier/optimizer, interpreter, native executable/object, runtime, standard library, graphics core, ZPM, ZBuild, audio, physics, SQLite, and integration tests.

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

System V coverage includes native mixed-argument calls, deferred calls with stack overflow arguments, runtime calls, control flow, and actual execution. Runtime numeric arguments are passed in GPRs as encoded Z+ values. `native_abi_metadata` passes. These tests do not exhaustively prove every callee-saved register, stack-alignment boundary, or external-call combination. LLD was not tested.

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

## Remaining Work

Linux does not yet match Windows feature-for-feature. Priority gaps are closure and optional-value representations, a native ZGraphics runtime with display-server-backed tests, broader native standard-library/runtime exports, exhaustive ABI conformance, and Windows regression verification. GCC/Ninja were tested; Clang, Make, and LLD were not.
