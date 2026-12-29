# Z+ Showcase

Z+ Showcase is a deterministic support desk example with a small interactive menu. It demonstrates the current brace-based language syntax through ticket records, calculations, validation, collections, and reports.

## Run

From the repository root, use the checked-in compiler:

```powershell
.\bin\zp.exe check examples\zplus_showcase\main.zp
.\bin\zp.exe run examples\zplus_showcase\main.zp
.\bin\zp.exe build examples\zplus_showcase\main.zp -o $env:TEMP\zplus-showcase.exe
& (Join-Path $env:TEMP 'zplus-showcase.exe')
```

Choose `1` at the menu to run the full demonstration or `0` to exit. To exercise the four typed input forms, run `input_demo.zp` and enter a string, integer, number, and `true` or `false`. The closure example is a separate interpreter demo:

```powershell
.\bin\zp.exe run examples\zplus_showcase\input_demo.zp
.\bin\zp.exe run examples\zplus_showcase\closure_demo.zp
```

See [FEATURE_COVERAGE.md](FEATURE_COVERAGE.md) for what each file demonstrates and the verified backend results.

## Files

- [main.zp](main.zp) — entry point and integrated console showcase.
- [models.zh](models.zh) — ticket enum, record, generic box, and registry class.
- [analytics.zh](analytics.zh) — generic helpers and ticket calculations.
- [input_demo.zp](input_demo.zp) — typed input examples.
- [closure_demo.zp](closure_demo.zp) — closure example for the interpreter.

