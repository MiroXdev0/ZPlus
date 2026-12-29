# ZPBuild project system

ZPBuild reads `zproject.toml`, discovers the entry and reachable imports,
invokes `zp`, stages configured assets and required runtime files, and
propagates failures. Run `zpbuild` from a project directory or descendant;
`zbuild` is a compatibility executable.

Essential commands: `zpbuild init NAME`, `zpbuild templates`,
`zpbuild build [TARGET]`, `zpbuild plan [TARGET]`,
`zpbuild run [TARGET] [-- program-arguments]`, `zpbuild check [TARGET]`,
`zpbuild test`, `zpbuild clean`, `zpbuild rebuild`, and
`zpbuild cache info|verify|clean`. Other implemented commands include
`configure`, `info`, `targets`, `graph`, and `package`; see
[ZPBuild command reference](../../../docs/ZBUILD.md) for flags and details.
`zpm build`/`zpm test` delegate to this tool.

Minimal project layout:

- `[project]`: `name`, `version`, `entry`.
- `[build]`: `backend = "native"` or `"interpreter"`,
  `default_profile = "debug"` or `"release"`, `output`, `optimization = 0`,
  `jobs = 0`.
- `[compiler]`: optional compiler path, `warnings = true`.
- Entry is a `.zp` file; reusable imports are `.zh`.

The parser accepts a constrained TOML subset and rejects unknown keys. Check
the template/reference for exact syntax. Targets are executable, test, or
custom; custom targets run declared argv commands. Library output is not
implemented. Build target dependencies establish order but do not link
outputs together: each executable is compiled by a separate `zp` invocation.
The compiler emits one whole program per invocation and reachable imports
are discovered from its entry file.

Windows is the currently validated host for this checkout. Linux-specific
build-engine paths exist but must be validated on Linux separately; macOS
support is not claimed.

Native output targets the host. There is no cross-compile matrix; compiler
optimization/debug-symbol settings beyond currently accepted zero/false
values are rejected. Debug/Release profile differences organize outputs, not
compiler optimization. Caching is per target and tracks imported sources;
`--no-cache` bypasses it. Assets are staged separately.

Templates include Console and Empty for Windows/Linux, and Game/Desktop for
graphics where the platform allows. WebServer is marked unavailable because
there is no HTTP listener API for that template. See
[ZPBuild documentation](../../../docs/ZBUILD.md).
