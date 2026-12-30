# The subset of Emela

What the self-hosted compiler accepts. Every accepted program is an Emela program with the same
meaning as under Stage-0, except for the differences at the end. The compiler rejects the rest with
an error (`Module:line:column: message`) and exit code 1. The subset is the same for every target.

## Declarations

- `import A.B` and `import A.B.{item, ..}`.
- `fn`, with type parameters and the bounds `Eq`, `Ord` and `Show`, optional return type (defaults
  to `-> ()`), `fails E1 | E2` (including on `main`), and optional `uses {}`. At most 8 parameters.
- `type` (records) and `error` with named fields (with or without `derive Show`), and `enum`,
  where the fields may have no name. `derive`, `pub` and `opaque`.
- `const`, with optional type annotation (inferred and generalized for unannotated consts).
  Consts are lazily evaluated and memoized on first access, support forward references, reject
  unconditional dependency cycles at compile time (E2113), detect conditional recursive cycles at
  run time, and report nested defects with `while evaluating const A: while evaluating const B: ...`.
- Attributes: `@test` (0-parameter test functions with bodies; failing tests report failure and
  exit 1), `@intrinsic` (for `lib/`), `@doc(...)`, `@deprecated(...)`, `@internal`, and stacked
  `@external(...)` declarations (strictly validating `@external(js, "console.log")` and
  `@external(c, ..., "emela_test_print")` print hooks with signature `fn(String) -> ()`).

## Expressions

- Full numeric types with type-directed literals and operators (`+ - * / %`, unary `-`,
  comparisons): `Int` (32-bit signed), `Int64` (64-bit signed), `UInt` (32-bit unsigned),
  `UInt64` (64-bit unsigned), `UInt8` (8-bit unsigned), and `Float` (IEEE-754 binary64).
  Integer literals support decimal, `0x` hex, `0b` binary, underscores `_`, and values up to
  `UInt64::MAX` (no octal; unary `-` is an operator so `-2147483648` is rejected in expressions
  per spec 2.4). Float literals require a decimal point (`1.0e10`, `1.5e-3`, `1_000.5`). `Float`
  derives `Eq` and `Show` (not `Ord`; `< <= > >=` work on concrete `Float` and `Float.compare`
  provides total ordering).
- `Bool`, `()`, tuples, lists and `[a, ..rest]`, `Option`, `Result`.
- Strings with escapes and `#{ }` interpolation (using `Show`), and `"""` strings without escapes
  or interpolation.
- Structural `Show` (`Show.show`, `#{...}`, `derive Show`), `inspect`, and `dbg` (writes `inspect`
  to stderr and returns its value) across all primitive and compound types.
- Calls with positional and named arguments (`name:` too), `value.function(..)` and `|>`.
- `Record(field: v, ..base)` and `record.field`.
- `&& || !`.
- Blocks, bindings with patterns, local functions, `|x| body` and typed `|x: T| body`, `if`,
  `match` with `where`, `loop name(p: v) { .. }`, `fail`, `escape` (including wildcard `_ -> ...`),
  and `assert`.
- `with` of `Process`, `SystemArgs`, `SystemStdout` and `SystemStderr`, and `args <- Args`,
  `out <- Stdout`, `err <- Stderr`.

## Patterns

`_`, names, integer (`Int`, `Int64`, `UInt`, `UInt64`, `UInt8`), String and const patterns,
constructors with positional or named fields and `..`, tuples, and lists with a rest. A `match` has
to cover every value.

## Library

`Bool`, `Eq`, `Float`, `Int`, `Int64`, `List`, `Option`, `Ord`, `Prelude`, `Result`, `Show`,
`String`, `UInt`, `UInt64`, `UInt8`, `Std.Array`, `Std.Bytes`, `Std.Fs`, `Std.Map` and
`Std.Process`, in `lib/`.

`Std.Fs` provides direct file I/O using native macOS ARM64, Linux ARM64, and Linux x86_64 syscalls
(and `node:fs` on `--target js`): `read_bytes`, `read_text`, `write_bytes`, `write_executable`,
`write_text`, `exists`, `is_dir`, `mkdir`, `mkdir_all`, `list_dir`, `remove`, and `is_linux`.
On `--target wasm` (WASI preview1), `Std.Fs` operations are stubbed and return `None` / `False`.

`Std.Process` additionally provides `program_path()` (`argv[0]`).

## Left out

User-defined `trait` and `impl`, `effect`, `handler`, `layer` and non-empty `uses`, `suspend` and
fibers, general FFI `@external` beyond the test print hook, and functions with `fails` as values or
as local functions.

## Differences

- A failed `assert` writes `defect: assertion failed`, without the expression and its values.
- On native targets, recursion depth is limited by a stack of 1 GiB rather than the 8 MiB system
  stack. On `--target js` and `--target wasm`, tail calls run in constant stack space and deep
  non-tail self-recursion is lowered to an explicit heap stack.
