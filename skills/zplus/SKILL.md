---
name: zplus
description: Write, understand, debug, and build Z+ applications using the implemented Z+ 1.4.1-lowlevel-beta language, standard library, ZPG, ZPM, and ZPBuild APIs.
---

# Z+ programming

Use this skill when creating or debugging `.zp` programs, `.zh` modules,
standard-library calls, graphics applications, packages, or ZPBuild projects.
It targets **Z+ compiler 1.4.1-lowlevel-beta**. ZPM and ZPBuild have separate
component versions.

## Workflow

1. Read [language.md](references/language.md) and [types.md](references/types.md)
   before generating source. Consult the focused references before using an
   API, command, target, or low-level feature.
2. Use modern brace syntax and the exact names/signatures documented here.
   Never assume another language's syntax or invent Z+ APIs.
3. Save executable source as `.zp`; reusable modules use `.zh`. Use `use` and
   `pub` for module imports/exports.
4. Verify with `zp check FILE.zp`; run interpreter programs with
   `zp run FILE.zp`; use `zp build FILE.zp -o OUTPUT` for native compilation.
   A successful check is not proof of runtime or native support.
5. Report which commands/backends were actually tested and identify
   unsupported behavior instead of claiming unverified success.

## References

- [Language and program structure](references/language.md)
- [Types, conversions, and memory](references/types.md)
- [Standard library](references/stdlib.md)
- [ZPG graphics](references/zpg.md)
- [ZPM packages](references/zpm.md)
- [ZPBuild projects](references/zpbuild.md)
- [Pointers, atomics, interrupts](references/lowlevel.md)
- [Freestanding programs](references/freestanding.md)
- [Compiler CLI and diagnostics](references/cli.md)
- [Runnable examples and verification](references/examples.md)
- [Common mistakes](references/common-mistakes.md)

## Required AI behavior

- Never invent Z+ syntax or standard-library functions. Never assume C++,
  Rust, Python, or JavaScript syntax is valid Z+.
- Check the language/API references and exact signatures before generating
  calls. Use modern syntax and every required block terminator.
- Keep `int` (signed 64-bit) distinct from `number` (binary64).
- Distinguish `say` (one value plus newline) from `printz` (string arguments
  concatenated without newline).
- Use `zpm install` for dependency installation; do not invent `zp install`.
- Verify with `zp check`; use `zp run` when interpreter execution is
  appropriate and `zp build` for native compilation. Execute a native output
  when claiming its runtime behavior.
- State platform/backend limitations and what was not verified. Never claim
  code works without verification.

The canonical signatures and support details live in these references. When
they do not cover a call, inspect the repository's standard-library guide and
the corresponding `.zh` wrapper before using it.

Keep the corresponding skill reference in sync whenever the implemented
language, standard library, ZPG, ZPM, or ZPBuild behavior changes.
