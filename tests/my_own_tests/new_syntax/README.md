# Tiny language interpreter written in Z+

`mini_lang.zp` owns the command-line entry point and file I/O. It calls
`runMiniProgram` from `mini_lang_core.zh`, which keeps the interpreter
implementation private behind a small module API. The interpreter class is
organized into lexing, parsing, expression evaluation, and statement
execution; its parser builds an indexed AST.

Supported syntax:

- `let name = expression` and reassignment with `name = expression`
- Integer literals, variables, parentheses, unary `+`/`-`, and `+ - * /`
- Numeric comparisons: `<`, `<=`, `>`, `>=`, `==`, `!=`
- `if expression { ... }` with optional `else { ... }`
- `while expression { ... }`
- `print("text")` and `print(expression)`

Conditions treat nonzero numbers as true. Strings are currently supported as
direct string literals to `print`; there are no string variables, comments,
decimal literals, or escape sequences yet. Parser and runtime errors are
reported with an `Error:` prefix.

Run it from this directory with `zp run mini_lang.zp`; it prompts for a
program path. Press Enter to run `example.tiny`. You can also pass a path
directly with `zp run mini_lang.zp -- another-program.tiny`. Paths are
relative to the current working directory.
