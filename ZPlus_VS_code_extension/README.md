# Z+ for Visual Studio Code

Write and explore Z+ programs with language tools designed for the Z+ compiler.

Z+ is a statically typed programming language. This extension supports `.zp` program files and `.zh` modules with syntax coloring, editor assistance, and compiler diagnostics.

[Z+ website](https://z-plus-lang.vercel.app/) · [Z+ GitHub repository](https://github.com/MiroXdev0/ZPlus)

## Features

- **Syntax highlighting** for Z+ keywords, types, declarations, operators, strings, characters, and comments.
- **Semantic highlighting** for compiler-resolved functions, parameters, variables, aggregate names, and properties when supported by the installed compiler.
- **Autocomplete** for language keywords, built-ins, visible declarations, imports, and members whose receiver type can be resolved.
- **Hover and signature help** for recognized symbols and function calls.
- **Go to Definition, Find References, and Rename** using compiler-resolved symbol identities where available, with editor indexing as a fallback.
- **Document outline and workspace symbol search** for navigating declarations.
- **Compiler diagnostics** shown in VS Code’s Problems panel, with checks available while typing and on save.
- **Formatting, snippets, and bracket matching** for common Z+ editing workflows.
- **Run and build commands** that invoke the Z+ compiler for `.zp` entry files.

## Get started

1. Install the Z+ compiler using the instructions on the [official Z+ website](https://z-plus-lang.vercel.app/).
2. Make `zp` (or `zp.exe`) available on your `PATH`, or set the compiler executable in the extension’s settings.
3. Open a `.zp` or `.zh` file. The extension activates automatically.
4. Use **Z+: Check Current File** from the Command Palette, or let automatic checks report compiler diagnostics as you edit.

Run and build commands require a `.zp` entry file. `.zh` files are supported as modules and are not standalone run or build targets.

## Compiler integration

The compiler is the source of truth for parsing, semantic analysis, and diagnostics. With a compatible compiler, the extension uses compiler information for symbol-aware highlighting, completion, hover, and navigation. When compiler information is unavailable, some editor features fall back to source indexing and syntax-based support. Incomplete or invalid code may therefore have less semantic assistance until it checks successfully.

The extension does not provide a debugger, call hierarchy, or type hierarchy.

## More about Z+

- [Official Z+ website](https://z-plus-lang.vercel.app/)
- [Z+ compiler and repository](https://github.com/MiroXdev0/ZPlus)
- [Z+ documentation in the repository](https://github.com/MiroXdev0/ZPlus/tree/main/docs)
