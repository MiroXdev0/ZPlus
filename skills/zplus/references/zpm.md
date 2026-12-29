# ZPM package manager

Use the separate `zpm` executable for packages; `zp` is the compiler and
`zpbuild` is the project builder. A package contains `zpm.json`, Z+ source,
and a `.zh` entry module. `zpm init [NAME]` creates a starter package and
`zproject.toml` without overwriting existing files.

Typical local workflow:

1. `zpm init my-app`
2. `zpm add ..\local-package` (or `zpm add name@constraint` for registry)
3. `zpm install` (`zpm install --locked` restores exact locked versions)
4. `zpm list`, `zpm build`, `zpm test`
5. `zpm remove package-name`

`zpm install PATH` and `zpm add PATH` accept a package directory or `.zpm`
archive. Registry dependencies support semver exact, comparison, caret, tilde,
and conjunction constraints. Local paths are filesystem-relative and not
portable. The lockfile records manifest hash, exact versions, and integrity.
Use `zpm update` to re-resolve declared registry dependencies;
`zpm pack [PACKAGE_DIRECTORY] [ARCHIVE.zpm]` writes the ZPM1 archive format
(not ZIP). `zpm cache info|clean` manages the global package cache. Registry
commands are `search`, `info`, `login`, `logout`, `publish`, `add`, `install`,
and `update`; publishing requires authentication and should never target a
production registry as a test.

The CLI has Windows and Linux paths; this checkout's package and registry
integration tests are Windows-validated. A ZPM archive is data, not a ZIP
archive, and installation does not execute package code.

A project imports an installed package by name, e.g.
`use "package-name" as package`. Package name resolves to its manifest's
`main` `.zh` module. ZPBuild resolves dependencies before build/check/test;
direct compiler module loading can resolve installed package imports too.

Packages use `zpm.json` dependencies, while build configuration belongs in
`zproject.toml`. Package scripts/hooks, ZIP input, foreign-language source,
and multiple installed versions of one package name are unsupported.
Downloads do not execute package code. Registry upload/download is limited
to 4 MiB. See [ZPM reference](../../../docs/ZPM.md) for manifest details,
cache paths, integrity, local package behavior, and registry rules.
