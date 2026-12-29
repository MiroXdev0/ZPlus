# Compiler CLI and diagnostics

Use the compiler matching the repository/toolchain under test. Core commands:

- `zp check file.zp`: lex, parse, analyze, lower IR. Does not execute.
- `zp run file.zp`: compile and interpret. Program args follow `--`.
- `zp build file.zp -o output.exe`: compile native for the current host;
  fails explicitly on unsupported IR and never falls back to interpretation.
- `zp dependencies entry.zp`: JSON source/import graph.
- `zp link ...`: link existing target objects.
- `zp version`, `zp help`.

For Windows shell paths use `\`; on Linux use `/`. A normal developer
sequence is `zp check app.zp`, then `zp run app.zp`, then `zp build app.zp
-o app.exe` when native output is required. Run the generated executable to
verify native behavior; successful compilation alone is not execution.

`zp check` does not verify standard-library runtime support or graphics
behavior. Backends have different feature coverage. Test interpreter with
`zp run`; test Windows x64 native with `zp build` and execute the output.
Windows x64 interpreter and native PE are exercised here. Linux interpreter
and ELF paths exist, but native runtime support is incomplete and Linux
execution is not certified by Windows results. macOS is not a supported
target in this checkout.
Freestanding has separate target flags in [freestanding.md](freestanding.md).

Compiler diagnostics retain file/line/column where available. Codes identify
stage: `E1000` lexer, `E1001` parser, `E2001` semantic, `E3001` module
loading, `E4001` IR, `E5001` native backend, `E6001` runtime, `E0001` CLI.
`--diagnostics=json` emits JSON diagnostics for integrations. Fix the earliest
reported stage first: parser/terminator, types/names, import resolution, IR,
backend limitation, then runtime.

For a compile error: check spelling and exact signature; verify types and
explicit conversions; verify the matching block terminator; check module
path/`pub`; then reduce to a small program and test with the relevant command.
Report exact command, compiler version, platform, backend, and diagnostic.
