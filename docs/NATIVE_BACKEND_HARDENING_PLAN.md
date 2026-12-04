# Z+ Native Backend Hardening Plan

## Scope

This plan covers verified hardening of the native object and executable
pipelines. It does not authorize a compiler rewrite or unrelated language
changes.

## Confirmed baseline

- Windows AMD64 COFF objects contain sections, local/global/undefined symbols,
  and AMD64 `REL32`/`ADDR64` relocation records.
- `dumpbin`, MSVC `link.exe`, and actual linked-program execution verified a
  two-object program referencing two functions, including a nonzero function
  section offset.
- A separately linked COFF executable called the real Z+ graphics runtime
  (`zpg_numberText` and `zpg_stringData`) and printed two numeric values.
- A runtime-free entry-only object exits successfully when linked through
  `__zplus_entry`.
- Direct PE native executable integration tests still pass.
- ELF serialization unit tests inspect ELF64 sections, local/global symbol
  ordering, PC-relative and absolute relocation types, symbol indices, and
  addends.
- Linux linking/execution is not verified: WSL is not installed. The existing
  GitHub Actions matrix includes Ubuntu and runs the Linux object test, but its
  result is not available in this worktree.

## Confirmed implementation gaps

1. Cross-object named global data is unsupported; native lowering rejects
   module-level global instructions and the object model only exports its
   internal data-section symbol.
2. Duplicate/missing-symbol and multi-object data-link behavior is not covered
   by end-to-end linker tests.
3. Linux object linking/execution and System V ABI execution remain unverified
   in this Windows environment.
4. ABI stress coverage for stack arguments, nested calls, and all nonvolatile
   registers is incomplete. Windows XMM named allocation remains conservatively
   disabled.
5. Interpreter/native parity is covered only by existing tests for selected
   shared features; the full requested feature matrix has not been run.
6. Machine allocation/frame APIs do not yet control all emitted physical
   registers and frame decisions.

## Confirmed defects corrected

- Object-mode imports used `call [rel32-to-function-symbol]`. The instruction
  expects an address slot, but the COFF relocation named the function entry;
  startup therefore dereferenced executable bytes as a pointer. Object mode
  now emits direct `call rel32` relocations, while direct PE generation retains
  its import-address-table calls.
- Object-mode startup had a separate minimal stub that skipped the regular
  exception/root setup and shutdown path. It now uses the shared entry
  generation path.
- COFF section-relative data relocation addends were not written into the
  relocation field, so string/data addresses pointed at the start of `.data`.
  Relocation addends are now represented consistently and serialized for
  COFF and ELF.
- Generated function symbols used section value zero regardless of emitted
  function position. Object symbols now carry each function's actual offset
  and size.
- ELF local symbols are now placed before global/weak symbols, with `sh_info`
  and relocation symbol indices adjusted accordingly.

## Test status

- Windows-tested: entry-only COFF execution; two-object calls to two functions;
  runtime-dependent object execution using the graphics runtime import
  library; COFF relocation/symbol inspection; direct executable integration;
  COFF/ELF metadata unit tests.
- Linux test code covers object generation, `readelf`, `objdump`, `ld`, and
  execution. It was not executed in this session and remains unverified until
  the Ubuntu CI job runs.
- The full project build was attempted but stopped on unrelated existing
  failures: unresolved `zplus::encoding::percentEncode/percentDecode` symbols
  in `zp_web_runtime_tests` and missing ZBuild template-copy inputs. The
  complete 61-test CTest suite was therefore not run. The selected
  compiler/native subset passed.
