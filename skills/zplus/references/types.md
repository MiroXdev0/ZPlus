# Types, conversions, and managed memory

## Built-in types

- `number`: IEEE-754 binary64 floating-point.
- `int`: signed 64-bit integer; it is **not** an alias for `number`.
- Fixed integers: `i8`, `i16`, `i32`, `i64`, `u8`, `u16`, `u32`, `u64`.
- `isize` and `usize`: signed/unsigned 64-bit on supported x86-64 targets.
- `string`, `char`/`character`, `bool`/`boolean`, and `void`.
- `T[]` arrays, `T?` nullable values, `T*` typed raw pointers, named
  struct/class/enum types, and `fn(Args): Return` function values.
- `unknown` is the semantic type of a declaration with neither annotation
  nor initializer; it does not become inferred later. `void` is a return
  type, not a value type.

Untyped numeric literals infer as `number`; whole-number literals in a typed
integer context are checked against the destination range. Use explicit
destination conversions such as `int(value)`, `u8(value)`, or
`number(value)`. Float-to-integer conversions truncate toward zero, then
range-check. Non-finite, out-of-range, or negative-to-unsigned conversions
fail. Integer narrowing and incompatible signedness are checked, not silently
truncated. Mixed integer/`number` arithmetic promotes to `number`, potentially
losing precision above 2^53. Mixed signed/unsigned integer operations require
an explicit conversion unless the signed operand is wider.

Integer addition, subtraction, and multiplication wrap modulo the destination
width. Signed division truncates toward zero; signed remainder follows the
dividend's sign. Division by zero and signed-minimum divided by `-1` fail.
Shift counts must be less than the integer width; signed right shift is
arithmetic and unsigned right shift is logical.

Generic parameters may be inferred or explicitly supplied. Only `number` and
`equatable` constraints are implemented; user-defined traits/constraints and
generic inheritance are not available. See [examples.md](examples.md) for
tested source patterns.

## Nullable values and aggregates

Use `T?` and the `null` literal for optional values. A nullable value must be
checked against `null` before code assumes it contains a value. Managed struct
construction remains positional; managed structs and classes use the runtime
object representation. For C-style memory, declare `struct Name native` and
use pointers. Native-layout structs support natural padding, `packed`,
`align(N)`, field `align(N)`, nested records, fixed arrays, and compile-time
`sizeof<T>()`, `alignof<T>()`, and `offsetof<T>("field")` queries. Aggregate
field reads/writes and pointer arithmetic use those offsets. Native-layout
aggregate values cannot yet be constructed or passed, returned, or assigned
by value; the compiler diagnoses these operations. Classes support fields and
methods but do not have explicit constructors or inheritance. Use ordinary
explicit conversions such as `i32(value)` when changing numeric types.
Raw-pointer conversions use `ptrCast<T>(value)` inside `unsafe`.

## Dynamic arrays and garbage collection

Arrays are mutable, aliasable references. `push`, `pop`, `insert`, `remove`,
`clear`, `contains`, and `length` are built-ins; invalid indexes and popping
an empty array raise runtime errors. Standard-library `List<T>`, `Stack<T>`,
`Queue<T>`, `Set<T: equatable>`, `Map<K: equatable,V>`, and `Optional<T>` are
source-backed classes; see [stdlib.md](stdlib.md).

Managed arrays, records, closures, and dynamically produced strings use
tracing garbage collection in the interpreter and Windows x64 native runtime.
Programs do not manually free these objects. `use zp.memory.management as
memory` exposes `heapUsed() -> number`, `heapObjects() -> number`,
`collect() -> void`, `collectionCount() -> number`, and
`setThreshold(bytes: number) -> void` (integer range 1024 through 2^40).
Counters are estimates, not process-wide measurements. The module is not
supported by Linux native execution.

This managed heap is separate from raw pointers. `zp.memory.management`
provides hosted raw allocation wrappers; `zp.memory.region` provides a LIFO
allocator over caller-owned memory for freestanding code. Raw memory requires
explicit ownership and `unsafe`, and does not participate in garbage
collection. For pointer safety and target differences see
[lowlevel.md](lowlevel.md).
