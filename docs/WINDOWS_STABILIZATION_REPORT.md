# Windows Stabilization Report

Historical verification snapshot. Current target claims and active limits are
maintained in [BACKEND.md](./BACKEND.md).

Measurement date: 2026-12-03  
Repository HEAD: `ff069876449f1b7f4be7b76f19b7810665fd42c9`

## Summary

Six reproducible defects/build failures were corrected:

1. ZBuild parsed compiler diagnostics as part of the `zp dependencies` JSON response.
2. ZBuild's Windows process launcher dropped empty arguments.
3. Windows graphics creation and resizing used outer-frame dimensions instead of the documented client dimensions.
4. Programmatic Windows window close omitted the `Closed` event.
5. `filesystem.moveFile` could delete an existing destination before discovering that the source could not be moved.
6. The web-runtime test executable omitted `TextEncoding.cpp`, so it failed to link.

The extension test for imported-module diagnostics was also corrected to select the semantic error rather than a warning from the same file. This was a test-selection issue, not a compiler diagnostic defect.

## Environment and baseline

- OS: Windows 10.0.26300
- Compiler: Z+ 1.4.0
- C++ toolchain: MSVC 19.51.36260.0, Visual Studio 18
- Windows SDK: 10.0.28000.0
- CMake/CTest: 4.4.4
- Node.js/npm: 24.19.0 / 11.17.0
- Baseline commit: `ff069876449f1b7f4be7b76f19b7810665fd42c9`
- Build directory: `C:\Users\miros\.copilot\session-state\7268cead-20da-4cdc-b86d-bf736f91e878\windows-msvc-build`
- Release outputs were directed to the build directory's `release-bin`, not the repository's `bin`.

The initial worktree contained 258 changed paths and no staged changes. Existing modifications were retained; no reset, clean, stash, or commit was performed. At final inspection Git reported 270 staged paths; that index state was left untouched as directed, and no commit was made. The installer files were not actually marked assume-unchanged (their `git ls-files -v` tag was uppercase `H`, the normal state); no index-flag change was needed.

## Findings and fixes

| Area | Reproduction and cause | Change |
|---|---|---|
| ZBuild dependency discovery | `zbuild_integration` and `zbuild_templates` failed with `invalid JSON at byte 0`. `zp dependencies` emitted valid JSON on stdout and warnings on stderr; `runProcess` merged both streams before `Dependencies.cpp` parsed the response. | Added an option for process execution to leave stderr separate and used it for dependency discovery. Other process callers keep the existing merged-output behavior. |
| Windows process arguments | A child process launched through ZBuild did not receive an empty argument because the Windows argument quoter left empty strings unquoted. | Empty arguments are now quoted. `zbuild_unit` launches itself with an empty argument, a plain argument, and a spaced argument, then checks the exact received values. |
| Windows graphics sizing | The API documentation promises client dimensions, but `CreateWindowExW` and `SetWindowPos` received those dimensions as outer-frame sizes. | Convert client bounds to window bounds with `AdjustWindowRectEx`. The graphics core test verifies both initial and resized client dimensions. |
| Windows graphics close event | `close()` called `DestroyWindow` directly, bypassing the `WM_CLOSE` handler that queues `Closed`. | `close()` sends `WM_CLOSE`; the core test drains the event queue and verifies `Closed`. |
| Installer file move | Reproduced by moving a missing source over an existing destination with `overwrite=true`: the old implementation removed the destination first, then the rename failed. | Removed the destructive pre-delete. Windows now uses `MoveFileExW` with replacement when requested; other platforms rename directly. The installer integration test checks that the original destination content survives a failed move, in both interpreter and native runs. |
| Web test target | The baseline MSVC build could not link `zp_web_runtime_tests`: `Web.cpp` referenced `percentEncode` and `percentDecode`, but the target omitted their implementation. | Added `runtime/TextEncoding.cpp` to the test target. The test executable now builds and `web_runtime_utilities` runs. |

The imported-module extension test previously selected the first diagnostic for a file, which could be a legacy-syntax warning before the semantic error. It now selects the error diagnostic. Manual compiler reproduction confirmed the semantic error was correctly reported on line 3.

## Verification

### Build

Command:

```powershell
cmake --build C:\Users\miros\.copilot\session-state\7268cead-20da-4cdc-b86d-bf736f91e878\windows-msvc-build --config Debug --parallel 4
```

Result: **passed** for all configured targets, including `zp`, ZPM, ZPBuild, ZBuild, runtime libraries, native backend, graphics, and test executables.

One earlier multi-target build attempt reported that `runtime/TextEncoding.hpp` could not be opened; an immediate compiler-only retry succeeded without source changes, and the final full build passed. The transient failure was not reproduced.

### CTest

Baseline command result: **58 passed, 2 failed, 1 not run out of 61**:

- `zbuild_integration` and `zbuild_templates`: dependency JSON contaminated by warnings.
- `web_runtime_utilities`: executable unavailable because its target failed to link.

After fixes:

