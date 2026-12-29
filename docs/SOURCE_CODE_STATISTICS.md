# Z+ Source Code Statistics

Measured: **2026-12-03**

Repository root: `C:\Users\miros\OneDrive\Desktop\Projects\Z+ compiler`

HEAD commit: `ff069876449f1b7f4be7b76f19b7810665fd42c9`

Worktree snapshot includes uncommitted and untracked files present at measurement time.

## A. Overall statistics

| Metric | Count |
|---|---|
| Total source files | 636 |
| Total code lines | 90,970 |
| Total comment-only lines | 1,252 |
| Total blank lines | 10,342 |
| Total physical lines | 102,564 |
| Inline-comment lines detected | 267 across 606/636 files |

Code lines include lines containing both code and an inline comment. Comment-only lines are reported separately; inline-comment lines are supplementary and non-additive.

## B. Language and extension breakdown

### By language

| Language / format | Extensions | Files | Code | Comments | Inline comments* | Blank | Physical | % code |
|---|---|---|---|---|---|---|---|---|
| C/C++ | .cpp, .hpp | 168 | 60,085 | 39 | 227 (168/168 classified) | 7,789 | 67,913 | 66.05% |
| Z+ | .zh, .zp | 355 | 9,540 | 14 | 20 (355/355 classified) | 1,116 | 10,670 | 10.49% |
| JavaScript | .js, .mjs | 29 | 8,278 | 1,192 | 0 (10/29 classified) | 584 | 10,054 | 9.10% |
| CMake | .cmake, CMakeLists.txt | 42 | 6,343 | 1 | 0 (42/42 classified) | 411 | 6,755 | 6.97% |
| C# | .cs | 9 | 2,745 | 0 | 0 (1/9 classified) | 206 | 2,951 | 3.02% |
| PowerShell | .ps1 | 5 | 1,336 | 0 | 0 (4/5 classified) | 76 | 1,412 | 1.47% |
| CSS | .css | 2 | 944 | 1 | 0 (2/2 classified) | 24 | 969 | 1.04% |
| Python | .py | 11 | 900 | 5 | 20 (11/11 classified) | 83 | 988 | 0.99% |
| Inno Setup | .iss | 1 | 333 | 0 | 0 (1/1 classified) | 27 | 360 | 0.37% |
| HTML | .html | 9 | 305 | 0 | 0 (7/9 classified) | 8 | 313 | 0.34% |
| SQL | .sql | 2 | 124 | 0 | 0 (2/2 classified) | 16 | 140 | 0.14% |
| Windows resource template | .rc.in | 2 | 31 | 0 | 0 (2/2 classified) | 1 | 32 | 0.03% |
| TypeScript | .ts | 1 | 6 | 0 | 0 (1/1 classified) | 1 | 7 | 0.01% |

### By extension

| Extension | Files | Code | Comments | Blank | Physical | % code |
|---|---|---|---|---|---|---|
| .cpp | 103 | 55,089 | 23 | 6,331 | 61,443 | 60.56% |
| .js | 20 | 6,562 | 1,192 | 467 | 8,221 | 7.21% |
| .zp | 294 | 6,360 | 6 | 669 | 7,035 | 6.99% |
| .cmake | 41 | 5,202 | 0 | 376 | 5,578 | 5.72% |
| .hpp | 65 | 4,996 | 16 | 1,458 | 6,470 | 5.49% |
| .zh | 61 | 3,180 | 8 | 447 | 3,635 | 3.50% |
| .cs | 9 | 2,745 | 0 | 206 | 2,951 | 3.02% |
| .mjs | 9 | 1,716 | 0 | 117 | 1,833 | 1.89% |
| .ps1 | 5 | 1,336 | 0 | 76 | 1,412 | 1.47% |
| CMakeLists.txt | 1 | 1,141 | 1 | 35 | 1,177 | 1.25% |
| .css | 2 | 944 | 1 | 24 | 969 | 1.04% |
| .py | 11 | 900 | 5 | 83 | 988 | 0.99% |
| .iss | 1 | 333 | 0 | 27 | 360 | 0.37% |
| .html | 9 | 305 | 0 | 8 | 313 | 0.34% |
| .sql | 2 | 124 | 0 | 16 | 140 | 0.14% |
| .rc.in | 2 | 31 | 0 | 1 | 32 | 0.03% |
| .ts | 1 | 6 | 0 | 1 | 7 | 0.01% |

