# Z+ Standard Library

The compiler locates standard modules from its configured `stdlib/` directory,
independent of the current working directory. Import with an alias:

```zp
use zp.math as math
use zp.string as text

start {
    let total: number = math.sqrt(144) + math.pow(2, 3)
    say(text.upper("ready"))
} stop
```

`use zp.math` resolves to `stdlib/zp/math/math.zh`; nested names such as
`use zp.memory.management as memory` resolve beneath `stdlib/zp/`. The default
alias for a `zp.*` name is its first component after `zp` (`memory` in that
example). Quoted relative `.zh` imports remain supported. Public functions are
accessed through their imported namespace.

Legacy standard-library names such as `zmath` and `zmemory.management` remain
available during migration and emit a deprecation warning when resolved. They
retain their former default aliases. The old bare name `math` continues to
resolve the helper module as `zp.math.legacy`; prefer the explicit canonical
name `use zp.math.legacy as legacyMath`.

Terminal input is provided by compiler built-ins rather than a standard-module
import. `read<T>(prompt)` supports `string`, `int`, `number`, and `bool`;
`read("Prompt")` is shorthand for `read<string>("Prompt")`, and prompts are
flushed before input is read. The legacy `read_number()`, `read_integer()`,
and `read_boolean()` functions remain available. Behavior, validation, EOF
handling, and examples are documented in the
[built-in function reference](../docs/syntax.md#10-built-in-functions).

## Implemented modules

### Serialization and binary data

The data modules are available through `use zp.csv`, `use zp.xml`,
`use zp.binary`, `use zp.compression`, and `use zp.archive`. Their structured
results are returned as JSON text because the current native builtin ABI does
not return nested arrays or objects. Binary payloads are represented as
lowercase hexadecimal strings (two hex digits per byte), preserving NUL and
all other byte values across interpreter and native calls.

`zp.csv` provides `parse(source, delimiter) -> string` (JSON array of rows),
`parseWithHeaders(source, delimiter) -> string` (JSON array of objects),
`field(recordJson, name) -> string`, and `serialize(rowsJson, delimiter) ->
string`. CSV rows must have equal field counts for header-based parsing;
duplicate headers are rejected. The parser accepts CRLF/LF records, quoted
fields, doubled quotes, embedded delimiters, and newlines in quoted fields.
Malformed quoting reports row and column. Serialization accepts an array of
arrays of JSON strings and emits CRLF record separators.

`zp.xml` uses pugixml. `valid(source) -> boolean`, `rootName(source) ->
string`, `children(source, path) -> string` (JSON array of element names),
`findAll(source, name) -> string` (JSON array of serialized matching
elements), `text(source, path) -> string`, `attribute(source, path, name) ->
string`, `create(root) -> string`, `setAttribute(source, path, name, value) ->
string`, `appendElement(source, parent, name, value) -> string`,
`removeAttribute(source, path, name) -> string`, and `serialize(source) ->
string` operate on XML text. Paths are slash-separated element names with
qualified names treated literally. Inputs are limited to 8 MiB, 500,000 nodes,
and 256 levels. DTDs are rejected, so external entities are not resolved.
Malformed input and absent paths/attributes raise runtime diagnostics.

`zp.binary` exposes `length(hex) -> number`, `readInteger(hex, offset, width,
littleEndian, signed) -> number`, `writeInteger(hex, offset, width, value,
littleEndian) -> string`, `slice(hex, offset, length) -> string`, and
`append(leftHex, rightHex) -> string`, plus `insert`, `remove`, `copy`,
`compare`, `toHex`, `fromHex`, `toBase64`, `fromBase64`, `readFloat`, and
`writeFloat`. Widths are 1, 2, 4, or 8 bytes for integers and 4 or 8 bytes for
floats; offsets and lengths are byte based. Integer and float read/write
support both endian orders. The numeric ABI uses IEEE-754 doubles, so exact
integer representation is limited to 53 bits even when the binary width is 64
bits. Invalid hex, ranges, and truncated reads are errors.

`zp.compression` provides `compress(hex, format, level) -> string` and
`decompress(hex, format, outputLimitBytes) -> string`. Formats are `deflate`
(raw RFC 1951), `zlib` (RFC 1950), and `gzip` (RFC 1952). Levels are -1 through
9. Decompression requires an explicit limit between 0 and 1 GiB and rejects
truncated, corrupt, or trailing data. These calls buffer the complete payload;
they are not streaming APIs.

`zp.archive` provides `list(path) -> string` (JSON entry metadata),
`read(path, entry, outputLimitBytes) -> string` (hex contents),
`add(path, entry, contentsHex, overwrite)`, `remove(path, entry) -> boolean`,
and `extract(path, destination, entry, overwrite, outputLimitBytes)`. It uses
libzip; extraction rejects absolute paths, drive/ADS syntax, dot segments, and
symlink entries, checks canonical destination containment, refuses existing
files by default, and caps entries at 1 GiB, archives at 100,000 entries, and
expansion ratios at 1000:1 for entries larger than 1 MiB. Extraction is for
one selected file at a time. Archive operations are synchronous.

The source dependencies are pinned in CMake: pugixml v1.16 (MIT), zlib v1.4
(zlib license), and libzip v1.12 (BSD-3-Clause). Optional libzip crypto and
other compression backends are disabled; ZIP uses DEFLATE through zlib. CMake
builds from source and does not use machine-local MSYS2 binaries.

### Serialization and binary data

The data modules are available through `use zp.csv`, `use zp.xml`,
`use zp.binary`, `use zp.compression`, and `use zp.archive`. Their structured
results are returned as JSON text because the current native builtin ABI does
not return nested arrays or objects. Binary payloads are represented as
lowercase hexadecimal strings (two hex digits per byte), preserving NUL and
all other byte values across interpreter and native calls.

`zp.csv` provides `parse(source, delimiter) -> string` (JSON array of rows),
`parseWithHeaders(source, delimiter) -> string` (JSON array of objects),
`field(recordJson, name) -> string`, and `serialize(rowsJson, delimiter) ->
string`. CSV rows must have equal field counts for header-based parsing;
duplicate headers are rejected. The parser accepts CRLF/LF records, quoted
fields, doubled quotes, embedded delimiters, and newlines in quoted fields.
Malformed quoting reports row and column. Serialization accepts an array of
arrays of JSON strings and emits CRLF record separators.

`zp.xml` uses pugixml. `valid(source) -> boolean`, `rootName(source) ->
string`, `children(source, path) -> string` (JSON array of element names),
`findAll(source, name) -> string` (JSON array of serialized matching
elements), `text(source, path) -> string`, `attribute(source, path, name) ->
string`, `create(root) -> string`, `setAttribute(source, path, name, value) ->
string`, `appendElement(source, parent, name, value) -> string`,
`removeAttribute(source, path, name) -> string`, and `serialize(source) ->
string` operate on XML text. Paths are slash-separated element names with
qualified names treated literally. Inputs are limited to 8 MiB, 500,000 nodes,
and 256 levels. DTDs are rejected, so external entities are not resolved.
Malformed input and absent paths/attributes raise runtime diagnostics.

`zp.binary` exposes `length(hex) -> number`, `readInteger(hex, offset, width,
littleEndian, signed) -> number`, `writeInteger(hex, offset, width, value,
littleEndian) -> string`, `slice(hex, offset, length) -> string`, and
`append(leftHex, rightHex) -> string`. Widths are 1, 2, 4, or 8 bytes; offsets
and lengths are byte based. Integer read/write supports both endian orders;
the numeric ABI uses IEEE-754 doubles, so exact integer representation is
limited to 53 bits even when the binary width is 64 bits. Invalid hex, ranges,
and truncated reads are errors.

`zp.compression` provides `compress(hex, format, level) -> string` and
`decompress(hex, format, outputLimitBytes) -> string`. Formats are `deflate`
(raw RFC 1951), `zlib` (RFC 1950), and `gzip` (RFC 1952). Levels are -1 through
9. Decompression requires an explicit limit between 0 and 1 GiB and rejects
truncated, corrupt, or trailing data. These calls buffer the complete payload;
they are not streaming APIs.

`zp.archive` provides `list(path) -> string` (JSON entry metadata),
`read(path, entry, outputLimitBytes) -> string` (hex contents),
`add(path, entry, contentsHex, overwrite)`, `remove(path, entry) -> boolean`,
and `extract(path, destination, entry, overwrite, outputLimitBytes)`. It uses
libzip; extraction rejects absolute paths, drive/ADS syntax, dot segments, and
symlink entries, checks canonical destination containment, refuses existing
files by default, and caps entries at 1 GiB, archives at 100,000 entries, and
expansion ratios at 1000:1 for entries larger than 1 MiB. Extraction is for
one selected file at a time. Archive operations are synchronous.

The source dependencies are pinned in CMake: pugixml v1.16 (MIT), zlib v1.4
(zlib license), and libzip v1.12 (BSD-3-Clause). Optional libzip crypto and
other compression backends are disabled; ZIP uses DEFLATE through zlib. CMake
builds from source and does not use machine-local MSYS2 binaries.

### `zp.math as math`

The unary functions `abs`, `round`, `floor`, `ceil`, `sqrt`, `sin`, `cos`,
`tan`, `asin`, `acos`, `atan`, `log`, `log10`, and `exp` have signature
`(value: number) -> number`. `pow(base: number, exponent: number) -> number`,
`min(left: number, right: number) -> number`, and
`max(left: number, right: number) -> number` are binary functions.
`pi() -> number` and `e() -> number` return the corresponding constants.
`clamp(value, lower, upper) -> number` clamps inclusively and requires ordered
bounds. `lerp(start, finish, amount) -> number` interpolates linearly and
allows amounts outside `[0, 1]` for extrapolation.
`inverseLerp(start, finish, value) -> number` returns the unbounded normalized
position and rejects equal endpoints.
`mapRange(value, inputStart, inputFinish, outputStart, outputFinish) -> number`
maps linearly between ranges, permits extrapolation, and rejects equal input
endpoints. `radians(degrees) -> number` and `degrees(radians) -> number`
convert angle units. Domain and overflow errors are reported by runtime-backed
math functions (for example, negative `sqrt` or non-positive `log` inputs).
Example:

```zp
use zp.math as math
start {
    let midpoint: number = math.lerp(10, 20, 0.5)
    let angle: number = math.radians(90)
    let percent: number = math.mapRange(5, 0, 10, 0, 100)
} stop
```

The interpreter and Windows x64 native backend use double-precision numbers.
The source-level interpolation and conversion helpers follow IEEE-754
arithmetic; runtime-backed math functions reject invalid domains and overflow.
Linux native execution does not provide the standard-library runtime.

### `zp.string as text`

Strings are UTF-8 text. APIs reject malformed UTF-8 with a runtime diagnostic,
except `isValidUtf8`, which returns `false`. `byteLength(value) -> number`
counts UTF-8 bytes. `length(value) -> number`, `indexOf(value, search) ->
number`, `lastIndexOf(value, search) -> number`, `substring(value, offset,
size) -> string`, `slice(value, start, end) -> string`, `codePointAt(value,
index) -> number`, `byteOffsetOf(value, index) -> number`, `insert(value,
index, text) -> string`, and `remove(value, index, count) -> string` use
Unicode code-point indices. `substring`, `codePointAt`, `byteOffsetOf`,
`insert`, and `remove` require in-range indices; `substring` and `remove`
also require an in-range count. `slice` uses a clamped, end-exclusive range
and accepts negative indices relative to the end. `fromCodePoint(value)`
encodes one Unicode scalar and rejects negatives, surrogates, and values above
U+10FFFF. Byte offsets are never accepted where a code-point index is
expected.
The module does not expose UTF-16 code-unit conversion; callers that need
code-point values can use `codePointAt` and `fromCodePoint`.

`contains`, `startsWith`, and `endsWith` match exact UTF-8 text. `replace` and
`replaceAll` replace all non-overlapping occurrences and reject an empty
search. `count(value, search)` counts non-overlapping occurrences; an empty
search has `length(value) + 1` matches. `split(value, delimiter)` rejects an
empty delimiter and preserves empty fields. `join(values, separator)` joins
the array in order. `reverse` reverses code points, not grapheme clusters.
`trim`, `trimStart`, and `trimEnd` recognize the Unicode White_Space set.
`repeat(value, repetitions)` requires a non-negative integer. `padStart` and
`padEnd` count target and padding lengths in code points, repeat/truncate the
padding text as necessary, and reject empty padding when padding is needed.
`compare(left, right)` returns `-1`, `0`, or `1` using Unicode scalar order.
`equalsIgnoreCase` compares invariant uppercase mappings. `isEmpty` checks
zero code points; `isWhitespace`, `isNumeric`, and `isAlphabetic` return false
for empty text. Numeric classification means decimal digits. Windows uses the
host NLS classification; the non-Windows fallback currently recognizes ASCII
digits and letters only.

`upper` and `lower` use the platform's invariant Unicode mapping. They are
not full Unicode case-folding operations. `normalize(value, form)` accepts
`NFC`, `NFD`, `NFKC`, or `NFKD`; the named `normalizeNFC`, `normalizeNFD`,
`normalizeNFKC`, and `normalizeNFKD` helpers are equivalent. Normalization is
implemented with the Windows NLS `NormalizeString` API and uses the Unicode
data shipped with the running Windows version; Z+ does not pin a Unicode
database version. It currently reports unsupported on non-Windows targets.

`isAscii(value) -> boolean` checks that every code point is ASCII;
`toAscii(value) -> string` returns the text unchanged or throws if it contains
non-ASCII text. `hexEncode` and `base64Encode` encode the UTF-8 bytes.
`hexDecode` and `base64Decode` accept text payloads only: decoded bytes must be
valid UTF-8 and must not contain NUL, which the native string ABI cannot
represent safely. `urlEncode`/`urlDecode` use RFC 3986 percent encoding for a
URL component and reject malformed escapes or invalid decoded UTF-8.
`jsonEscape` returns a complete quoted JSON string literal; `jsonUnescape`
requires one complete JSON string literal. Malformed input is rejected.

`regexMatches(value, pattern)` performs a full match; `regexFind` returns the
first matched text or an empty string when there is no match; `regexGroup`
returns group 0 (the whole match) or a numbered capture and throws for an
absent match or invalid group index. `regexReplace` replaces all matches and
`regexReplaceFirst` only the first. Patterns use the C++ standard library's
ECMAScript syntax. The engine operates on UTF-8 bytes, compiles on each call,
and does not provide Unicode property classes or code-point-aware `.`; it is
not advertised as a Unicode regular-expression engine.

`formatNumber(value, precision)` formats a finite number with fixed decimal
precision from 0 through 15 using the invariant C locale.
`formatInteger(value, base)` formats an integer in base 2 through 36 using
lowercase digits. Construct `StringBuilder([])` with an empty parts array. It
provides `append(string)`,
`appendNumber(number)`, `appendBoolean(boolean)`, `appendCodePoint(number)`,
`insertPart(index, string)`, `clear()`, `length()`, and `build()`. Appending
stores string parts in a dynamic array; `build()` joins them into one result.
The builder can be cleared and reused. It has no reserve/capacity API;
`insertPart` shifts part references and is O(n), while append is amortized
O(1). `build()` is O(total output size) and allocates the resulting string.
The builder representation fields are public in the current class model; do
not mutate them directly, because that bypasses its length and part-count
tracking.

The module does not expose grapheme-cluster iteration, counting, slicing, or
reversal. A code point can combine with adjacent marks or emoji into one
user-perceived character; code-point operations may split such a cluster.
There is no bundled Unicode segmentation database in the current Windows
build. All examples and public operations use the interpreter and Windows
x64 native runtime where a native implementation is provided.

```zp
use zp.string as text
start {
    let label: string = text.normalizeNFC("Café")
    let builder = StringBuilder([])
    builder.append(label)
    builder.append(" ")
    builder.appendNumber(3)
    let encoded: string = text.base64Encode(builder.build())
    let captures: string = text.regexGroup("item-42", "item-([0-9]+)", 1)
} stop
```

### `zp.random as random`

- `integer(minimum: number, maximum: number) -> number`: inclusive integer bounds.
- `number(minimum: number, maximum: number) -> number`: lower-inclusive, upper-exclusive.
- `boolean() -> boolean`.
- `choice(values: number[]) -> number`: rejects an empty or non-numeric array.
- `shuffle(values: number[]) -> number[]`: shuffles the input array in place.
- `seed(value: number) -> void`: requires a non-negative integer.

The interpreter uses a `std::mt19937_64` engine initialized from
`std::random_device`; seeding makes later draws repeatable within the same
runtime implementation. Cross-library/platform streams are not guaranteed to
match. Native Windows x64 supports integer, boolean, choice, and shuffle;
`number()` is explicitly unsupported because native floating-point values are
not implemented.

### `zp.collections as collections`

`sum(values: number[]) -> number`, `average(values: number[]) -> number`,
`min(values: number[]) -> number`, and `max(values: number[]) -> number`.
`reverse`, `sort`, and `unique` each take `number[]` and return `number[]`.
`contains(values: number[], value: number) -> boolean`,
`count(values: number[], value: number) -> number`,
`first(values: number[]) -> number`, `last(values: number[]) -> number`, and
`isEmpty(values: number[]) -> boolean`. `average`,
`min`, `max`, `first`, and `last` reject empty arrays. `reverse`, `sort`, and
`unique` return new arrays and do not mutate their input. `contains` and
`count` compare numbers by value. These operations are available in the
interpreter and Windows x64 native runtime.
Z+ arrays are mutable dynamic arrays: `push(values, value)`, `insert(values,
index, value)`, `pop(values)`, `remove(values, index)`, `contains(values,
value)`, `clear(values)`, and `length(values)` provide insertion, removal,
membership, clearing, and size operations. Arrays can be iterated with `for`.

The module also exports generic `List<T>`, `Stack<T>`, `Queue<T>`,
`Set<T: equatable>`, `Map<K: equatable, V>`, and `Optional<T>` classes.
Initialize array-backed collections with typed arrays, for example
`List<number>([])`, `Map<string, number>([], [])`, or
`Optional<string>(["ready"])`.

- `List<T>`: `size()`, `add(value)`, `get(index)`, `removeAt(index)`, and `clear()`.
- `Stack<T>`: `size()`, `push(value)`, and `pop()`; popping an empty stack uses
  the underlying array bounds diagnostic.
- `Queue<T>`: `size()`, `enqueue(value)`, and `dequeue()`; dequeuing an empty
  queue throws `cannot dequeue from empty Queue`. Enqueue is amortized O(1).
  Dequeue is O(1) in the common case and amortized O(1); it periodically
  compacts the consumed prefix in place, so an individual compaction is O(n).
- `Set<T>`: `size()`, `contains(value)`, `add(value)`, and `remove(value)`.
  Initial values must not contain duplicates; adding an existing value leaves
  the set unchanged.
- `Map<K, V>`: `size()`, `set(key, value)`, `get(key)`, and `remove(key)`.
  `get` and `remove` return `Optional<V>`. `set` replaces the value for an
  existing key. Initial key/value arrays must have equal lengths and unique
  keys; the class validates this before operations.
- `Optional<T>`: construct with `[]` for none or `[value]` for some; use
  `isSome()`, `unwrap()`, and `unwrapOr(fallback)`. More than one initial value
  is rejected.

The generic collection classes use Z+ mutable dynamic arrays and generic
specialization. They are supported by the interpreter and Windows x64 native
backend. Numeric behavior follows the compiler's number representation.
Directly accessing the
backing array fields can bypass collection invariants; use the methods above
for normal operations. `List<T>` indexed access is O(1), append is amortized
O(1), and removal from the middle is O(n). `Stack<T>` push and pop operate at
the array end and are amortized O(1). `Set<T>` membership, insertion, and
removal are O(n); `Map<K, V>` lookup, insertion, and removal are O(n), with
initial duplicate-key validation O(n²). These equality-only generic APIs do
not promise hash-based lookup. `Queue<T>` retains FIFO order and uses a head
index, compacting in place when at least 16 entries have been consumed and
that prefix occupies at least half its storage.

### `zp.result as result`

Construct `Result<T>(values: T[], errors: string[])` with exactly one value
and no errors for success, or no values and exactly one error message for
failure. Results expose
`isSuccess()`, `isFailure()`, `unwrap()`, `unwrapOr(fallback: T)`, and
`errorMessage()`. `unwrap()` throws the stored message for a failure;
`errorMessage()` throws when called on a success. Since Z+ has no immutable
sum-type values, the implementation stores the value and message in separate
arrays and validates the exactly-one-state invariant whenever a method is
called. Mutating the public backing arrays can invalidate a result; normal code
should initialize results with the documented one-of-two array representation
and use the methods.
The module uses source-level generics and works through the interpreter and the
Windows x64 native backend.

```zp
use zp.result
start {
    let loaded: Result<number> = Result<number>([42], [])
    let missing: Result<number> = Result<number>([], ["not found"])
    let value: number = missing.unwrapOr(0)
} stop
```

### `zp.file as file`

`read(path: string) -> string`, `write(path: string, contents: string) -> void`,
`readLines(path: string) -> string[]`,
`writeLines(path: string, lines: string[]) -> void`,
`append(path: string, contents: string) -> void`,
`exists(path: string) -> boolean`, `delete(path: string) -> boolean`,
`createDirectory(path: string) -> boolean`,
`listDirectory(path: string) -> string[]`, `size(path: string) -> number`,
and `isDirectory(path: string) -> boolean`.

Reads and writes are byte-preserving file operations represented as Z+ strings;
write truncates and append preserves existing content. Errors are raised for
failed I/O rather than represented as empty successful results. Directory
entries are returned as sorted file names. `readLines` removes LF or CRLF
terminators and does not add an extra empty item for a final newline;
an empty file reads as an empty array. `writeLines` writes one LF after each
element and rejects elements containing line breaks. `exists`, `size`, and
`isDirectory` provide file metadata checks.
Filesystem paths follow the host platform. All listed functions are supported
by the interpreter and Windows x64 native runtime; filesystem and validation
failures raise runtime errors in both.

### `zp.path as path`

`join(left: string, right: string) -> string`,
`normalize(value: string) -> string`, `extension(value: string) -> string`,
`filename(value: string) -> string`, `directory(value: string) -> string`,
and `absolute(value: string) -> string`; `isAbsolute(value: string) -> boolean`.
These use `std::filesystem` path semantics, including platform-specific
separators and roots.

### `zp.env as env`

`get(name: string) -> string`, `set(name: string, value: string) -> void`,
`exists(name: string) -> boolean`, `homeDirectory() -> string`,
`currentDirectory() -> string`, and `arguments() -> string[]`. A missing variable reads as an empty string; use
`exists` to distinguish it from a present empty value. Environment changes
affect only the current process. The interpreter receives program arguments
after `--` in `zp run file.zp -- arg...`; native programs see their process
arguments, excluding the executable name.

### `zp.time as time`

`now() -> number` returns wall-clock Unix seconds. `monotonic() -> number`
returns seconds from the process's monotonic clock; its value is suitable only
for measuring elapsed time within the current process and is not a date or
timestamp. `elapsedSince(startTimestamp: number) -> number` returns elapsed
monotonic seconds and rejects non-finite values and timestamps later than the
current monotonic reading.
`format(timestamp: number, pattern: string) -> string` and
`parse(value: string, pattern: string) -> number` use the host C++
`strftime`/`get_time` format directives and local time zone.
`year`, `month`, `day`, `hour`, `minute`, and `second` each take a timestamp
`number` and return a `number` component.
`sleep(milliseconds: number) -> void` blocks the current thread and rejects negative values.
Native Windows x64 supports double-precision timestamps. `sleep` requires an
integral millisecond count.

```zp
use zp.time as time
start {
    let started: number = time.monotonic()
    time.sleep(10)
    let elapsed: number = time.elapsedSince(started)
} stop
```

### `zp.args as args`

`count() -> number`, `get(index: number) -> string`,
`has(value: string) -> boolean`, and `all() -> string[]`. Indexing is zero-based and excludes the executable name.
An out-of-range index raises a runtime error. Interpreter arguments are
provided after `--` to `zp run`; native arguments come from the process command
line.

### `zp.log as log`

`debug(message: string) -> void`, `info(message: string) -> void`,
`warning(message: string) -> void`, `error(message: string) -> void`,
`setLevel(level: string) -> void`, and `setOutput(path: string) -> void`.
The default threshold is `debug`.
Accepted levels are `debug`, `info`, `warning`, and `error`; messages below the
threshold are filtered. Output includes a local-time timestamp and severity.
An empty output path selects standard output; a non-empty path opens an
append-mode file. File and console write failures are errors.

## Additional modules

These modules are source-backed public APIs. Their signatures below match the
current `.zh` wrappers. Invalid arguments and underlying operation failures
raise runtime errors unless a function explicitly returns a status or
validation result. Native support is per operation; see the support summary
and integration tests before relying on a platform-specific call.

### `zp.json as json`

| Function | Signature | Purpose |
|---|---|---|
| `valid` | `(source: string) -> boolean` | Validate JSON text. |
| `compact` | `(source: string) -> string` | Parse and compact JSON text. |
| `quote` | `(value: string) -> string` | Encode a string as a JSON string literal. |
| `get` | `(source: string, pointer: string) -> string` | Get a JSON value at a JSON Pointer as JSON text. |
| `getString` | `(source: string, pointer: string) -> string` | Read a string value. |
| `getNumber` | `(source: string, pointer: string) -> number` | Read a numeric value. |
| `getBoolean` | `(source: string, pointer: string) -> boolean` | Read a boolean value. |
| `arrayLength` | `(source: string, pointer: string) -> number` | Get an array's length. |
| `arrayGet` | `(source: string, pointer: string, index: number) -> string` | Get an array item as JSON text. |
| `kind` | `(source: string, pointer: string) -> string` | Return the JSON value kind. |

`valid` returns `false` for invalid JSON. Other accessors report malformed
JSON, invalid pointers, missing values, type mismatches, and invalid indexes.
Values cross the API as JSON strings; Z+ does not expose a dynamic JSON object.

```zp
use zp.json as json
start {
    let name: string = json.getString("{\"name\":\"Mira\"}", "/name")
    say(name)
} stop
```

### `zp.filesystem as fs`

`copyFile(source: string, destination: string, overwrite: boolean) -> boolean`,
`moveFile(source: string, destination: string, overwrite: boolean) -> boolean`,
`removeEmptyDirectory(path: string) -> boolean`,
`exists(path: string) -> boolean`, `isDirectory(path: string) -> boolean`,
`createDirectory(path: string) -> boolean`, `listDirectory(path: string) -> string[]`,
`deleteFile(path: string) -> boolean`,
`scheduleDeleteOnReboot(path: string) -> boolean`, and
`size(path: string) -> number`.

These operations report filesystem errors rather than treating failed I/O as
success. `scheduleDeleteOnReboot` is Windows-specific. The remaining APIs use
the host filesystem; native support follows the packaged runtime's platform
coverage.

### `zp.process as process`

`run(executable: string, arguments: string[], workingDirectory: string,
timeoutMilliseconds: number) -> string` starts a child process and returns its
captured output. Invalid arguments, process startup failures, and timeouts are
runtime errors. Use a fully qualified executable path when portability or
search-path behavior matters.

### `zp.crypto as crypto`

`sha256File(path: string) -> string` returns the lowercase SHA-256 digest of a
file. File access and hashing failures are runtime errors.

### `zp.http as http`

| Function | Signature |
|---|---|
| `serverCreate` | `(address: string, port: number) -> number` |
| `serverStart` | `(server: number) -> boolean` |
| `serverRunning` | `(server: number) -> boolean` |
| `serverPort` | `(server: number) -> number` |
| `serverNext` | `(server: number, timeoutMilliseconds: number) -> string` |
| `serverRespond` | `(server: number, requestId: number, status: number, headersJson: string, body: string) -> boolean` |
| `serverStop` | `(server: number) -> void` |
| `serverConfigure` | `(server: number, maximumBodyBytes: number, timeoutMilliseconds: number) -> void` |
| `configureCors` | `(server: number, origin: string, methods: string, headers: string) -> void` |
| `routeParams` | `(path: string, pattern: string) -> string` |
| `queryValue` | `(query: string, name: string) -> string` |
| `requestHeader` | `(requestJson: string, name: string) -> string` |
| `request` | `(method: string, url: string, headersJson: string, body: string, timeoutMilliseconds: number) -> string` |

Server and client operations may report invalid handles, malformed JSON,
network, bind, and timeout errors. Request and response objects are exchanged
as JSON strings. HTTP headers are limited to 16 KiB and 100 fields; client
request bodies are limited to 16 MiB. Networking support depends on the
platform runtime.

### `zp.web as web`

`zp.web` is the unified public web module for HTTP/1.x, route tables,
URL-encoded and multipart forms, validation, cookies, in-memory sessions,
declarative middleware, templates, JSON responses, and safe static files.
Existing `zp.http` and `zp.json` imports remain supported.

| Area | Public operations |
|---|---|
| HTTP | `serverCreate`, `serverStart`, `serverRunning`, `serverPort`, `serverNext`, `serverRespond`, `serverRespondBinary`, `serverRespondFile`, `serverRespondStatic`, `serverStop`, `serverConfigure`, `configureCors`, `request`, `requestBinary`, `get`, `head`, `post`, `put`, `patch`, `deleteRequest`, `options` |
| Request/response | `routeParams`, `queryValue`, `requestHeader`, `requestMethod`, `requestPath`, `requestQuery`, `requestBody`, `requestBodyEncoding`, `requestBodyBase64`, `parseJsonBody`, `requestNumber`, `response`, `jsonResponse`, `notFoundResponse`, `methodNotAllowedResponse` |
| JSON | `jsonValid`, `jsonCompact`, `jsonQuote`, `jsonGet`, `jsonGetString`, `jsonGetNumber`, `jsonGetBoolean`, `jsonArrayLength`, `jsonArrayGet`, `jsonKind` |
| URLs and forms | `urlEncode`, `urlDecode`, `parseUrl`, `buildUrl`, `parseForm`, `formHas`, `formValue`, `formNumber`, `validateForm` |
| Cookies and sessions | `parseCookies`, `cookieValue`, `cookieHeader`, `cookieHeaderExpires`, `sessionStoreCreate`, `sessionStoreClose`, `sessionCreate`, `sessionSet`, `sessionGet`, `sessionHas`, `sessionInvalidate`, `sessionRotate`, `sessionCsrfToken`, `sessionValidateCsrf`, `sessionCookie` |
| Routing | `routeAdd`, `routeAddConfigured`, `routeGroup`, `routeMatch`, `routeUrl` |
| Middleware | `middlewareUse`, `middlewareBefore`, `middlewareAfter`, `securityHeaders` |
| Multipart | `parseMultipart`, `multipartFieldValue`, `uploadCount`, `uploadedFile`, `uploadDataBase64`, `saveUpload` |
| Templates and files | `loadTemplate`, `renderTemplate`, `mimeType`, `staticFile` |

`routeAdd` returns an updated route-table JSON string. `routeAddConfigured`
adds route metadata and an optional name; `routeGroup` preserves this data
when prefixing patterns; `routeMatch` returns a status, handler identifier,
extracted parameters, and optional configuration. `routeUrl` builds a path
for a named route. Since Z+ does not have first-class function values,
applications dispatch handler identifiers in their polling loop rather than
registering callbacks.

`parseForm` handles URL-encoded bodies and repeated fields. `validateForm`
supports required values, string-length bounds, finite numeric checks and
ranges, a conservative ASCII email check, and allowed-value lists.
`parseMultipart` returns repeated fields, untrusted filename metadata, and
base64 file data. `saveUpload` writes bytes beneath a configured root using a
caller-supplied relative path, refuses overwrites, and applies a size limit.
Multipart requests are limited to 16 MiB, 256 parts, and 32 headers per part.
`parseCookies` returns a JSON object; cookie creation supports expiration,
Max-Age, Path, Domain, Secure, HttpOnly, and SameSite. The session store is
memory-only and process-local; IDs and CSRF tokens use the operating-system
cryptographic random source. Session rotation invalidates the prior ID;
CSRF tokens are bound to session expiration.

The declarative middleware operations run only when the application invokes
`middlewareBefore` and `middlewareAfter`; they do not provide callbacks or
automatic exception handling. Request logs contain method, path, status,
duration when available, byte counts, and a broad error category, not request
bodies or secrets. Server CORS checks the configured origin and answers
preflight requests, but is not CSRF protection. `renderTemplate` HTML-escapes
variables for HTML text-node use and supports simple `if` and `each` sections;
untrusted interpolations must not be used in script, style, or URL contexts.
`serverRespondStatic` supports a document root, index file, MIME type, and
Cache-Control header while rejecting canonical path escape. Concurrent
filesystem replacement can still race those path checks. Binary HTTP data
uses base64 fields rather than unsafe UTF-8 conversion.

TLS/HTTPS, HTTP/2/3, chunked request decoding, persistent sessions,
callback-based middleware, concurrent Z+ handlers, and native Linux runtime
imports remain unsupported. HTTP parsing is bounded and tested but is not
claimed to implement every HTTP/1.1 requirement. Canonical filesystem checks
cannot prevent races from concurrent path replacement. Native execution for
these runtime functions is Windows x64 only, matching the current backend.
See the [ZWeb API guide](../docs/ZWEB.md),
[backend runtime guide](../docs/BACKEND.md), and runnable
[`examples/zweb/`](../examples/zweb/) programs.

### `zp.sqlite as sqlite`

`open(path: string) -> number`, `close(database: number) -> void`,
`execute(database: number, sql: string, parametersJson: string) -> number`,
`query(database: number, sql: string, parametersJson: string) -> string`,
`changes(database: number) -> number`, `begin(database: number) -> number`,
`commit(database: number) -> number`, and
`rollback(database: number) -> number`.

Database handles and SQL failures are reported as runtime errors. Parameters
are supplied as a JSON array, and query results are JSON text. The interpreter
and Windows x64 runtime are covered by SQLite integration tests.

### `zp.registry as registry`

`readString(keyPath: string, valueName: string) -> string`,
`valueKind(keyPath: string, valueName: string) -> string`,
`writeString(keyPath: string, valueName: string, value: string, kind: string) -> boolean`,
and `deleteValue(keyPath: string, valueName: string) -> boolean`.

These APIs access the Windows registry and are unavailable on other platforms.
Access and type failures are runtime errors; write/delete return whether an
operation changed a value.

### `zp.system as system`

`platform() -> string`, `architecture() -> string`, `osVersion() -> string`,
`executablePath() -> string`, `availableSpace(path: string) -> number`,
`selectFolder(title: string, initialPath: string) -> string`,
`messageBox(title: string, message: string, buttons: string, icon: string) -> number`,
`createShortcut(path: string, target: string, arguments: string, workingDirectory: string) -> boolean`,
`shortcutTarget(path: string) -> string`,
`shortcutArguments(path: string) -> string`, and
`removeShortcutIfMatches(path: string, target: string, arguments: string) -> boolean`.

System-information and filesystem queries use the host platform. Folder
selection, message boxes, and shortcut operations are platform-dependent
(Windows UI/shell integrations); unsupported operations report runtime errors.

`zp.audio` and `zp.physics` provide the APIs documented in
[AUDIO.md](../docs/AUDIO.md) and [PHYSICS.md](../docs/PHYSICS.md).
`zp.graphics` is documented in [ZGraphics](../ZPGraphics/README.md), and
`zp.memory.management` plus `zp.memory.region` in
[managed and raw memory](../docs/memory-management.md). The former includes
hosted raw allocation wrappers; the latter allocates from caller-owned memory
with LIFO-only deallocation for freestanding use.
`stdlib/zp/math/legacy.zh` retains the source-level `abs`, `min`, `max`, and
`clamp` helpers.

## User modules and runtime errors

Imports such as `use "storage/tasks.zh" as tasks` resolve relative to the
importing source file, not the current working directory. Imported source
files use `.zh`; the entry program uses `.zp`. Nested paths, repeated imports,
and cycle detection are supported. Mark declarations `pub` to expose them
outside their module; unmarked declarations remain private. Module imports
can be qualified through an alias, and standard-library imports keep the same
resolution rules. For example:

```zp
use "storage/tasks.zh" as tasks
start {
    say(tasks.count())
} stop
```

`try`/`catch` catches runtime failures and exposes an `Error` value with a
`message: string` field. `throw "message"` raises a catchable error; rethrowing
the caught `Error` preserves its message. `defer` cleanup runs when leaving a
scope and before a pending error reaches an outer handler. Error subtypes and
stable error codes are not currently part of the language API.

## Compatibility and backend support

All official standard-library modules live under `stdlib/zp/`. The former
`z...` names are compatibility aliases resolved by the compiler and emit a
deprecation warning. The bare `math` compatibility name refers to the
source-level helper module; use `zp.math.legacy` for that API.

The interpreter and Windows x64 native runtime are the primary tested
execution targets. Runtime coverage is module-specific: CTest includes
interpreter/native integration for core modules and platform APIs, and
Windows-only tests exercise installer integrations. Merely importing a
module validates its source and name resolution; it does not prove every API
call is supported. Linux native availability varies by runtime and is not
certified by the Windows test suite.

## Backend support summary

| Module | Interpreter | Windows x64 native | Linux native |
|---|---|---|---|
| `zp.math` | Double-precision | Double-precision | Unsupported |
| `zp.string` | Unicode-valid UTF-8 | Unicode-valid UTF-8 | Unsupported |
| `zp.random` | Yes | Integer/bool/array APIs; `number` errors | Unsupported |
| `zp.collections` | Yes | Numeric arrays | Unsupported |
| `zp.file`, `zp.path`, `zp.env`, `zp.time`, `zp.args`, `zp.log` | Yes | Yes; APIs requiring integral units validate them | Unsupported |
| `zp.audio`, `zp.graphics`, `zp.physics` | Yes | Windows x64 runtime integrations; see the linked module documentation | Platform-specific |
| `zp.json`, `zp.http`, `zp.sqlite`, installer/system modules | Runtime bindings exist; see module API and tests | Runtime and platform coverage is per operation | Platform-specific |

Native standard-library calls use the packaged `zgraphics_runtime.dll`; keep
it beside the generated executable. The API wrappers do not add a C++ source
dependency to Z+ programs.
