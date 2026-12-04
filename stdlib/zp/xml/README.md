# `zp.xml`

All operations consume or return XML strings. `valid(source) -> boolean`,
`rootName(source) -> string`, `children(source, path) -> string` (JSON list of
element names), `findAll(source, name) -> string` (JSON list of matching XML
fragments), `text(source, path) -> string`, `attribute(source, path, name) ->
string`, `create(root) -> string`, `setAttribute(source, path, name, value) ->
string`, `appendElement(source, parent, name, value) -> string`,
`removeAttribute(source, path, name) -> string`, and `serialize(source) ->
string` are provided.

Element paths are slash-separated names (for example `/catalog/item`).
Namespace prefixes are retained as literal qualified names; namespace URI
resolution and XPath are not implemented. pugixml parses UTF-8, escapes text
and attribute content on serialization, and reports byte offsets for malformed
input. Input is limited to 8 MiB, 500,000 nodes, and 256 nested levels. DTDs
are rejected entirely; no external entities are resolved. This is a bounded
DOM API, not a streaming parser.

```zp
use zp.xml as xml
start {
    let doc: string = xml.create("root")
    doc = xml.setAttribute(doc, "/root", "version", "1 & 2")
    doc = xml.appendElement(doc, "/root", "message", "hello <world>")
    let message: string = xml.text(doc, "/root/message")
} stop
```
