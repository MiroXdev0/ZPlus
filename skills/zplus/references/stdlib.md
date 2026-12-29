# Z+ standard library

Import canonical modules at file scope with `use zp.<module> as alias`.
Standard modules resolve from the compiler-configured `stdlib` directory,
not the current working directory. Legacy `z...` imports may still resolve
but are deprecated. Read the actual signature before calling a function;
availability is per backend and per operation.

## Core module APIs

- `zp.math`: unary `abs/round/floor/ceil/sqrt/sin/cos/tan/asin/acos/atan/
  log/log10/exp(value: number) -> number`; binary
  `pow(base: number, exponent: number) -> number`,
  `min/max(left: number, right: number) -> number`, `pi/e() -> number`,
  `clamp(value: number, lower: number, upper: number) -> number`,
  `lerp(start: number, finish: number, amount: number) -> number`,
  `inverseLerp(start: number, finish: number, value: number) -> number`,
  `mapRange(value: number, inputStart: number, inputFinish: number,
  outputStart: number, outputFinish: number) -> number`,
  `radians(degrees: number) -> number`,
  `degrees(radians: number) -> number`. Domain errors are reported. Runtime
  support is interpreter and Windows x64.
- `zp.random`: `integer(minimum, maximum) -> number` (inclusive bounds),
  `number(minimum, maximum) -> number` (lower-inclusive, upper-exclusive),
  `boolean() -> boolean`, `choice(values: number[]) -> number`,
  `shuffle(values: number[]) -> number[]` (mutates input), and
  `seed(value: number) -> void` (nonnegative integer). Native Windows x64
  does not support `number()`; interpreter streams are not cross-platform
  reproducible.
- `zp.string`: `byteLength(value) -> number`, `length(value) -> number`,
  `indexOf(value, search) -> number`, `lastIndexOf(value, search) -> number`,
  `substring(value, offset, size) -> string`,
  `slice(value, start, end) -> string`, `codePointAt(value, index) -> number`,
  `byteOffsetOf(value, index) -> number`, `insert(value, index, text) -> string`,
  `remove(value, index, count) -> string`,
  `contains(value: string, search: string) -> boolean`,
  `startsWith(value: string, prefix: string) -> boolean`,
  `endsWith(value: string, suffix: string) -> boolean`,
  `replace/replaceAll(value: string, search: string, replacement: string)
  -> string`, `count(value: string, search: string) -> number`,
  `split(value: string, delimiter: string) -> string[]`,
  `join(values: string[], separator: string) -> string`,
  `reverse/trim/trimStart/trimEnd/upper/lower(value: string) -> string`,
  `normalize(value: string, form: string) -> string`,
  `normalizeNFC/NFD/NFKC/NFKD(value: string) -> string`,
  `repeat(value: string, repetitions: number) -> string`,
  `padStart/padEnd(value: string, targetLength: number, padding: string)
  -> string`, `compare(left: string, right: string) -> number`,
  `equalsIgnoreCase(left: string, right: string) -> boolean`,
  `isEmpty/isWhitespace/isNumeric/isAlphabetic(value: string) -> boolean`.
  Encoding helpers include `hexEncode`, `hexDecode`, `base64Encode`,
  `base64Decode`, `urlEncode`, `urlDecode`, `jsonEscape`, `jsonUnescape`;
  regex helpers are `regexMatches`, `regexFind`, `regexGroup`, `regexReplace`,
  and `regexReplaceFirst`. Additional exact signatures:
  `fromCodePoint(codePoint: number) -> string`,
  `isValidUtf8(value: string) -> boolean`, `isAscii(value: string) -> boolean`,
  `toAscii(value: string) -> string`, `hexEncode/hexDecode(value: string)
  -> string`, `base64Encode/base64Decode(value: string) -> string`,
  `urlEncode/urlDecode(value: string) -> string`,
  `jsonEscape/jsonUnescape(value: string) -> string`,
  `regexMatches(value: string, pattern: string) -> boolean`,
  `regexFind(value: string, pattern: string) -> string`,
  `regexGroup(value: string, pattern: string, groupIndex: number) -> string`,
  `regexReplace/regexReplaceFirst(value: string, pattern: string,
  replacement: string) -> string`,
  `formatNumber(value: number, precision: number) -> string`,
  `formatInteger(value: number, base: number) -> string`. Indexes are Unicode code points unless
  explicitly named byte offsets; they are not grapheme clusters. Normalization
  is Windows-only; regex operates on UTF-8 bytes with C++ ECMAScript patterns.
  Consult the canonical API guide for full argument types and edge cases.
