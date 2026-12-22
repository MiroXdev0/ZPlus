# Z+ Linux Platform Progress

Release: Z+ 1.4.0  
Target: Kali Linux x86-64  
Started from `v1.4.0` at `3210108bb14670a8be3ff2d0bd166176559f9953` with a
clean worktree.

## Phase 1: Architecture Audit

Inspected the native backend architecture and audit, runtime ABI, language and
compiler audit, game-development audit, CMake targets/test registrations, Linux
native linker/object generation, X11 backend, Linux input runtime, and relevant
ZBuild/ZPM implementations. The findings and subsystem status are recorded in
[LINUX_PLATFORM_AUDIT.md](LINUX_PLATFORM_AUDIT.md).

Confirmed that Linux support already has a custom x86-64 ELF backend, an ELF
object writer/link workflow, System V ABI policy, X11 graphics source, and
POSIX process support. The platform is not feature-parity complete: Linux
closures, optional aggregates, and native ZGraphics remain unsupported, and
several Windows-only runtime builtins remain outside the Linux native ABI.

## Phase 2: Native Linux Backend and Build Fixes

Implemented:

- `zp link` passes `-e __zplus_entry` to GNU `ld` for Linux ELF objects.
- The ELF object integration test now exercises the public `zp link` command,
  then executes its multi-object result.
- Linux numeric output uses the existing shared number formatter, exported by
  `libzplus_input_runtime.so` as `zpi_number_text`.
- Fixed the Linux generated string-output loop so its byte index is initialized
  once before iteration instead of resetting every iteration.
- Fixed X11 color cleanup to pass a mutable pixel value to `XFreeColors`.
- Removed unsupported `file(GET_PERMISSIONS)` usage from the Release compiler
  packaging script; `configure_file(COPYONLY)` already preserves source mode.
- Added `tests/native/linux_numeric_output.zp` and bounded its execution test.
- Added Linux managed strings, arrays, structs, root tracing, numeric
  `zp.collections` operations, and all public `zp.json` wrappers to the input
  runtime.
- Routed those Linux operations through the native generator/runtime ABI and
  added ELF execution fixtures for strings, arrays/collections, structs, and
  JSON.
- Extended `input_runtime_helpers` to test array mutation, struct fields/type
  IDs, nested reachability, collection, and shutdown.
- Corrected Linux System V runtime calls to pass encoded Z+ numeric arguments
  through GPRs; direct Z+ function calls continue to use independent integer
  and floating-point argument allocation. Audio and physics native integrations
  now pass.
- Added Linux memory heap/object accounting, collection, collection counts, and
  configurable thresholds. The existing dynamic-array stress fixture now runs
  with interpreter/native parity and reaches/reclaims managed data.
- Exposed the existing SQLite implementation through the Linux input runtime;
  ZBuild's packaged SQLite native integration now passes.
- Implemented Linux NFC/NFD/NFKC/NFKD normalization through dynamically loaded
  utf8proc, with an explicit error if the runtime library is unavailable.
- Added Linux memory heap/object reporting, forced collection, collection count,
  and threshold control; `dynamic_arrays.zp` now passes interpreter/native
  parity including GC/reclamation behavior.
- Exposed the existing SQLite implementation through the Linux input runtime;
  the ZBuild native backend deployment test now passes.
- Fixed Linux native runtime argument placement: encoded Z+ numbers passed to
  imported C runtime APIs now use SysV GPRs. Native audio and physics tests
  passed after this correction.
- Quoted Linux linker arguments and verified linking/execution when the output
  filename contains spaces and apostrophes.

Build environment: GNU C/C++ 16.2.0, CMake 4.3.4, Ninja, Linux x86-64. The
complete `cmake --build build-linux -j2` succeeded. The build directory uses
`ZPLUS_RELEASE_BIN_DIR=build-linux/release` to avoid tracked release artifacts.

Validation:

- `cmake --build build-linux -j2` passed for all targets.
- `ctest --test-dir build-linux --output-on-failure --parallel 2` passed all
  53/53 tests, with 0 failures and 0 skips.
- `native_object_linking` passes ELF inspection, public `zp link` multi-object
  linking, actual execution, and Linux numeric/string/array/struct/JSON tests.
- `native_executable_integration`, `input_runtime_helpers`, audio/physics,
  SQLite/ZBuild, parser parity, and ZPM local-package tests pass.
- Final full CTest run: 53/53 passed, 0 failed, 0 skipped.
- Direct ELF checks confirmed ELF64 `ET_REL` objects and ELF64 `ET_EXEC` output;
  `nm`, `objdump`, GNU `ld`, executable permissions, and actual execution were
  verified.
- Windows tests were not run; this session is on Linux.

Remaining: Linux native closures, optional aggregate layouts, ZGraphics runtime
integration, comprehensive ABI boundary tests, broad native coverage for every
standard-library module, actual X11 display/input tests, LLD validation, and
Windows regression verification.

## Continuation Phase

Verified continuation implementation:

- Linux closure allocation and capture lifetime now use the managed input runtime, with function-index dispatch and capture retrieval.
- Native dynamic-call result types preserve the callee signature instead of contextual operand types.
- Escaped, nested-scope, and multiple-capture closure fixtures execute on Linux.
- Optional aggregate assignment/return pass semantic and IR verification; primitive and `Box?` native fixtures execute.
- Linux native ZPG runtime is a shared `libzplus_graphics_runtime.so` over the existing X11 `Application` API.
- Xvfb core and native ZPG CTests pass.
- GNU `ld` and LLD 21.1.8 pass object/executable/runtime-import/diagnostic tests.
- GCC/Make, Clang/Ninja, GNU/Ninja, and GNU/Ninja Debug builds passed.
- Final Linux CTest campaign passed 53/53.
- Release package smoke passed outside the repository, including native ZPG and ecosystem binaries.

## Next Phase

Continue with closure/optional representations and native graphics/runtime
coverage, each behind generated-program regression tests. The Linux suite is
green, but Windows regression and display-server verification remain
outstanding; do not claim Windows/Linux feature parity yet.