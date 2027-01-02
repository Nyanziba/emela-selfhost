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
  be in a `with` that gives them, or have them in its own `uses`. When a function omits `uses`,
  the compiler infers its process effects from resolved references, including recursive groups.
  `main`, tests and trait methods must handle the effects they use.
- User effects with type parameters, their aliases and labels, static handlers, `dyn handler` with
  `provide`, and layers. The compiler checks operation results and typed failures in the
  handlers. It infers requirements of top-level functions through calls, including recursive
  groups. An item without a name provides its effect to the body. A named item only binds the
  capability. Later providers override earlier ones. Initializers run in dependency order.
  The compiler closes handlers in reverse order after a result, a typed error or a defect.
  An applied effect such as `Box[Int]` can be used alongside `Box[String]`. A label can fix
  the arguments of an effect, and a callback can receive the dictionaries in its declared
  `uses` clause at the call site. A callback with `uses {}` cannot capture a scoped handler.
- Postfix `!` on `Option` and `Result`, `?` to catch `Option.Missing` and `?T?` to catch just
  the error T. A plain `?` needs a concrete `Option.Missing` in the operand's error set.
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
  `@key("...")` / `@tag("...")`, and stacked `@external(...)` declarations (including contextual
  `pure fn` on `@external`). JS can call global functions with supported scalar arguments
  and results, for example `@external(js, "Math.abs")`. The test print hooks work on
  C and WASM. JS and native builds can import local host modules, including
  `@external` bindings declared as `suspend fn`. Unsupported bindings are rejected
  on use during emission.
- Cooperative tasks use a common Emela scheduler. The host bridges for JS and
  native support suspended callbacks, cancellation, nested releases and
  exhaustion. See [the host tests](../tests/host/async.mjs).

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
- `ensure` conditions, including a pattern and `where`, with an `instead` block.
- Synchronous `for` over a producer, including nested loops and `break`.
- Markup in `.emelx` documents, including fragments, lazy children and interpolation.
- Top-level functions accepting callbacks with declared user effects. Each invocation
  supplies the dictionary of the enclosing handler. The checker also tracks the
  transitive error set through direct calls and `escape`.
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
`Std.Instant`, `Std.Json`, `Std.Map`, `Std.Path`, `Std.Process`, `Std.Set`, `Std.Shape`, `Std.Clock`,
`Std.Env`, `Std.FileSystem`, `Std.State`, `Std.Generator`, `Std.Seq`, `Std.Queue`,
`Std.Semaphore` and `Std.Task`, in `lib/`. `Std.Seq` uses the generator protocol for
transformations, short-circuit consumers and folds. A `for` loop opens a producer and
closes it on normal exit, `break` or failure. The compiler loads the protocol even
when a lambda provides the producer without an import. Tasks share a cooperative
scheduler. A task uses the group's surrounding handlers, and a background group drains
before those handlers close. Multiple joins return the same value.

`Std.State` supports named cells, `get`, `set` and `update`, and unnamed state through
`st <- State[T]` and `State.run`. An alias resolves when its operation is called, while a named item keeps its
own cell. `Std.FileSystem` supplies `SystemFileSystem` with `Process`, and `TestFileSystem` uses
only `State[TestFiles]`. `Std.Clock` provides `SystemClock` (synchronous wait) and `TestClock`
using `State[Instant]`. The test handlers do not use host storage or the wall clock. WASI
modules use the preview 1 `clock_time_get` and `poll_oneoff` imports.

`Exit.attempt` catches errors and defects. `Cause.raise` propagates the original payload.
A child failure during cleanup adds a note to that occurrence of the error. Raising the
same value elsewhere does not reuse another task's notes. The test handlers include
`TestConsole`, `TestStdin`, `TestStdout` and `TestStderr`.

Library coverage varies by module. `Duration`, `Dynamic` with `Number` and `Presence`, `Instant`, `Json`, `Path`, `Set`
and `Shape` are the official files (Apache License 2.0, `lib/APACHE-LICENSE.txt`). The compiler makes
the body of `Exit.attempt` (`src/attempt.emel`).

`String.length`, `String.chars` and `String.split` with `""` go by grapheme clusters, by the rules and
the data of Unicode 17 (`lib/std/graphemes.emel`, `lib/UNICODE-LICENSE.txt`).

`Std.Fs` provides direct file I/O using native macOS ARM64, Linux ARM64, and Linux x86_64 syscalls
(and `node:fs` on `--target js`): `read_bytes`, `read_text`, `write_bytes`, `write_executable`,
`write_text`, `exists`, `is_dir`, `mkdir`, `mkdir_all`, `list_dir`, `remove`, and `is_linux`.
There is no file with a path that contains a NUL byte, and none can be made.
On `--target wasm` (WASI preview1), `Std.Fs` operations are stubbed and return `None` / `False`.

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

The same module supplies three operations for tools. `read_stdin() -> Option[Bytes]`
returns after one successful read, with empty bytes at EOF or `None` on error. It does
not decode the chunk because a UTF-8 character can span reads. `variable(name)` returns
`Some("")` for an empty environment variable and `None` for a missing name or non-UTF-8
value. `working_directory()` asks the operating system for the directory. On WASI these
three operations currently return `None`. They are extensions of this compiler's library.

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

A dependency may have declarations that this compiler cannot build, including bindings for a different target or functions that use a missing module. They are taken out of its module,
and the error comes only where the program reaches one:

```
error: Main:3:13: `Dep.fetch` cannot be used: Dep:6:23: there is no module `Std.Http`
```

## Left out

In the program itself: generic user-defined operations, arbitrary nested effect sets,
full C and WASM FFI, and `derive` rules inside `trait` bodies. Also
Float patterns, and `Record(field: v, ..base)` that changes a type parameter.

## Differences

- A closure that has the output of a `with` can be called after the end of that `with`.
  User effects of local functions and lambdas are captured at creation. The self-hosted
  checker does not yet enforce all lifetime, identity and visibility restrictions of a
  capability. It is not a substitute for the reference checker in those cases.
- Standalone `emelac` does not enforce the `[experimental]` feature gate for float bits.
- A failed `assert` writes `defect: assertion failed`, without the expression and its values.
- A generic function cannot be used for types that are nested in each other more than 24 levels deep.
- In machine code and with `--target native`, recursion depth is limited by a stack of 1 GiB rather than the
  8 MiB system stack. On `--target js` and `--target wasm`, tail calls run in constant stack space and deep
  non-tail self-recursion is lowered to an explicit heap stack. This is not done for a function that can
  fail, or that has an `escape`, a `loop` or a closure that calls it: these end with an overflow of the
  stack of the engine if they go too deep, and so do functions that call each other.
