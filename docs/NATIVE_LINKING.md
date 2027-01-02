# Z+ Native Linking

## Implemented

The `zp link` command links one or more existing object files and `-o
<output>`. For `x86_64-freestanding`, it uses an installed GNU `ld` or LLVM
`ld.lld`, links statically without the hosted Z+ runtime, and accepts a custom
entry point, linker script, library files/search paths, and individual linker
arguments.

Examples:

```text
zp link first.obj second.obj -o program.exe
zp link first.o second.o -o program --target linux-x86-64
zp link kernel.o startup.o --target x86_64-freestanding --entry _start \
  --linker gnu --linker-script kernel.ld --linker-arg --build-id=none \
  -o kernel.elf
```

`--linker` accepts `gnu`, `lld`, or a linker executable path. On Windows,
freestanding linking searches `PATH` for LLVM `ld.lld` by default and does not
rely on a fixed installation directory. GNU `ld` can be explicitly selected
if it supports ELF64. Missing objects, libraries, library directories, and
linker scripts are diagnosed before launch. The linker process exit status
and diagnostics are returned by `zp`.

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
The freestanding CTest compiles multiple Z+ objects and, when Clang is
available, C and startup assembly objects; it links through `zp link` with a
custom script and entry symbol, inspects ELF metadata and undefined symbols,
and executes the ELF on Linux. An optional Windows QEMU test boots a
kernel-style ELF using the repository's Limine assets without modifying the
checked-in ISO. Windows does not execute ELF natively.

Windows Z+ COFF objects emit `.zpabi` metadata for struct layouts and function
signatures. Before linking, `zp link` checks available metadata for conflicting
struct layouts, duplicate exports, imported/exported signature mismatches, and
calling-convention mismatches. Ordinary C objects without `.zpabi` remain
accepted; their declarations must match the actual C ABI. Z+ declarations can
use `as "external_symbol"` to name a foreign struct or function symbol.

Windows x64 supports the tested subset of aggregate-by-value C ABI parameters
and returns, including packed/aligned structs, fixed-array fields, nested
aggregates, mixed arguments, and callbacks. Executable CTest fixtures compile
the C side independently with MSVC. C varargs and general C header parsing
remain unsupported. Cross-object named global data is not supported by the
current language/native IR path.
