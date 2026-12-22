# `zp.compression`

`compress(hex, format, level) -> string` and `decompress(hex, format,
outputLimitBytes) -> string` operate on hexadecimal byte strings. Supported
formats are raw `deflate`, `zlib`, and `gzip`; levels are -1 through 9. Output
limits are mandatory and range from zero to 1 GiB. Truncated/corrupt streams,
trailing bytes, malformed hex, and output-limit violations are errors.

The implementation uses zlib v1.4 (zlib license), linked from source. All
operations hold complete input and output in memory; streaming is not claimed.

```zp
use zp.compression as compression
start {
    let packed: string = compression.compress("48656c6c6f", "gzip", 6)
    let restored: string = compression.decompress(packed, "gzip", 1024)
} stop
```
