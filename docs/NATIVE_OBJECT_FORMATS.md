# Z+ Native Object Formats

## COFF AMD64

The object writer emits AMD64 COFF sections, symbols, undefined external
symbols, and relocations. Windows `dumpbin` inspection and MSVC `link.exe`
have been used to verify and execute linked objects.

## ELF64

The object writer emits ELF64 `ET_REL` sections, section/string tables,
symbols, and `.rela.*` records. The symbol table places local entries before
global/weak entries and sets `sh_info` accordingly. Linux `readelf`, `objdump`,
link, and execution tests are configured but have not run in this Windows
session.

## Verified implementation

- Format-neutral section/alignment/symbol/relocation model
- COFF and ELF headers, text/data sections, and CLI `--emit-obj`
- COFF undefined symbols and AMD64 `REL32`/`ADDR64` relocations
- ELF `R_X86_64_PLT32`, `R_X86_64_PC32`, and `R_X86_64_64` mappings
- PC-relative and absolute relocation addend, symbol-index, and type tests
- Emitted function symbol offsets/sizes
- Stable exported function-name normalization across module-qualified declarations
- COFF addends in relocation fields and ELF addends in RELA records
- Windows multi-object function and runtime-dependent link/run CTests
- Linux object/`readelf`/`objdump`/`ld`/execution CTest configuration

## Verified on Windows

- Multi-object function references, including nonzero function offsets
- Runtime calls through actual Windows graphics-runtime imports
- Direct executable generation remains separately covered by native integration tests

## Not verified or unsupported

- Linux linking and execution (CI configured; no Linux runtime in this session)
- Cross-object source-level named global data
- Duplicate/missing symbol behavior across platform linkers
- COFF/ELF relocation types beyond those listed above