*Inline comment counts use Python tokenization or language-specific lexical scanning. `n/a` is used where interpolation, embedded languages, or other syntax makes reliable separation impractical; figures are not included in code/comment totals.

## C. Major directory breakdown

| Directory group | Files | Code | Comments | Blank | Physical |
|---|---|---|---|---|---|
| Compiler | 60 | 27,101 | 31 | 4,881 | 32,013 |
| Runtime | 56 | 18,567 | 5 | 1,927 | 20,499 |
| Standard library | 30 | 1,855 | 8 | 348 | 2,211 |
| Graphics | 8 | 1,662 | 3 | 172 | 1,837 |
| Tests | 292 | 14,221 | 4 | 1,158 | 15,383 |
| Build tools | 54 | 11,049 | 1 | 639 | 11,689 |
| Website | 23 | 6,119 | 3 | 318 | 6,440 |
| Benchmarks | 29 | 1,381 | 6 | 146 | 1,533 |
| Installer | 28 | 5,382 | 0 | 372 | 5,754 |
| VS Code extension | 9 | 1,827 | 1,190 | 210 | 3,227 |
| Examples and sample programs | 47 | 1,806 | 1 | 171 | 1,978 |

Directory groups are mutually exclusive. Build tools combines root `CMakeLists.txt`, `cmake/`, `scripts/`, `tools/`, `zpbuild/`, `zpm/`, and Windows resource templates. Examples and sample programs combines `examples/` and `test_program/`.

## D. 20 largest source files

| Rank | Path | Code lines | Physical lines |
|---|---|---|---|
| 1 | compiler/semantic/Analyzer.cpp | 4,369 | 5,034 |
| 2 | runtime/Runtime.cpp | 4,304 | 4,948 |
| 3 | compiler/backend/native/X64CodeGenerator.cpp | 4,078 | 4,249 |
| 4 | compiler/parser/Parser.cpp | 3,621 | 4,680 |
| 5 | compiler/ir/IRBuilder.cpp | 3,461 | 4,070 |
| 6 | runtime/graphics/NativeApi.cpp | 2,992 | 3,333 |
| 7 | zpbuild/Build.cpp | 1,798 | 1,856 |
| 8 | runtime/Http.cpp | 1,645 | 1,727 |
| 9 | zpbuild/Packages.cpp | 1,613 | 1,686 |
| 10 | website/app.js | 1,427 | 1,510 |
| 11 | runtime/StandardLibrary.cpp | 1,264 | 1,371 |
| 12 | ZPlus_VS_code_extension/test/extension.test.js | 1,256 | 1,341 |
| 13 | compiler/lexer/Lexer.cpp | 1,215 | 1,527 |
| 14 | website/lib/registry.js | 1,206 | 1,256 |
| 15 | CMakeLists.txt | 1,141 | 1,177 |
| 16 | compiler/parser/AST.hpp | 1,060 | 1,464 |
| 17 | tests/native/abi_metadata.cpp | 1,032 | 1,093 |
| 18 | installer/windows-C#/InstallerForm.cs | 984 | 1,034 |
| 19 | website/content.js | 931 | 948 |
| 20 | runtime/Web.cpp | 881 | 931 |

## E. Exclusions

The worktree contained **30,350 physical files** during the scan. Excluded source-like files are reported separately; binaries and non-source assets have no source-line totals. The main totals include **636** first-party source files. There were **19,851** remaining non-source-format files (documentation, configuration, data, assets, binaries, and metadata), not treated as source code.

