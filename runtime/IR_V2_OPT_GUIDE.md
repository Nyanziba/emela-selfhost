# IRv2 Optimization Contract and Test Guide

This guide is the Wave 0 (U00) contract for every IRv2 optimization pass. It fixes the
mandatory contract comment, the mandatory test categories, and the per-unit test and
output naming commands. It does not change any existing pass or exit.

The runnable test template is `src/ir2_opt_template_tests.emel` (`Ir2OptTemplateTests`).
The recorded baseline is in `runtime/IR_V2_OPT_BASELINE.md`.

## 1. Mandatory contract comment for optimization passes

Every new optimization pass (and every distinct rewrite rule inside a pass module) must
have this comment next to its implementation. Copy the block and fill every field. A
TBD field is not an acceptable substitute for a precondition or a deopt condition.

```emel
# Rule ID: <stable id, for example U33.CSE.1>
# IR pattern: <the input IR shape this rule recognizes>
# Preconditions: <required static facts, dominance, versions, handler/state facts,
#   alias/guard facts, and proof status (only Proved is usable)>
# Postconditions: <the resulting IR shape, preserved semantics, and fact/version/audit
#   updates that must hold after the rewrite>
# Preserves:
#   - evaluation order: <call-by-value, left-to-right argument and effect order>
#   - defects: <presence, location and order of every possible defect>
#   - effects: <effect order and count, and with/use init and release order and count>
#   - releases: <with/use/finalizer/drop order on normal, failure and defect paths>
#   - suspension: <every suspension point and the values live before and after it>
#   - failures: <typed failure, cancellation, interrupt and exit paths and their order>
# Deopt conditions: <Unknown or Refuted proof, missing or stale fact, version mismatch,
#   budget exhausted, invalid layout/alias/guard, failed pre-check or failed
#   post-verification; return the original IR unchanged>
# Budget: <the bound, what counts against it, and the accounting rule; budget 0 means
#   no rewrite and the original IR is returned>
# Measures: <how Changed/Unchanged, deopt reason, counters, and audit/fact/version
#   state are reported so tests can assert them>
```

### Field rules

- **Rule ID** is stable and unique in the branch. Do not renumber an existing rule when a
  new rule is added.
- **IR pattern** must name the concrete IR nodes/fields and the condition that identifies
  the match, not merely a prose goal.
- **Preconditions** are static checks only. Runtime profiles, runtime self-modification
  and dynamic optimization decisions are not evidence.
- **Postconditions** include the fact/proof/version/audit obligations. A rewrite without
  updated audit state is incomplete.
- **Preserves** must address all six categories explicitly: evaluation order, defects,
  effects, releases, suspension and failures. If a category cannot be affected by the
  rule, say why instead of deleting the line.
- **Deopt conditions** are mandatory and total: any `Unknown`/`Refuted` proof, missing
  fact, stale version, tampered fact/plan, budget exhaustion or verification failure
  leaves the original IR in place.
- **Budget** is deterministic and finite. Budget zero always returns the input unchanged.
- **Measures** make the result observable to tests: changed/unchanged, deopt reason,
  counters, and fact/proof/version/audit updates.

## 2. Mandatory test categories

Each pass test module must contain at least one test for each category below. The
template module (`src/ir2_opt_template_tests.emel`) is a compilable and runnable model of
all five, including Unknown/Refuted proof distinction, preservation-category rejections,
forged/stale plan and invalid-postcondition tamper inputs, and observable deopt
reasons/counters/version updates.

| Category | What the test must prove |
|---|---|
| Normal | A valid `Proved` fact and matching version trigger the rewrite, and post-verification plus audit succeed. Assert the actual result and updated counters/versions, not just that no defect occurred. |
| Boundary | Zero/minimum budget, empty input, empty fact lists, minimum/maximum ids and versions (including overflow-adjacent values such as `2147483647`), and empty/one-element collections behave as specified. |
| Rejection | `Unknown`/`Refuted` proofs, missing facts, stale versions, forbidden effects, defects, releases, suspension, failures or unsupported shapes deopt and leave the original IR unchanged. Every preservation category is covered by at least one negative case where relevant to the pass. |
| Tamper | Duplicate fact/site/plan ids, dropped facts, changed versions, forged provenance, invalid postconditions and a forged or stale plan are rejected by audit/verification and keep the original IR. |
| Determinism | Repeating the same pass on the same input, and permuting independent facts or worklist order, produces exactly the same output, deopt reasons and counters. |

Tests must be able to detect a wrong implementation: assert concrete outputs and
preserved properties (order, counts, versions, fact state), and avoid tautologies such as
asserting only that a function returns without raising.

## 3. Per-unit test execution and output naming

Run commands from the root of the unit's worktree. Use the unit id in every output name so
parallel units never overwrite each other's binaries or logs. `--lib lib` is explicit here;
omitting it also works when the project root has `lib/`.

### Bootstrap and fixed point

```sh
mkdir -p build
node seed/emelac.mjs build . -o build/stage1
./build/stage1 build . -o build/stage2
cmp build/stage1 build/stage2

./build/stage2 build . -o build/stage3
./build/stage3 build . -o build/stage4
cmp build/stage3 build/stage4
```

Each worktree has its own `build/`, so `stage1` through `stage4` are already per-worktree.
If a unit wants separate stage binaries for a comparison, use
`build/stage1-<unit>` and `build/stage2-<unit>` consistently in the commands above.

### Full self-tests for a unit

Replace `<unit>` with the unit id (for example `U11` and `build/test-U11`).

```sh
# Machine (host) target
./build/stage2 test . --lib lib -o build/test-<unit>
./build/test-<unit> > build/test-<unit>.log 2>&1

# JavaScript target
./build/stage2 test . --lib lib --target js -o build/test-<unit>.mjs
node build/test-<unit>.mjs > build/test-<unit>.js.log 2>&1

# WebAssembly target, when wasmtime is available
./build/stage2 test . --lib lib --target wasm -o build/test-<unit>.wasm
wasmtime run --dir=. build/test-<unit>.wasm > build/test-<unit>.wasm.log 2>&1
```

The test runner prints `<Module>.<test> ... ok` for each passing test and exits non-zero
if any test fails. For quick pass/fail checks of only the new tests in the full log, use
the unit's actual module name, not the unit id. For U00 the template module is
`Ir2OptTemplateTests` (later units have their own module names, such as
`Ir2HandlerEvidence`):

```sh
# U00 example
grep 'Ir2OptTemplateTests' build/test-U00.log
grep 'FAILED' build/test-U00.log
```

### Single-file targeted test

A self-contained test module (only lib/prelude imports, no imports of other `src/`
modules) can be compiled and run directly by file path:

```sh
./build/stage2 test src/ir2_opt_template_tests.emel --lib lib -o build/test-U00-template
./build/test-U00-template
```

Tests that import sibling `src/` modules must use project mode (the `test . --lib lib`
commands above), because single-file mode only loads the standard library. The full
project run always collects and runs all `@test` functions, so single-file mode is an
optional fast path, not a replacement for the per-unit full run.

### Suggested unit workflow

1. Build `stage1` and `stage2`, then compare them.
2. Run the new unit test file directly if it is self-contained, or use project mode.
3. Run the full machine and JavaScript self-tests with `build/test-<unit>` names.
4. Run the WASM self-test if wasmtime is installed and record any pre-existing failure.
5. Run the `stage3`/`stage4` fixed-point comparison.
6. Record the exact commands, exit codes, counts and any pre-existing failures in the
   unit report or baseline document.
