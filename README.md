# Z+

Z+ is a statically typed programming language and toolchain implemented in C++20. The compiler shares typed intermediate representation between interpretation and native x86-64 compilation and provides source-aware diagnostics.

## Language and tools

Z+ supports typed variables, functions, control flow, arrays, structs, classes, enums, nullable types, and constrained generics. `int` is signed 64-bit; `number` is IEEE-754 binary64.

The Windows x64 native backend is actively developed and increasingly
capable. Its tested coverage includes typed IR verification and optimization,
unsafe typed-pointer operations, native-layout aggregate copying and by-value
calls, precise liveness-based GC roots, C callbacks and aggregate interop, and
cross-object ABI metadata. Native support is not yet complete and does not
imply full interpreter parity. The latest recorded Windows Debug run passed
**68/68 CTests**; see the [backend guide](./docs/BACKEND.md) for verified
coverage and limitations.

The compiler is `zp`. [ZPBuild](./docs/ZBUILD.md) (`zpbuild`) builds configured projects and runs their tests; [ZPM](./docs/ZPM.md) (`zpm`) manages packages and dependencies. `zbuild` is a compatibility executable for ZPBuild.

This checkout reports compiler version **1.4.2**; ZPBuild and ZPM each report **1.0.0**. Z+ is under active development. Windows x86-64 is the primary tested host for interpreter and native PE execution. Linux x86-64 build and ELF paths are present, but this checkout has not been verified on Linux. macOS is unsupported, and `x86_64-freestanding` is experimental.

## Install or build

**Precompiled releases are temporarily paused.** To use the latest Z+ version, clone the repository and build the compiler from source. Existing precompiled downloads remain available from the [release repository](https://github.com/MiroXdev0/ZPluse-release/releases); no date is set for new releases.

Prerequisites: Git, CMake 3.20 or newer, and a C++20 toolchain. Windows builds use Visual Studio with the C++ workload and Windows SDK. Linux builds require libcurl and X11 development files. Initial CMake configuration fetches pinned third-party sources and needs network access.

Windows PowerShell, from a parent directory:

```powershell
git clone https://github.com/MiroXdev0/ZPlus.git
cd ZPlus
cmake -S . -B build
cmake --build build --config Release --parallel 8
```

The compiler is `build\Release\zp.exe`; the Release build also copies distribution tools and runtime files into `bin\`. Run it from the checkout with:

```powershell
.\build\Release\zp.exe version
.\build\Release\zp.exe check hello.zp
.\build\Release\zp.exe run hello.zp
```

For Linux with Ninja, configure and build with:

```sh
git clone https://github.com/MiroXdev0/ZPlus.git
cd ZPlus
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DZPLUS_RELEASE_BIN_DIR="$PWD/build/release-bin"
cmake --build build --parallel
```

The compiler is `build/zp`. Use `./build/zp version`, `./build/zp check hello.zp`, or `./build/zp run hello.zp`. Linux commands are documented from the repository's build configuration; Linux execution was not verified in this Windows session. With another single-configuration CMake generator, omit `-G Ninja` and retain `-DCMAKE_BUILD_TYPE=Release`.

## Quick start

Save as `hello.zp`:

```zp
fn main(): void {
    say("Hello, Z+!")
}
```

Use the compiler:

```text
zp check hello.zp
zp run hello.zp
zp build hello.zp
```

`check` validates source and imports, `run` interprets the program, and `build` generates a native executable for the selected target.

## Syntax overview

Declare values with `let name: Type = value` or infer a type with `let name = value`. Declare functions with `fn name(arguments): ReturnType { ... }`. Conditions use `if condition { ... } else { ... }`; loops include `while condition { ... }`, C-style `for (...) { ... }`, and `for item in values { ... }`. Blocks close with `}`. Mutable numeric values support prefix and postfix `++` and `--`.

Import modules with `use "helpers.zh" as helpers` or `use zp.math as math`. The [syntax reference](./docs/syntax.md) documents supported forms and their limits.

## Documentation and contribution

- [Syntax reference](./docs/syntax.md), [module guide](./MODULES.md), and [standard library](./stdlib/README.md)
- [Examples](./examples/) and [test fixtures](./tests/)
- [Backend support](./docs/BACKEND.md), [native backend architecture](./docs/NATIVE_BACKEND_ARCHITECTURE.md), [native GC roots](./docs/NATIVE_GC_ROOTS.md), [freestanding target](./docs/FREESTANDING.md), [ZGraphics](./ZPGraphics/README.md), [audio](./docs/AUDIO.md), and [physics](./docs/PHYSICS.md)
- [VS Code extension](./ZPlus_VS_code_extension/README.md) (separate from the compiler)
- [Contributing guide](./CONTRIBUTING.md) and [security reporting](./SECURITY.md)

Report bugs and feature proposals in the [issue tracker](https://github.com/MiroXdev0/ZPlus/issues). Include a small reproducer, command, compiler version, operating system, backend, and expected and actual results.

## License

First-party Z+ materials are offered under Apache License 2.0. Third-party components may have separate terms; see [LICENSE](./LICENSE) and [NOTICE](./NOTICE).