- `zp.collections`: numeric-array helpers `sum/average/min/max(values:
  number[]) -> number`, `reverse/sort/unique(values: number[]) -> number[]`,
  `contains(values: number[], value: number) -> boolean`,
  `count(values: number[], value: number) -> number`,
  `first/last(values: number[]) -> number`,
  `isEmpty(values: number[]) -> boolean`. Empty inputs are rejected by `average`, `min`, `max`, `first`,
  and `last`. `reverse`, `sort`, and `unique` return new arrays.
  Generic classes: `List<T>` has `size() -> number`, `add(value: T) -> void`,
  `get(index: number) -> T`, `removeAt(index: number) -> T`, and
  `clear() -> void`; `Stack<T>` has `size() -> number`, `push(value: T) ->
  void`, and `pop() -> T`; `Queue<T>` has `size() -> number`,
  `enqueue(value: T) -> void`, and `dequeue() -> T`;
  `Set<T: equatable>` has `size() -> number`, `contains(value: T) ->
  boolean`, `add(value: T) -> void`, and `remove(value: T) -> boolean`;
  `Map<K: equatable,V>` has `size() -> number`, `set(key: K, value: V) ->
  void`, `get(key: K) -> Optional<V>`, and `remove(key: K) -> Optional<V>`;
  `Optional<T>` has `isSome() -> boolean`, `unwrap() -> T`, and
  `unwrapOr(fallback: T) -> T`. Collections are implemented in the
  interpreter and Windows x64 runtime.
- `zp.file`: `read(path: string) -> string`,
  `write(path: string, contents: string) -> void`,
  `readLines(path: string) -> string[]`,
  `writeLines(path: string, lines: string[]) -> void`,
  `append(path: string, contents: string) -> void`,
  `exists(path: string) -> boolean`, `delete(path: string) -> boolean`,
  `createDirectory(path: string) -> boolean`,
  `listDirectory(path: string) -> string[]`,
  `size(path: string) -> number`, `isDirectory(path: string) -> boolean`.
  I/O failures raise errors.
- `zp.path`: `join(left, right) -> string`, `normalize(value) -> string`,
  `extension(value) -> string`, `filename(value) -> string`,
  `directory(value) -> string`, `absolute(value) -> string`,
  `isAbsolute(value) -> boolean`. Uses host path conventions.
- `zp.args`: `count() -> number`, `get(index: number) -> string`,
  `has(value: string) -> boolean`, `all() -> string[]`. Index excludes the
  executable name; interpreter args follow `--`.
- `zp.env`: `get(name: string) -> string`, `set(name: string, value: string)
  -> void`, `exists(name: string) -> boolean`, `homeDirectory() -> string`,
  `currentDirectory() -> string`, `arguments() -> string[]`. A missing
  variable returns `""`; use `exists` to distinguish missing from empty.
- `zp.time`: `now() -> number` and `monotonic() -> number` return seconds;
  `elapsedSince(startTimestamp: number) -> number`;
  `format`/`parse` use host C time formats;
  `format(timestamp: number, pattern: string) -> string`,
  `parse(value: string, pattern: string) -> number`,
  `year/month/day/hour/minute/second(timestamp: number) -> number`,
  `sleep(milliseconds: number) -> void`.
