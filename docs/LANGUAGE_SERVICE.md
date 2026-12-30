# Compiler Language Information

`zp check <file> --language-info=json` requests the version 1 compiler language information response. Combine it with `--source-stdin` to analyze an editor buffer while retaining the real source path for relative imports:

```powershell
Get-Content .\main.zp -Raw | zp check .\main.zp --source-stdin --diagnostics=json --language-info=json
```

The successful response is one JSON object on stdout:

- `protocolVersion`: response schema version (`1`).
- `symbols`: declarations with a compiler identity, name, kind, resolved type, optional function signature, module, source location, scope id, and visibility flags.
- `references`: resolved identifier uses with the target symbol identity and source location.

Local variables and parameters use the analyzer's binding identity, so same-spelled declarations in different scopes remain distinct. Function identities use the compiler's internal function name. Aggregate declarations, fields, and enum members are included where the analyzer has source and type information.

Compiler diagnostics continue to use stderr and the existing `--diagnostics=json` format. A source that fails parsing or semantic analysis returns diagnostics and a nonzero exit code; the compiler does not return a partial language information response for that source yet.

The first protocol version does not expose expression type queries, scope ranges/parentage, member access resolution, or a full symbol graph for rename across independently checked workspace roots. Clients should use compiler identities only for entries present in the response and keep a documented fallback for unsupported requests. The C++ consumer API is `Analyzer::languageSymbols()` and `Analyzer::languageReferences()` in `compiler/semantic/Analyzer.hpp`; the JSON format is the stable process boundary and does not expose AST or `Symbol` internals.

## Version 2 additions

`--language-info=v2` returns protocol version 2 and declares `compatibleVersion: 1`. The version 1 fields retain their meaning. Version 2 adds:

- `scopes`: compiler scope IDs, parent IDs, source files, and source line bounds.
- `expressions`: resolved expression types and source ranges for expressions analyzed by the compiler. An unresolved type is represented as `unknown`.
- `ownerType` on member symbols and `role: "member"` on resolved member references.

The extension uses v2 scope and expression records for completion when it has a current compiler snapshot. It uses resolved member references for navigation and symbol operations. For incomplete or semantically invalid buffers, the compiler may not produce a language information response; syntax and the existing declaration index remain fallbacks. Scope boundaries reflect analyzed statement spans, so clients should treat them as compiler-provided visibility context rather than a lossless AST range API. The compiler does not yet expose a workspace-wide symbol graph or expected-expression context.
