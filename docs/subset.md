# The subset of Emela

What the self-hosted compiler accepts. Every accepted program is an Emela program with the same
meaning as under Stage-0, except for the differences at the end. The compiler rejects the rest with
an error (`Module:line:column: message`) and exit code 1. The subset is the same for every target.

## Declarations

- `import A.B` and `import A.B.{item, ..}`.
- `fn`, with any number of parameters, type parameters and single or multiple trait bounds
  (`[A: Bound1 + Bound2]`), optional return type (defaults to `-> ()`), and `fails E1 | E2`
  (including on `main`). `fails E` with a type parameter `E` stands for one error type, which the
  call gives (`Option.or_fail`).
- `uses` with what a function takes from its caller: `Args`, `Stdout`, `Stderr`, `Console`, or a type
  parameter `R` (`fn(A) -> B uses { R }`). `uses {}` is a function without effects. The caller has to
  be in a `with` that gives them, or to have them in its own `uses`. `main`, tests and trait methods
  cannot have a `uses` with a name in it.
- `trait` declarations (`[pub] trait Name [: Super1 + Super2] { ... }`) with `self` methods,
  associated functions, optional default bodies, supertraits (with cycle detection and transitive
  satisfaction), and `fails` / `uses` clauses.
- `impl` declarations (`impl Type[Params]: Trait { ... }`) with coherence checking (duplicate,
  orphan, `derive` collision, built-in auto-trait rejection for `Pure`/`Immediate`/`Capability`),
  supertrait verification, pattern parameters (also in the place of `self`), `fn name by expr`
  delegation (method references,
  capability operations, and function values with bare-`self` validation), and custom `Eq`, `Ord`,
  and `Show` implementations (including generic impls, propagated through `List`, `Option`, `Result`,
  tuples, `inspect`/`dbg`, and derived types).
- `type` (records) and `error` with named fields (with optional `@key("...")` field annotations,
  with or without `derive Show`), and `enum`, where fields may have no name and variants may carry
  `@tag("...")` annotations. `derive`, `pub` and `opaque`. Types and constructors have separate names.
- `derive` of `Eq`, `Ord` and `Show`, and of the traits of the library when the module imports them:
  `Encode`, `Decode` and `ObjectKey` of `Std.Dynamic`, and `Shaped` of `Std.Shape`.
- `const`, with optional type annotation (inferred and generalized for unannotated consts).
  Consts are lazily evaluated and memoized on first access, support forward references, reject
  unconditional dependency cycles at compile time (E2113), detect conditional recursive cycles at
  run time, and report nested defects with `while evaluating const A: while evaluating const B: ...`.
- Attributes: `@test` (0-parameter test functions with bodies; failing tests report failure and
  exit 1), `@intrinsic` (for `lib/`), `@doc(...)`, `@deprecated(...)`, `@internal`, field/variant
  `@key("...")` / `@tag("...")`, stacked `@external(...)` declarations, `@external type`,
  `pure fn` on an external declaration and synchronous `@export(js, ...)` functions.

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
- Structural and custom `Show` (`Show.show`, `#{...}`, `derive Show`, custom `impl Type: Show`),
  `inspect`, and `dbg` (writes `inspect` to stderr and returns its value; for types without `Show`,
  formats constructor fields structurally using `Show` for `Show` fields and `<fn>` for functions).
- Calls with positional and named arguments (`name:` too), `value.function(..)` (checking record
  fields, defining-module functions, and visible traits with ambiguity detection),
  `Trait.method(..)`, `Trait.assoc(..)`, and `|>` (including `x |> y.f(a)` and `x |> y.f`).
- Higher-order `fails` flow and polymorphism: function types `fn(T1, T2) -> R [fails E1 | E2 | {}]
  [uses {} | uses { R }]`, first-class failing functions, failing lambdas and local functions, polymorphic error
  propagation through higher-order functions (e.g. `List.map`), rigid hidden error-set soundness,
  and uniform indirect-call error propagation across all targets.
- `Record(field: v, ..base)` and `record.field`.
- `&& || !`.
- Blocks, bindings with patterns, local functions, `|x| body` and typed `|x: T| body`, `if`,
  `match` with `where` or `if`, `loop name(p: v) { .. }`, `fail`, `escape` (including wildcard `_ -> ...`
  and tail calls / `loop` self-calls in `escape` arm bodies while keeping the `escape` target
  non-tail), and `assert`.
- `with` of `Process`, `SystemArgs`, `SystemStdout`, `SystemStderr` and `SystemConsole`, and
  `args <- Args`, `out <- Stdout`, `err <- Stderr`, `console <- Console`.

## Patterns

`_`, names, integer (`Int`, `Int64`, `UInt`, `UInt64`, `UInt8`), String and const patterns,
constructors with positional or named fields and `..`, tuples, and lists with a rest. A `match` has
to cover every value.

## Library

