# `zp.archive`

* `list(path: string) -> string`: JSON array of `{name, size, compressedSize}`.
* `read(path: string, entry: string, outputLimitBytes: number) -> string`:
  entry bytes as hex.
* `add(path: string, entry: string, contentsHex: string, overwrite: boolean)`:
  creates or updates an archive entry.
* `remove(path: string, entry: string) -> boolean`.
* `extract(path: string, destination: string, entry: string, overwrite:
  boolean, outputLimitBytes: number)` extracts a selected file.

Contents are limited to 1 GiB, archives to 100,000 entries, and entries above
1 MiB to a 1000:1 expansion ratio. Extraction validates a normalized relative
path against the canonical destination, rejects symlink entries and Windows
drive/alternate-stream syntax, and does not overwrite unless requested. The
API extracts one regular file per call; it does not recursively extract an
archive. ZIP reading/writing is provided by libzip v1.12 (BSD-3-Clause), with
DEFLATE from zlib.

```zp
use zp.archive as archive
start {
    archive.add("assets.zip", "data/level.bin", "01020304", false)
    let bytes: string = archive.read("assets.zip", "data/level.bin", 4096)
    archive.extract("assets.zip", "output", "data/level.bin", false, 4096)
} stop
```