- `zp.log`: `debug/info/warning/error(message: string) -> void`,
  `setLevel(level: string) -> void`, `setOutput(path: string) -> void`.
- `zp.result`: `Result<T>(values: T[], errors: string[])`; construct either
  one value/no errors or no values/one error. Methods: `isSuccess() ->
  boolean`, `isFailure() -> boolean`, `unwrap() -> T`,
  `unwrapOr(fallback: T) -> T`, `errorMessage() -> string`.

## Other implemented modules

`zp.json`: `valid(source: string) -> boolean`,
`compact(source: string) -> string`, `quote(value: string) -> string`,
`get(source: string, pointer: string) -> string`,
`getString(source: string, pointer: string) -> string`,
`getNumber(source: string, pointer: string) -> number`,
`getBoolean(source: string, pointer: string) -> boolean`,
`arrayLength(source: string, pointer: string) -> number`,
`arrayGet(source: string, pointer: string, index: number) -> string`, and
`kind(source, pointer) -> string`. Structured JSON values cross this API as
JSON text, not dynamic objects.

- `zp.csv`: `parse(source: string, delimiter: string) -> string`,
  `parseWithHeaders(source: string, delimiter: string) -> string`,
  `field(recordJson: string, name: string) -> string`,
  `serialize(rowsJson: string, delimiter: string) -> string`. Results are
  JSON text.
- `zp.xml`: `valid(source: string) -> boolean`,
  `rootName(source: string) -> string`,
  `children(source: string, path: string) -> string`,
  `findAll(source: string, name: string) -> string`,
  `text(source: string, path: string) -> string`,
  `attribute(source: string, path: string, name: string) -> string`,
  `create(root: string) -> string`,
  `setAttribute(source: string, path: string, name: string, value: string)
  -> string`,
  `appendElement(source: string, parent: string, name: string, value: string)
  -> string`,
  `removeAttribute(source: string, path: string, name: string) -> string`,
  `serialize(source: string) -> string`.
- `zp.binary`: payloads are hexadecimal strings;
  `length(hex: string) -> number`,
  `readInteger(hex: string, offset: number, width: number,
  littleEndian: boolean, signed: boolean) -> number`,
  `writeInteger(hex: string, offset: number, width: number, value: number,
  littleEndian: boolean) -> string`,
  `slice(hex: string, offset: number, byteLength: number) -> string`,
  `append(leftHex: string, rightHex: string) -> string`,
  `insert(hex: string, offset: number, insertedHex: string) -> string`,
  `remove(hex: string, offset: number, byteLength: number) -> string`,
  `copy(hex: string) -> string`,
  `compare(leftHex: string, rightHex: string) -> number`,
  `toHex/fromHex/toBase64/fromBase64(value: string) -> string`,
  `readFloat(hex: string, offset: number, width: number,
  littleEndian: boolean) -> number`,
  `writeFloat(hex: string, offset: number, width: number, value: number,
  littleEndian: boolean) -> string`.
- `zp.compression`: `compress(hex: string, format: string, level: number)
  -> string`,
  `decompress(hex: string, format: string, outputLimitBytes: number) ->
  string`. Formats are `deflate`, `zlib`, or `gzip`; decompression requires an
  explicit output cap.
- `zp.archive`: `list(path: string) -> string`,
  `read(path: string, entry: string, outputLimitBytes: number) -> string`,
  `add(path: string, entry: string, contentsHex: string, overwrite: boolean)
  -> void`,
  `remove(path: string, entry: string) -> boolean`,
  `extract(path: string, destination: string, entry: string,
  overwrite: boolean, outputLimitBytes: number) -> void`. Archive read
  contents are hex; extraction validates containment and size bounds.

These APIs use strings/JSON and enforce documented sizes and formats; see the
detailed
[stdlib API guide](../../../stdlib/README.md), [audio guide](../../../docs/AUDIO.md),
and [physics guide](../../../docs/PHYSICS.md) before relying on them.

