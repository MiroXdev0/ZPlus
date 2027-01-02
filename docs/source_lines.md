# Z+ repository source line count

This report covers source files found recursively in the working tree. It includes source files in compiler, runtime, standard library, tools, website, editor extension, installers, examples, tests, and benchmark programs.

## Totals

- Source files: **769**
- Total physical source lines: **111,051**
- Code lines: **100,208**
- Comment-only lines: **83**
- Blank lines: **10,760**

## Breakdown by language

| Language | Files | Total lines | Code lines | Comment lines | Blank lines |
|---|---:|---:|---:|---:|---:|
| Assembly | 2 | 125 | 117 | 0 | 8 |
| C | 2 | 76 | 65 | 0 | 11 |
| C# | 9 | 2,951 | 2,745 | 0 | 206 |
| C++ | 170 | 78,738 | 70,446 | 59 | 8,233 |
| CMake | 46 | 8,681 | 8,199 | 1 | 481 |
| CSS | 2 | 244 | 240 | 0 | 4 |
| HTML | 9 | 252 | 239 | 0 | 13 |
| Inno Setup | 1 | 360 | 333 | 0 | 27 |
| JavaScript | 18 | 5,234 | 4,909 | 3 | 322 |
| Linker script | 2 | 22 | 21 | 0 | 1 |
| PowerShell | 8 | 1,680 | 1,567 | 0 | 113 |
| Python | 11 | 988 | 902 | 3 | 83 |
| Windows resource template | 2 | 32 | 31 | 0 | 1 |
| Z+ | 487 | 11,668 | 10,394 | 17 | 1,257 |
| **Grand total** | **769** | **111,051** | **100,208** | **83** | **10,760** |

## Counting rules

- Counted source extensions: C/C++, Z+ (`.zp`, `.zh`), Python, JavaScript, TypeScript, C#, CMake, PowerShell, Assembly, linker scripts, HTML, CSS, and Inno Setup. The two `.rc.in` files are counted as Windows resource templates.
- Documentation and data/configuration files (including Markdown, JSON, YAML, and TOML) are excluded. Binary files are excluded by extension and are not treated as source.
- Excluded generated/output and dependency locations include `.git`, build trees, root `bin/` and `release/`, installer build outputs, `benchmarks/results/`, `$tempReleaseBin/`, `tests/my_own_tests/`, `iso_root/`, `node_modules/`, vendored directories, and the Limine third-party source tree.
- Lines are classified as blank when whitespace-only; comment when they contain comments only; otherwise code. Inline comments on code lines remain classified as code so the categories add to the physical line total.
