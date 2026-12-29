# Feature coverage

Verified with `bin/zp.exe` version `1.4.1-lowlevel-beta` on Windows x86-64. The main entry and typed input example were checked and run in the interpreter, built for the Windows native backend, and executed. The closure example was checked and run in the interpreter; native execution failed as described below.

| Feature | Demonstrated by | Interpreter | Native backend |
|---|---|---|---|
| `fn main(): void`, imports, inferred and annotated variables, constants, strings, chars, booleans, `int`, `number`, numeric conversion and expressions | [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Generic functions, constrained generic function, generic struct | [analytics.zh](analytics.zh), [models.zh](models.zh), [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Nullable values and null comparisons | [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| If/else, range and array iteration, C-style `for`, while, `switch`, `repeat`, `break`, `continue`, default parameters, prefix increment and postfix decrement, compound assignment | [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Arrays, indexing, `push`, `pop`, and `length` | [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Structs, enum members, classes, private fields, public methods, mutation and member access | [models.zh](models.zh), [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Generic standard-library collections: queue, set, map, and optional map lookup | [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Standard string helpers, time helpers, and `Result<T>` | [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Throw and try/catch | [main.zp](main.zp) | Implemented and verified | Implemented and verified |
| Typed `read<string>`, `read<int>`, `read<number>`, and `read<bool>` | [input_demo.zp](input_demo.zp) | Implemented and verified | Implemented and verified |
| Capturing closure and function value call | [closure_demo.zp](closure_demo.zp) | Implemented and verified | Partially implemented: native build succeeds, but executing the closure reports an invalid, expired, or incompatible function value |
| Unsafe scalar pointer access | [main.zp](main.zp) | Implemented and verified | Implemented and verified |

## Boundaries

- The verified native target is Windows x86-64. Linux and other targets were not tested for this showcase. Invalid integer input was also tested in the interpreter and native executable; both reported `read<int>: invalid integer input` and exited with status 1.
- Nullable values are demonstrated by initialization and comparison with `null`. The compiler currently rejects member access on a nullable aggregate even in the non-null branch, so the app does not attempt to unwrap one.
- `defer` and protected class members are not used in this application.
- File, process, network, graphics, audio, physics, atomic, interrupt, raw allocation, and freestanding APIs are outside this console app's demonstration. They have separate compiler or library coverage and are not claimed here.
- The standard library source currently emits deprecation warnings for its own `->` return annotations when the app loads collection, result, and string modules. The showcase source uses colon return annotations throughout.

