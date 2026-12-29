# Verified examples

These are complete source files, not pseudocode. They target Z+
`1.4.1-lowlevel-beta`. The sources live beside this index in `examples/`.
Verification in this checkout used the freshly rebuilt
`build\Debug\zp.exe` on Windows x64. `check + run + native build + native
execution` were performed for interpreter/native-compatible examples unless
the table says otherwise. Examples that write files remove their test output.

| Topic | Source | Verification/notes |
|---|---|---|
| Hello World | [hello.zp](examples/hello.zp) | Interpreter and Windows x64 native |
| Calculator | [calculator.zp](examples/calculator.zp) | Interpreter and Windows x64 native |
| Command-line program | [cli_application.zp](examples/cli_application.zp) | Interpreter with `Ada` arg; native build |
| Random numbers | [random.zp](examples/random.zp) | Interpreter and native integer/array APIs |
| File read/write | [file_io.zp](examples/file_io.zp) | Interpreter and native; uses a temporary local file |
| Strings and collections | [strings_collections.zp](examples/strings_collections.zp) | Interpreter and native |
| Generic function | [generics.zp](examples/generics.zp) | Interpreter and native |
| Structs, enums, classes | [data_types.zp](examples/data_types.zp) | Interpreter and native |
| Closure | [closure.zp](examples/closure.zp) | Interpreter and Windows x64 native root-scope closure |
| Pointer | [pointers.zp](examples/pointers.zp) | Interpreter and native scalar slot/address example |
| Managed memory | [managed_memory.zp](examples/managed_memory.zp) | Interpreter and native |
| Atomic operation | [atomics.zp](examples/atomics.zp) | `check`, Windows x64 native build and run; interpreter atomics unsupported |
| Software framebuffer | [software_framebuffer.zp](examples/software_framebuffer.zp) | Interpreter and Windows x64 native; headless API, no window needed |
| ZPG window | [graphics_window.zp](examples/graphics_window.zp) | `check` and Windows native build; interactive window not launched during verification |
| ZPM package and consumer | [zpm-package/](examples/zpm-package/) and [zpm-consumer/](examples/zpm-consumer/) | `zpm pack`, `zpm install`, and consumer `zpbuild build/run` |
| ZPBuild project | [zpbuild-project/](examples/zpbuild-project/) | `zpbuild build` and `zpbuild run` |
| Freestanding function | [freestanding.zp](examples/freestanding.zp) | `check` and x86_64-freestanding ELF object generation; object not executed |

The low-level C++ framebuffer and the Z+ `framebuffer*` wrapper are separate
APIs. This example exercises the Z+ wrapper; `zgraphics_core` also covers
the underlying C++ drawing surface.

The `examples/` folder's `zpm-package`, `zpm-consumer`, and `zpbuild-project`
layouts are intended to be used from their own directories. The consumer
declares a local package path; run `zpm install` from `zpm-consumer` before
checking or running its `src/main.zp`, then use `zpbuild build` and
`zpbuild run`. Consult [zpm.md](zpm.md) and
[zpbuild.md](zpbuild.md) before changing the manifests.