Additional hosted modules:

- `zp.filesystem`: `copyFile(source: string, destination: string,
  overwrite: boolean) -> boolean`,
  `moveFile(source: string, destination: string, overwrite: boolean) ->
  boolean`, `removeEmptyDirectory(path: string) -> boolean`,
  `exists/isDirectory/createDirectory(path: string) -> boolean`,
  `listDirectory(path: string) -> string[]`,
  `deleteFile(path: string) -> boolean`,
  `scheduleDeleteOnReboot(path: string) -> boolean`,
  `size(path: string) -> number`. `scheduleDeleteOnReboot` is Windows-only.
- `zp.process`: `run(executable: string, arguments: string[],
  workingDirectory: string, timeoutMilliseconds: number) -> string`.
- `zp.crypto`: `sha256File(path: string) -> string`.
- `zp.http`: `serverCreate(address: string, port: number) -> number`,
  `serverStart(server: number) -> boolean`,
  `serverRunning(server: number) -> boolean`,
  `serverPort(server: number) -> number`,
  `serverNext(server: number, timeoutMilliseconds: number) -> string`,
  `serverRespond(server: number, requestId: number, status: number,
  headersJson: string, body: string) -> boolean`,
  `serverStop(server: number) -> void`,
  `serverConfigure(server: number, maximumBodyBytes: number,
  timeoutMilliseconds: number) -> void`,
  `configureCors(server: number, origin: string, methods: string,
  headers: string) -> void`,
  `routeParams(path: string, pattern: string) -> string`,
  `queryValue(query: string, name: string) -> string`,
  `requestHeader(requestJson: string, name: string) -> string`,
  `request(method: string, url: string, headersJson: string, body: string,
  timeoutMilliseconds: number) -> string`.
- `zp.sqlite`: `open(path: string) -> number`,
  `close(database: number) -> void`,
  `execute(database: number, sql: string, parametersJson: string) -> number`,
  `query(database: number, sql: string, parametersJson: string) -> string`,
  `changes(database: number) -> number`, and `begin/commit/rollback(database:
  number) -> number`. Parameter/result records are JSON strings.
- `zp.registry` (Windows): `readString(keyPath: string, valueName: string)
  -> string`, `valueKind(keyPath: string, valueName: string) -> string`,
  `writeString(keyPath: string, valueName: string, value: string,
  kind: string) -> boolean`,
  `deleteValue(keyPath: string, valueName: string) -> boolean`.
- `zp.system`: `platform/architecture/osVersion/executablePath() -> string`,
  `availableSpace(path: string) -> number`,
  `selectFolder(title: string, initialPath: string) -> string`,
  `messageBox(title: string, message: string, buttons: string, icon: string)
  -> number`,
  `createShortcut(path: string, target: string, arguments: string,
  workingDirectory: string) -> boolean`,
  `shortcutTarget/shortcutArguments(path: string) -> string`,
  `removeShortcutIfMatches(path: string, target: string, arguments: string)
  -> boolean`. Dialog and shell operations are platform-dependent.
- `zp.web` is the larger HTTP/routing/forms/cookies/sessions/middleware/
  multipart/template API. Its full operation signatures and limits are in
  [ZWeb API guide](../../../docs/ZWEB.md); it does not register callbacks.
  `zp.audio` and `zp.physics` have dedicated references linked above.

Terminal input is built-in, not an import. `read<T>(prompt)` supports
`string`, `int`, `number`, and `bool`; `read("Prompt")` defaults to
`read<string>("Prompt")`. The prompt is optional. Legacy
`read_number()`, `read_integer()`, and `read_boolean()` remain supported.

Interpreter and Windows x64 native runtime are the main tested backends.
Linux native runtime coverage is incomplete; Windows-only capabilities
include registry integrations and some system APIs. Importing a module or
passing `zp check` does not prove a specific runtime call works.
