# `zp.binary`

Binary values are represented as even-length hexadecimal strings to preserve
arbitrary bytes through Z+'s current string ABI. `length(hex) -> number`,
`readInteger(hex, offset, width, littleEndian, signed) -> number`,
`writeInteger(hex, offset, width, value, littleEndian) -> string`,
`slice(hex, offset, length) -> string`, and `append(leftHex, rightHex) ->
string` are available. Buffer operations also include `insert(hex, offset,
insertedHex) -> string`, `remove(hex, offset, byteLength) -> string`,
`copy(hex) -> string`, `compare(leftHex, rightHex) -> number`,
`toHex(hex) -> string`, `fromHex(text) -> string`,
`toBase64(hex) -> string`, and `fromBase64(text) -> string`.

Floating-point values use explicit 32-bit or 64-bit IEEE-754 fields:
`readFloat(hex, offset, width, littleEndian) -> number` and
`writeFloat(hex, offset, width, value, littleEndian) -> string`. Width must be
4 or 8 bytes. 32-bit writes reject values that cannot be represented without
infinity; 64-bit writes retain host IEEE-754 double values. NaN/payload and
signed-zero behavior is host-IEEE-754 dependent. The API never performs
unaligned pointer reads or writes.

Offsets/lengths are bytes. Width is 1, 2, 4, or 8. Endianness is explicit and
does not depend on the host. Signed reads use two's complement. The current Z+
numeric representation is a double, so exact integer values are limited to
the 53-bit integer range even though 64-bit fields can be read and written;
values outside that exact range should be handled as hex bytes.

```zp
use zp.binary as binary
start {
    let packet: string = binary.writeInteger("00000000", 0, 4, 305419896, true)
    let magic: number = binary.readInteger(packet, 0, 4, true, false)
} stop
```