`Bool`, `Eq`, `Float`, `Int`, `Int64`, `List`, `Option`, `Ord`, `Prelude`, `Result`, `Show`,
`String`, `UInt`, `UInt64`, `UInt8`, `Std.Array`, `Std.Bytes`, `Std.Cause`, `Std.Console`,
`Std.Duration`, `Std.Dynamic`, `Std.Dynamic.Number`, `Std.Dynamic.Presence`, `Std.Exit`, `Std.Fs`,
`Std.Instant`, `Std.Json`, `Std.Map`, `Std.Path`, `Std.Process`, `Std.Set` and `Std.Shape`, in `lib/`.
A module of `Std` is in a program only if something imports it.

Those of `Std` but `Std.Fs` are modules of the official library, with the public names that they have
in 0.29.2, except for `Cause.raise`, the standard input, and the handlers for tests (`TestConsole`,
`TestStdout`, ..). `Duration`, `Dynamic` with `Number` and `Presence`, `Instant`, `Json`, `Path`, `Set`
and `Shape` are the official files (Apache License 2.0, `lib/APACHE-LICENSE.txt`). The compiler makes
the body of `Exit.attempt` (`src/attempt.emel`).

`String.length`, `String.chars` and `String.split` with `""` go by grapheme clusters, by the rules and
the data of Unicode 17 (`lib/std/graphemes.emel`, `lib/UNICODE-LICENSE.txt`).

`Std.Fs` provides direct file I/O using native macOS ARM64, Linux ARM64, and Linux x86_64 syscalls
(and `node:fs` on `--target js`): `read_bytes`, `read_text`, `write_bytes`, `write_executable`,
`write_text`, `exists`, `is_dir`, `mkdir`, `mkdir_all`, `list_dir`, `remove`, and `is_linux`.
There is no file with a path that contains a NUL byte, and none can be made.
On `--target wasm` (both WASI modes), `Std.Fs` operations are stubbed and return `None` / `False`.

`Std.Process` additionally provides `program_path()` (`argv[0]`, on `--target js` the path of the script
as Node.js got it), `executable_path() -> Option[String]` and `run_program(command: List[String]) -> Int`.
None of them is in the official library.
`executable_path` gives the file that runs as an absolute path without links, whatever name started it.
On `--target js` that is the script, and `None` if it is not in a file or before Node.js 20.11. WASI always
gives `None`, and so does Linux without `/proc`. Linux puts ` (deleted)` after the path if the file is gone.
`run_program` runs the file named by the first argument without searching `PATH`, passes the
remaining arguments as they are, and waits. The child inherits the environment and standard input,
output and error. The result is the exit code or 128 plus the signal number. It is 127 if the
program cannot start, the list is empty or any argument contains a NUL byte. On WASI the arguments
are evaluated, but no program runs and the result is always 127. On `--target js` it is also 127 after a
signal that Node.js has no name for, and a script that is named without a `/` finds `./` before its name
in `$0`.

## Dependencies

A project (`Pome.toml`) can depend on others by the path of their source. The compiler does not
fetch them: `[replace]` of the project that is built has the directory of each, also of those that
only a dependency needs. The version does not matter.

```toml
[dependencies]
"github.com/Nyanziba/emath/linalg" = "v0.1.0"

[replace]
"github.com/Nyanziba/emath/linalg" = { path = "../.deps/emath/linalg" }
```

- `src/lib.emel` of a dependency is its root module, and the others are below it: `Linalg` and
  `Linalg.Matrix`. The name of the root is the last segment of the path (`linear-algebra` is
  `LinearAlgebra`, a major version such as `v2` does not count), the `module` in `[pome]` of the
  dependency, or the one that `{ version = "..", module = "Name" }` gives it. A module `Main` of a
  dependency cannot be imported.
- A module sees only what its own `Pome.toml` names. `test` also reads `test/` and
  `[dev-dependencies]`.
- `{ path = ".." }` in `[dependencies]` takes the modules of a directory by their own names, as if
  they were in the project. Only this compiler reads that.

A dependency may have declarations that this compiler cannot build: `effect`, `handler`, `layer`,
`suspend fn`, `@external`, and what uses them or a missing module. They are taken out of its module,
and the error comes only where the program reaches one:

```
error: Main:3:13: `Dep.now` cannot be used: Dep:6:23: there is no module `Std.Clock`
```

## Host boundaries

### JavaScript

`@external(js, "Math.abs")` resolves a global path and preserves the method receiver.
`@external(js, "./host.mjs", "read")` loads a named export. Relative paths start in the
declaring file's directory. Single-file builds copy the referenced files. Project builds
copy sibling assets so imports between them survive relocation.
For an output `DIR/NAME`, the compiler manages copies in `DIR/NAME.modules/` under
`emela_project/`, `emela_core/`, `emela_pomes/` and `emela_tests/`. It leaves identical copies untouched and updates
changed regular files. It refuses to write through links or replace directories or input
files. Keep hand-written files out of these copy directories. A project build rejects
outputs or remarks inside a source tree it copies and refuses overlapping copy directories.
For every target, no output replaces a file that an `@external(js, ..)` of the program or of a
dependency names, also if nothing uses the function. The files are compared, not their names, so
a link to one counts as well. All folders are made before anything is written. Where a link leads to
something only when one of them is there, this is found out after that, and the folder stays.
Dependency directories currently use the resolved module root as their name. Files outside
the source root may still depend on their original location.

