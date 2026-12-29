# Z+ Native Linking

## Implemented

The `zp link` command is implemented. It accepts one or more existing object
paths and `-o <output>`.

Examples:

```text
zp link first.obj second.obj -o program.exe
zp link first.o second.o -o program --target linux-x86-64
```

The linker driver invokes `lld-link.exe` or `link.exe` on Windows and `ld` on
Linux. Missing linker or linker failure is reported through the compiler
diagnostic path.

## Verified status

The Windows COFF workflow has permanent CTests that:

- Compiles one Z+ source defining `phase4Answer` and `phase4Bonus`.
- Compiles a second Z+ source declaring both functions and calling them across
  object boundaries.
- Inspects both object symbol tables with MSVC `dumpbin`.
- Inspects the B object relocation table.
- Links both objects with `kernel32.lib` using MSVC `link.exe`.
- Executes the resulting executable and requires exit status zero.
- Separately links two Z+ objects: one calls the actual graphics runtime
  (`zpg_numberText` and `zpg_stringData`) from an exported function, and the
  other calls that function from its entry point. The test verifies repeated
  numeric output and string output.

The Linux CTest compiles two ELF objects, inspects headers/sections/symbols/
relocations with `readelf` and `objdump`, links with `ld`, and runs the result.
It has not been executed in this Windows session because WSL is unavailable.
The repository's Ubuntu CI matrix is configured to run it; Linux support must
remain unverified until that job succeeds.

The direct PE/ELF executable writers remain the supported executable path.
Cross-object named global data is not supported by the current language/native
IR path and has no end-to-end link test.
