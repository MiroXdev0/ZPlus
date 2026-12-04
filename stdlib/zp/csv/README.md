# `zp.csv`

* `parse(source: string, delimiter: string) -> string` parses RFC-style CSV to
  JSON `string[][]` text.
* `parseWithHeaders(source: string, delimiter: string) -> string` consumes the
  first row as unique headers and returns JSON object rows. Every data row must
  have the header field count.
* `field(recordJson: string, name: string) -> string` accesses a header field.
* `serialize(rowsJson: string, delimiter: string) -> string` serializes JSON
  arrays of arrays containing only strings; fields are escaped as needed.

The delimiter is exactly one byte and may not be quote, CR, LF, or NUL. Empty
input parses to `[]`; a blank record parses to one empty field. Both LF and
CRLF records are accepted, and quoted fields may contain line breaks. Malformed
quotes report a one-based row and byte column. UTF-8 bytes are preserved.

```zp
use zp.csv as csv
start {
    let rows: string = csv.parse("name,note\r\nAda,\"hello, world\"", ",")
    let roundTrip: string = csv.serialize(rows, ",")
    let people: string = csv.parseWithHeaders(roundTrip, ",")
} stop
```