`@export(js, "name")` creates a named export. The form `@export(js, "default", "name")`
adds a property to the default object. Importing the module leaves `main` idle. The launcher
calls it when the module is the entry. An export called while Emela is running throws a
`Defect`. Synchronous callbacks may call back into Emela. A callback failure exposes
`Symbol.for("emela.fail")` with the shown error followed by any notes, one per line.
Direct exports must have empty error and effect sets. They may use `dbg` and `SystemConsole`.
Synchronous host exceptions become defects. An imported library leaves the host's
process-wide exception handling alone.

When an executable uses the JS boundary, returning from `main` lets Node finish pending
work. A live interval keeps it running. Uncaught exceptions and unhandled rejections after
`main` returns leave its status unchanged. On a defect the launcher does as the official 0.30.0 one:
it prints the diagnostic at once, and ends with 101 when stderr has sent what the host had written
there. Microtasks and `nextTick` callbacks that the host had queued before run first, and a
`process.exit(code)` in one of them, or an `exit` listener, chooses another code. What the host had
written to stdout, and a slow reader has not taken yet, is lost with the official launcher. This one
waits for it, and by then it is too late for the host to choose the code with `process.exit`. Neither
`stdout` nor `stderr` is waited for when the host holds output back with `cork`, or when the host has
put another stream in the place of one of Node.js (so a corked or replaced `stderr` still ends
promptly with 101 without flushing held-back bytes, unlike the official launcher which can hang on it).

The boundary accepts the numeric primitives, Bool, String, Bytes, unit, host objects,
functions, and arrays of boundary values other than functions. Convert Option and records
in Emela, as in `tests/exits/host.emel`. The adapter checks unsigned ranges, normalizes
unpaired surrogates, reads holes as `undefined`, and recursively copies arrays. Bytes use
only the visible range of the Uint8Array. The internal byte string stores one code unit
per unsigned byte, so indexing, searching and ordering operate directly on UTF-8 bytes.
A typed buffer is used for repeated byte fills and at the host boundary. Internal array
updates use the shared mark, including the mark set on host inputs and outputs.

### WebAssembly

Default preview1 modules can import synchronous functions with
`@external(wasm, "module", "member")`. A single name chooses `env`. The embedder supplies
these imports. Int, UInt, UInt8 and Bool use i32, the 64-bit integers use i64, and Float
uses f64. Unit occupies no slot. String and Bytes arguments are borrowed (address, length)
pairs in the exported memory for the duration of the call. The host must leave them
unchanged. Object results, arrays and callbacks are unsupported. The legacy print hooks
remain built in.

`--wasi 0.3` selects the CLI component. It imports stdout, stderr, exit and, when needed,
environment for arguments. Each output has one stream, closed before the component
returns. It ignores later writes to a stream the host has closed. A missing main is a
successful no-op. A reachable user Wasm import or a user Wasm export is a build error.
HTTP service components, sockets, random, clocks and asynchronous Emela tasks are outside
this subset. The assembler input is `runtime/wasi_cli.wat.in`. Regenerate the checked-in
adapter with `bin/wasi-template --library PATH_TO_LIBWASMTIME` and check with `--check`
using libwasmtime 52. Ordinary builds use the embedded adapter.

### Exit status

On direct native targets and Node.js, a broken stdout pipe exits silently with status
141. A failed stderr write leaves the original exit status intact. A preview1 module
requests `proc_exit(141)` for a broken pipe. Node's WASI implementation accepts it.
Wasmtime 52 reports a closed preview1 pipe as IO and rejects exit codes above 125.
The WASI 0.3 stream rule above is different. Native C support remains limited to the
print hook, which checks String for U+0000 before writing.

## Left out

In the program itself: `effect`, `handler`, `layer`, other names in `uses`, `suspend` and fibers,
general C linking, `@entry` adapters, and `derive` rules inside `trait` bodies. Also
`x?`, `x!`, `ensure`, Float patterns, and `Record(field: v, ..base)` that changes a type parameter.

## Differences

- `uses` is not inferred: a function that takes the output, or calls one that does, has to say so. A
  local function without `uses` takes it from the `with` around it.
- A closure that has the output of a `with` can be called after the end of that `with`.
- Words that Emela keeps for later (`mod`, ..) can be names, and what is experimental in the library (the
  bits of a Float, in `Float` and `Std.Bytes`) needs no `[experimental]` in `Pome.toml`.
- A failed `assert` writes `defect: assertion failed`, without the expression and its values.
- A text with the character U+0000 is written to the output as it is, on every target. Native code of
  Emela ends with `defect: a string passed to C contains U+0000` there.
- A generic function cannot be used for types that are nested in each other more than 24 levels deep.
- In machine code and with `--target native`, recursion depth is limited by a stack of 1 GiB rather than the
  8 MiB system stack. On `--target js` and `--target wasm`, tail calls run in constant stack space and deep
  non-tail self-recursion is lowered to an explicit heap stack. This is not done for a function that can
  fail, or that has an `escape`, a `loop` or a closure that calls it: these end with an overflow of the
  stack of the engine if they go too deep, and so do functions that call each other.
