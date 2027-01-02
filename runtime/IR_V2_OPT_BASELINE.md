# IRv2 Optimization U00 Baseline

Recorded for execution unit U00 (Wave 0: regression baseline and test infrastructure).

- Branch / worktree: `opt/u00`, `/tmp/opencode/emelac-u00`
- Base commit: `1f2b856523302a4c3382afecba40748821ca07bb`
- Host: Linux 7.3.11-300.fc45.x86_64 x86_64
- Node.js: `v24.22.3`
- Wasmtime: `49.0.3 (f96eabaa1 2026-10-14)`
- U00 changes: new documentation only plus new test module
  `src/ir2_opt_template_tests.emel`; no existing implementation or test file was edited.

All commands were run from the worktree root.

## 1. Pre-U00 baseline (unmodified base commit)

### Stage 1/stage 2 bootstrap and comparison

```sh
mkdir -p build
node seed/emelac.mjs build . -o build/stage1
./build/stage1 build . -o build/stage2
cmp build/stage1 build/stage2
```

Observed: all commands exited 0; `cmp` printed nothing. Stage 1 and stage 2 were
bit-identical, SHA-256
`19af220ffef9d96be206bdcf4764b8c450607006f3b4b9bcad23199d377972cd`.

### Machine self-tests

```sh
./build/stage2 test . -o build/test-all
./build/test-all > build/baseline-machine.log 2>&1
```

Observed: build exited 0, test run exited 0. `1081` tests printed `... ok`, `0` failed.

### JavaScript self-tests

```sh
./build/stage2 test . --target js -o build/selftest.mjs
node build/selftest.mjs > build/baseline-js.log 2>&1
```

Observed: build exited 0, Node exited 0. `1081` tests printed `... ok`, `0` failed.

### WebAssembly self-tests

```sh
./build/stage2 test . --target wasm -o build/selftest.wasm
wasmtime run --dir=. build/selftest.wasm > build/baseline-wasm.log 2>&1
```

Observed: WASM build exited 0. `wasmtime` exited 1 with `1080` tests ok and one failure:

```text
Pome.direct_fs_roundtrip ... FAILED: defect: assertion failed
```

This is a pre-existing baseline failure, not caused by U00. The Wasm target intentionally
has no file system implementation: `src/wasm_codegen.emel:1757` states
`# Of Std.Fs: there are no files.` and all `Std.Fs` operations fall through to the
unit/no-op path. The test `Pome.direct_fs_roundtrip` in `src/pome.emel:790` uses
`Fs.mkdir_all`, `Fs.write_text`, `Fs.read_text`, `Fs.list_dir` and `Fs.remove`, so the
first assertion fails on Wasm. Re-running with additional WASI preopens
(`wasmtime run --dir=. --dir=/tmp ...` and `wasmtime run --dir=/ ...`) produced the same
failure, confirming it is the target's no-file-system behavior rather than a preopen
flag. The repository CI workflow runs machine and JS self-tests and does not run the WASM
self-test; the verification line in `runtime/IR_V2_README.md` includes the WASM self-test
but this failure predates U00.

### Self-host fixed point (stage 3/stage 4)

```sh
./build/stage2 build . -o build/stage3
./build/stage3 build . -o build/stage4
cmp build/stage3 build/stage4
```

Observed: both builds exited 0; `cmp` printed nothing. Stage 3 and stage 4 were
bit-identical to each other and to stages 1 and 2, SHA-256
`19af220ffef9d96be206bdcf4764b8c450607006f3b4b9bcad23199d377972cd`.

## 2. Post-U00 verification (with `src/ir2_opt_template_tests.emel` added)

Because the new test module is under `src/`, the compiler build output changes; the full
baseline was rerun on the final U00 tree.

### Stage 1/stage 2 bootstrap and comparison

```sh
node seed/emelac.mjs build . -o build/stage1
./build/stage1 build . -o build/stage2
cmp build/stage1 build/stage2
```

Observed: all commands exited 0. Bit-identical, SHA-256
`2f6667e88765f7d70fe2ce372cf2aad63c045674f2cfb9e8c22096a552cdfd5f`.

### Targeted new template tests (single file)

```sh
./build/stage2 test src/ir2_opt_template_tests.emel --lib lib -o build/test-U00-template
./build/test-U00-template
```

Observed: build and run exited 0:

```text
Main.opt_template_normal_rewrite ... ok
Main.opt_template_boundaries ... ok
Main.opt_template_rejections ... ok
Main.opt_template_tamper_rejection ... ok
Main.opt_template_determinism ... ok
```

### Per-unit full test command (`build/test-U00`)

```sh
./build/stage2 test . --lib lib -o build/test-U00
./build/test-U00 > build/test-U00.log 2>&1
```

Observed: build and run exited 0. `1086` tests ok (`1081` baseline + `5` new template
tests), `0` failed. All five new tests are reported as
`Ir2OptTemplateTests.opt_template_* ... ok`.

### Machine self-tests

```sh
./build/stage2 test . -o build/test-all
./build/test-all > build/test-all.log 2>&1
```

Observed: build exited 0, test run exited 0, `1086` tests ok, `0` failed.

### JavaScript self-tests

```sh
./build/stage2 test . --target js -o build/selftest.mjs
node build/selftest.mjs > build/selftest-js.log 2>&1
```

Observed: build exited 0, Node exited 0, `1086` tests ok, `0` failed.

### WebAssembly self-tests

```sh
./build/stage2 test . --target wasm -o build/selftest.wasm
wasmtime run --dir=. build/selftest.wasm > build/selftest-wasm.log 2>&1
```

Observed: build exited 0; `wasmtime` exited 1 with `1085` tests ok and the same
pre-existing failure:

```text
Pome.direct_fs_roundtrip ... FAILED: defect: assertion failed
```

All five new template tests pass on Wasm. The only failure is the pre-existing
no-filesystem target mismatch documented above.

### Self-host fixed point (stage 3/stage 4)

```sh
./build/stage2 build . -o build/stage3
./build/stage3 build . -o build/stage4
cmp build/stage3 build/stage4
cmp build/stage2 build/stage3
```

Observed: both builds exited 0; both `cmp` commands printed nothing; stages 1-4 all had
SHA-256 `2f6667e88765f7d70fe2ce372cf2aad63c045674f2cfb9e8c22096a552cdfd5f`.

## 3. Baseline summary

| Check | Pre-U00 | Post-U00 |
|---|---|---|
| Stage 1 == stage 2 | pass, SHA-256 `19af22...72cd` | pass, SHA-256 `2f6667...fd5f` |
| Machine self-tests | pass, 1081/1081 | pass, 1086/1086 |
| JavaScript self-tests | pass, 1081/1081 | pass, 1086/1086 |
| WASM self-tests | fail, 1080 ok + pre-existing `Pome.direct_fs_roundtrip` | fail, 1085 ok + same pre-existing failure |
| Stage 3 == stage 4 fixed point | pass, SHA-256 `19af22...72cd` | pass, SHA-256 `2f6667...fd5f` |
| New U00 template tests | n/a | pass (5/5 machine, JS and WASM; 5/5 single-file) |

Known baseline failure to track outside U00: WASM self-test failure in
`Pome.direct_fs_roundtrip` because the Wasm target has no `Std.Fs` implementation.
U00 did not modify that target or test.
