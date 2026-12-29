# Z+ Project Status

This status page replaces an outdated implementation plan whose version and feature descriptions no longer matched the current checkout. It is not a dated feature schedule; no future feature or release date is promised.

## Current toolchain

- Compiler: C++20 implementation with lexer, parser, semantic analysis, typed IR, interpreter, and native x86-64 backend.
- Entry syntax documented for complete programs: top-level `fn main(): void { ... }`; blocks close naturally with braces.
- Compiler version: `1.4.1-lowlevel-beta`.
- ZPBuild and ZPM versions: `1.0.0` each, independently versioned.
- Project utilities: standard library, ZPBuild, ZPM, ZGraphics, and the VS Code extension are separate components with their own backend and platform limits.

## Verification status

Windows x86-64 interpreter and native PE execution are exercised in this checkout. Linux x86-64 ELF compiler paths and tests exist, but this Windows session does not verify Linux execution. macOS is unsupported. `x86_64-freestanding` is experimental and object/link testing does not prove a bootable system.

`zp check` confirms compiler analysis through IR generation. `zp run` exercises the interpreter. `zp build` exercises native lowering and linking and fails explicitly for unsupported IR. Claims about a target should be based on execution or object inspection on that target.

## Release status

Precompiled compiler releases are temporarily paused. Existing downloads remain available in the release repository. To use the latest source, clone the compiler repository and build with the commands in the root [README](../README.md). No date is set for future precompiled releases.

## Current references

- [Syntax reference](./syntax.md) — implemented source forms and type rules.
- [Backend guide](./BACKEND.md) — interpreter/native/runtime boundaries.
- [Freestanding guide](./FREESTANDING.md) — experimental target and limitations.
- [ZPBuild](./ZBUILD.md), [ZPM](./ZPM.md), and [ZWeb](./ZWEB.md) — independent project, package, and web tools.
- [Language and compiler overview](./LANGUAGE_AND_COMPILER_AUDIT.md) — pipeline and current status.