```powershell
ctest --test-dir C:\Users\miros\.copilot\session-state\7268cead-20da-4cdc-b86d-bf736f91e878\windows-msvc-build -C Debug --output-on-failure
```

Result: **61/61 passed** in 620.34 seconds. This suite includes compiler/IR, interpreter, native executable and object linking, module and standard-library integration, ZPM/ZBuild, runtime, installer, and graphics tests.

Repeated verification command:

```powershell
ctest --test-dir C:\Users\miros\.copilot\session-state\7268cead-20da-4cdc-b86d-bf736f91e878\windows-msvc-build -C Debug --output-on-failure --repeat until-fail:2
```

Result: **61/61 passed twice (122/122 executions)** in 1153.83 seconds; process exit code 0. No new reproducible failures appeared on the repeated run.

The focused regression selection (`zbuild_unit`, `zbuild_integration`, `zbuild_templates`, `web_runtime_utilities`, `installer_platform_api`, and `zgraphics_core`) passed **6/6**. The installer test additionally passed after the failed-move regression was added, covering both interpreter and native execution.

### Other suites

- VS Code extension: `npm test` — **41/41 passed** after correcting the diagnostic predicate. The unsaved-text analysis test also verifies no project snapshots are created.
- Website tests: **33/33 passed**.
- JavaScript syntax checks: passed.
- Unstaged `git diff --check`: passed.
- `git diff --cached --check` reports a pre-existing staged extra blank line at EOF in `docs/NATIVE_BACKEND_ARCHITECTURE.md:205`. That unrelated file and the existing index state were left untouched.

The native/interpreter parity and native-linking CTest cases passed. The Windows graphics core test ran against the native window implementation.

### Subsystem coverage

- Front end: generic-language, parser syntax/semantics, module resolution, diagnostic-location, and stress-fixture tests; imported-module errors were manually checked against their source location.
- IR and native backend: IR verification/optimization, unsupported-IR handling, ABI metadata, native executable generation, object linking, and runtime object-linking tests.
- Interpreter/runtime/standard library: arrays, error handling, Unicode, JSON, SQLite, HTTP/web, archives/data formats, input, audio, physics, and standard-library integration tests.
- Project tools: ZPM local-package integration, ZBuild build/cache/template/backend integration, and ZPBuild version/build coverage.
- Windows integration: installer API/workflow tests, native graphics rendering, client sizing, close events, process arguments, and extension document checks.

## Warnings and remaining issues

The baseline MSVC build log contains 16 warning instances, all outside the changes in this campaign: shadowed names in `compiler/semantic/Analyzer.cpp` (C4456), an unused parameter in `compiler/ir/IRBuilder.cpp` (C4100), and signedness warnings in `runtime/Archive.cpp` (C4018, reported by two targets). They were not changed because they are unrelated and pre-existing.

The ZPM Unicode-argument concern was not reproduced on this machine: its active ANSI code page is UTF-8, and Unicode path probes succeeded. Behavior on Windows systems using a non-UTF-8 ANSI code page remains unverified.

An alternate MinGW build attempt failed at link time because its configured startup did not match the Windows `wmain` entry point; Windows build verification therefore used MSVC.

This campaign used the available test suites and targeted Windows reproductions; it did not exhaustively fuzz every parser/runtime API, test alternate Windows code pages, or validate physical audio devices, external network services, and every graphics-driver configuration. Passing tests do not establish that Z+ is bug-free.

## Regression test changes

Four regression scenarios were added or extended across three test files: empty process-argument preservation, graphics client sizing, programmatic close-event delivery, and failed-move destination preservation. The extension diagnostic assertion was corrected separately and is not counted as a new regression scenario.

- Added a self-spawn argument-preservation case to `tests/zbuild/unit_tests.cpp`.
- Extended `tests/graphics/core_tests.cpp` with client-size and close-event checks.
- Extended `tests/installer/platform_api.zp` with failed-move destination-preservation coverage, exercised by interpreter and native integration runs.
- Corrected the imported-module diagnostic selection in `ZPlus_VS_code_extension/test/extension.test.js`.

## Files changed for this campaign

- `zpbuild/Process.hpp`, `zpbuild/Process.cpp`, `zpbuild/Dependencies.cpp`: separate stderr from JSON dependency output and preserve empty Windows arguments.
- `tests/zbuild/unit_tests.cpp`: process-argument regression.
- `ZPGraphics/Platform/WindowsWindow.cpp`, `tests/graphics/core_tests.cpp`: client sizing and close-event fixes and tests. Existing unrelated edits in these files were preserved.
- `runtime/installer/Platform.cpp`, `tests/installer/platform_api.zp`: non-destructive failed moves and regression coverage.
- `CMakeLists.txt`: link `TextEncoding.cpp` into the web-runtime test target. Existing unrelated CMake edits were preserved.
- `ZPlus_VS_code_extension/test/extension.test.js`: select the semantic error diagnostic.
- `docs/WINDOWS_STABILIZATION_REPORT.md`: this report.
