# Common mistakes and recovery

- **Using `start:` or bare `end`:** new code uses `start { ... } stop` and
  explicit matching terminators such as `} end fn`, `} end if`, and
  `} end while`. `start:` is invalid. Do not mix legacy and brace syntax in
  one block.
- **Confusing `int` and `number`:** `int` is signed 64-bit; `number` is
  binary64. Untyped number literals infer as `number`. Use explicit,
  range-checked conversions when types differ.
- **Assuming the return type is inferred:** omitted function return
  annotations mean `void`. Write the return type for value-returning
  functions.
- **Treating a bare `let x` as later inferred:** without a type and
  initializer, it is `unknown`; it will not infer from later use.
- **Using declarations at file scope:** executable statements and local type
  declarations belong in the top-level entry block. `use` imports stay at
  file scope. A `.zh` module contains declarations at file scope or in one
  declaration-only `start` block.
- **Using unsupported OOP:** no inheritance or explicit class constructors.
  Class construction initializes declared fields; use methods for behavior.
- **Assuming language features work identically in all backends:** `zp check`
  only checks through IR generation. Arrays/aggregates/closures and runtime
  modules have backend-specific coverage. `zp build` reports unsupported
  operations rather than interpreting them.
- **Assuming pointers are managed references:** `T*` is an unsafe raw pointer.
  The interpreter points into runtime value slots, not a byte-addressed
  emulator. Managed arrays/strings/records use tracing GC and are not freed
  with raw pointer operations.
- **Calling atomics in interpreter code:** the `u64` atomic intrinsics are
  native x86-64 operations and are not available in the interpreter.
- **Claiming interrupt support from `cli`/`sti`:** those are privileged flag
  instructions in freestanding code. No Z+ interrupt-handler ABI or
  compiler-generated interrupt stubs exist.
- **Confusing output helpers:** `say(x)` writes one value and a newline;
  `printz(a, b)` concatenates string arguments without a newline. `printm`
  is deprecated.
- **Calling a guessed standard-library API:** check the exact canonical
  module, signature, argument types, result type, and platform/backend
  support. Imports alone do not prove a function is usable.
- **Using `zp install`:** packages are managed by `zpm install`; ZPBuild uses
  `zpbuild`, and `zp` is the compiler.
- **Assuming ZPG has GUI widgets or callbacks:** it exposes numeric window
  handles and module functions. `zp.graphics` framebuffer handles are
  separate; the C++ framebuffer object is not the Z+ handle.
- **Running an interactive window as a headless test:** validate source with
  `zp check`; build native output when needed. Run it only with a real
  graphical display. A framebuffer can be checked without a window.
- **Calling code verified based only on type checking:** report exact tested
  commands and modes. A successful `zp check` is not interpreter/native
  runtime validation. For native claims, build and run the generated
  executable.