| Exclusion reason | All files in area | Source-like files | Code | Comments | Blank | Physical source lines |
|---|---|---|---|---|---|---|
| Local build trees | 14,716 | 3,433 | 1,145,512 | 174,324 | 230,653 | 1,550,489 |
| Dependency caches (node_modules) | 7,082 | 6,119 | 530,200 | 123,164 | 37,851 | 691,215 |
| Vendored third-party source | 1 | 1 | 4 | 3 | 0 | 7 |
| Packaged distributions | 184 | 88 | 3,272 | 3 | 601 | 3,876 |
| Generated benchmark results | 456 | 214 | 2,720 | 0 | 600 | 3,320 |
| Installer build outputs | 588 | 6 | 48 | 22 | 8 | 78 |
| Other generated/cache directories | 0 | 0 | 0 | 0 | 0 | 0 |
| Generated/minified files | 0 | 0 | 0 | 0 | 0 | 0 |
| Git metadata | 6,544 | 0 | 0 | 0 | 0 | 0 |

**Total excluded source-like files:** 9,861; **physical source lines:** 2,248,985 (code 1,681,756, comments 297,516, blank 269,713).
Binary files carrying a source-like suffix (excluded after NUL-byte detection): **2**; no source-line totals assigned.

Exclusion details:
- Git metadata: `.git/`.
- Local build trees: root CMake build directories, including generated code and fetched build dependencies.
- Dependency caches and vendored third party: `node_modules/` and `vendor/`.
- Packaged distributions: root `bin/` and `release/`, which contain release binaries and copied standard-library/template sources.
- Generated benchmark results: `benchmarks/results/`; this includes saved program snapshots, reports, and measurements. Canonical benchmark programs outside that folder are included.
- Installer build outputs: installer `bin/`, `obj/`, `build/`, and `dist/` folders.
- Other generated/cache directories include CMake artifacts, test results, local package caches, and named minified assets.
- Markdown documentation, JSON/TOML/YAML/XML configuration/data, images/audio, compiled binaries, and other non-code formats are not counted as source code.

## F. Methodology

- The inventory covers the current worktree recursively, including untracked files; deleted files are absent and not counted. `HEAD` is recorded above as the repository revision context, not as a claim that the worktree is clean.
- Included formats found: C/C++ (`.cpp`, `.hpp`), Z+ (`.zp`, `.zh`), Python (`.py`), JavaScript (`.js`, `.mjs`), TypeScript (`.ts`), C# (`.cs`), CMake (`CMakeLists.txt`, `.cmake`), PowerShell (`.ps1`), HTML (`.html`), CSS (`.css`), SQL (`.sql`), Inno Setup (`.iss`), and Windows resource templates (`.rc.in`). No Rust, assembly, or shell source files were found in included first-party areas.
- `cloc` 2.10 provided language-aware code/comment/blank counts with duplicate checking disabled so identical source snapshots at distinct paths are each counted. `.zp` and `.zh` were forced through the C++ comment lexer because Z+ uses `//` and `/* ... */` comments. Windows resource templates were counted with the same C-like comment rules.
- The one Inno Setup script was counted with a dedicated scanner: a leading `;` starts a comment, quoted strings are code, and `//` comments are recognized outside strings.
- Physical lines are `code + comment-only + blank` per file. CR, LF, and CRLF are treated as line boundaries; Unicode separators embedded in text/data are not. Counts were cross-checked against physical line endings for every included file and each excluded source group. Empty source files are included with zero lines; binary files with source-like extensions and generated compiler outputs are handled separately.
- Inline comment lines are supplementary and non-additive. Python uses Python's tokenizer; supported formats use lexical comment/string scanning. Counts are `n/a` when an embedded/interpolated construct prevents a reliable classification.
- Percentages use code lines as the denominator. Extension, language, and mutually exclusive directory totals each reconcile exactly with the overall totals.
- The generated report and CSV are not part of the measured source inventory.
