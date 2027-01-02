# IR v2 Stack and C11 Runtime v2

This repository includes the independent, additive Phase 2 IR v2 stack (`src/ir2_*.emel`, 37 modules) alongside the hardened ISO C11 runtime headers (`runtime/emela_rt.h`, `runtime/emela_conc_rt.h`, `runtime/emela_cycle_gc.h`). The default Phase 1 IR pipeline (`src/ir_pipeline.emel`) remains unchanged until an explicit switch-over, except for one part that the compiler uses already: `IrPipeline` calls `Ir2LiveNeon`, which plans vector code for arm64 with `Ir2Simd` and `Ir2Machine`. This does not go through the exits below.

## Modules (`src/ir2_*.emel`, 34 files)

| Layer | Modules |
|---|---|
| M0–M2 (Core, Effects, Facts, Handlers, RC/Frame, Flatten, Pipeline) | `ir2_arena.emel`, `ir2_types.emel`, `ir2_cfg.emel`, `ir2_effects.emel`, `ir2_facts.emel`, `ir2_handlers.emel`, `ir2_rc_frame.emel`, `ir2_flatten.emel`, `ir2_pipeline.emel`, `ir2_all_tests.emel` |
| M3 (Layout, Materialize, Resource Verify) | `ir2_layout.emel`, `ir2_materialize.emel`, `ir2_resource_verify.emel`, `ir2_m3_full_tests.emel` |
| M4 (Machine & FlatArray SIMD) | `ir2_machine.emel`, `ir2_simd.emel`, `ir2_m4_tests.emel` |
| Live NEON Kernel | `ir2_live_neon.emel`, `ir2_live_neon_tests.emel` |
| M5 (Core Lowering, Driver, Exits, C11 Outline) | `ir2_core_lower.emel`, `ir2_driver.emel`, `ir2_js_exit.emel`, `ir2_c11_exit.emel`, `ir2_c11_outline.emel`, `ir2_machine_exit.emel`, `ir2_m5_tests.emel`, `ir2_exit_tests.emel` |
| Harvest & General C11 | `ir2_harvest.emel`, `ir2_general_lower.emel`, `ir2_general_c11.emel`, `ir2_harvest_tests.emel` |
| Optimization Plans (IR v2 only) | `ir2_handler_opt.emel`, `ir2_frame_opt.emel`, `ir2_layout_opt.emel` |
| End-to-End | `ir2_complete_e2e_tests.emel` |
| Cycle GC (Partial Mark-and-Sweep) | `ir2_cycle_gc.emel`, `ir2_cycle_gc_tests.emel` |

## Optimization Plans (IR v2 only)

Three pure, target-independent plan modules sit inside IR v2. They return conservative decisions and deopt on missing facts; none changes an exit or emits target code.

- `Ir2HandlerOpt`: inlines a known handler operation's effect summary, classifies continuation use (`Unused`, `TailOnce`, `Once`, `Multi`, `Unknown`), and plans direct-style calls, frame-free tail-resumption, state-to-SSA promotion, stack closures, shared multi-shot continuations, removal of pure unused operations, CSE and hoisting.
- `Ir2FrameOpt`: classifies each suspension-frame entry (`Keep`, `DropBeforeSuspend`, `Rematerialize`, `Omit`) from ownership, liveness, borrow, finalizer, view and rematerialization facts, and chooses `Stack`, `FiberFrame` or `HeapArena` placement with exported and cyclic values forced to the heap.
- `Ir2LayoutOpt`: chooses inline/unboxed array elements and byte sizes, consumes a niche tag for enum-like payloads, accepts scalar records by value, and chooses `NoRc`, `Counted` or `Cyclic` from layout, cycle capability, immutability and region ownership.

## Stages and Exits

`Ir2Driver` holds the stages that are the same whatever is made of a function at the end. What is made at the end is up to an exit, a module of its own, which calls the last stage that it needs and goes on from there. C and machine code never share a way out:

```text
Core -- value_stage --+--> Ir2JsExit                         types frozen
                      |
                      +-- resource_stage --+--> Ir2C11Exit       an outline of C code
                                           |
                                           +--> Ir2MachineExit   a machine, for the assemblers or for wasm
```

| Exit | Requests for fast paths that it takes | Where it adopts them | What it gives |
|---|---|---|---|
| `Ir2JsExit` | `Js` | `JsExit` | `Ir2Driver.Function` |
| `Ir2C11Exit` | `BackendC11` | `MachineOutline` for dense loops, `ResourcePreFreeze` for all others | `Result(function, outline)` |
| `Ir2MachineExit` | `DirectAsm` or `Wasm`, as its `Target` says | `ResourcePreFreeze` | `Result(function, machine)` |

- `Ir2Driver` knows none of the exits. An exit gives the stages a function, `point`, that says where it adopts the fast path of a request, or `None` if the request is for another exit.
- Each exit has its own `point`, its own last check (`verify`) and its own way to publish the function. The plan of the vector code (`Ir2Simd`) with its `TargetSpec` and the lifetimes of the buffers (`Ir2Machine`) are only for `Ir2MachineExit`, the outline of the C code (`Ir2C11Outline`) only for `Ir2C11Exit`.
- Where the evidence of a request comes from does not matter: it may be from a program for any target.
- An exit imports neither another exit nor a module that is only for another one, directly or through others. `ir2_exit_tests.emel` checks this on the files in `src/`, where the tests can read them.

## C11 Runtime Headers (`runtime/`)

- `emela_rt.h`: Canonical SSO-24 representation (`0..23` inline, `24` heap `owner + offset`, `25..255` reserved niche aborting on Dup/Drop), `RcShape` (`RECORD`, `FLAT`, `CYCLIC` — `em_dup`, `em_release`, `em_drop`, `em_record`, and `em_update` abort immediately on `CYCLIC` regardless of `rc`), 32-byte `Hdr` on 64-bit ABI (`_Static_assert`), `em_update` `shape == RECORD` guard, non-recursive Drop, `#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK`, and `#pragma STDC FP_CONTRACT OFF`.
- `emela_conc_rt.h`: §3 concurrency primitives (`EmTree` init/destroy, `LaunchState`, unbounded dynamic `OrderedNotes` separate from 10-cap `EmStarvationWaiters`, `HostTask`/`HostPin` with 32-bit/64-bit generation wrap, `Generator` close/natural-end sync, `LinearCont`).
- `emela_cycle_gc.h`: Clean-room strict C11 + POSIX.1-2008 Partial Mark-and-Sweep cycle collector (`EmCycleTypeDesc`, `em_cyc_alloc_typed`, per-node owning GC `EmCycleNode.owner`, non-reentrant `on_dispose` guard, O(1) `live_table` with backward-shift deletion, purple buffer, checked `mut_epoch`/`next_id`/teardown slot sums, CSR + `in_degree <= rc` snapshot validation, sync and concurrent snapshot-based trial-deletion + WCC partitioning, safepoint `mut_epoch`/`rc`/`borrows` validation). Acyclic-only units compiled via `Ir2C11Outline.emit_cycle_unit` reject GC control ops and omit `emela_cycle_gc.h` completely (zero overhead).

## Key Boundaries

- RC/borrow operations in `emela_rt.h` are single-thread owned.
- `emela_cycle_gc.h` requires `-std=c11`, POSIX.1-2008 (`-D_POSIX_C_SOURCE=200809L -pthread`), `<stdatomic.h>`, a 64-bit ABI, and all-bits-zero `NULL` representation. It emits `#error` when `CLOCK_MONOTONIC` is not defined after `<time.h>`.
- `EmCycleGC` is single-mutator owned and non-reentrant: `on_dispose` callbacks must not invoke any `em_cyc_*` API on the owning `EmCycleGC` (including `em_cyc_gc_init` on the currently disposing GC, across nested disposes or translation units; doing so aborts via `in_dispose` and a cross-TU thread-local `EmCycDisposeFrame` stack — weak definition on GCC/Clang, or `EMELA_CYCLE_GC_MULTI_TU` + single-TU `EMELA_CYCLE_GC_IMPLEMENTATION` on other ISO C11 toolchains). Internal purple helpers check re-entry and `owner == gc`; `em_cyc_purple_push` additionally rejects `dying` nodes, while `em_cyc_purple_remove` unlinks nodes already marked `dying` during teardown. Nodes must only be passed to the `EmCycleGC` instance that allocated them (`node->owner == gc`).
- `em_cyc_collect_sync` collects only the current purple buffer and does not wait for an in-flight async worker job. `em_cyc_begin_async` returns `false` if the worker is not started, a job is already in flight, or the purple buffer is empty.
- Collector lifecycle: `em_cyc_gc_init` -> optional `em_cyc_start_worker` -> release all local handles and end all active borrows -> `em_cyc_gc_destroy` (stops worker, commits any in-flight job, drains remaining purple candidates, and aborts if `live_len != 0`).
- Generated `em_unit_<name>` functions use prefix-disjoint `em_unit_` (function) and `em_desc_unit_` (descriptor) namespaces to avoid C/POSIX/runtime symbol collisions and inter-unit descriptor collisions (so no pair of valid unit names can collide). Cyclic `em_unit_<name>(EmCycleGC *gc)` returns cumulative `gc->stats.nodes_collected`; acyclic `em_unit_<name>(void)` always returns `0`.
- `EMELA_LEAK_CHECK=1`'s `static _Atomic size_t em_live` counter in `emela_rt.h` is per-translation-unit; for cross-TU allocation/teardown, keep allocation and teardown in the same translation unit or compile with `EMELA_LEAK_CHECK=0`.
- `Ir2CycleGc.classify` reports pure type-graph `cyclic_fields` (e.g., `List[Mut]` has `can_form_cycle = False, cyclic_fields = 1`), while `Ir2Layout.cycle_valid` rejects lowering acyclic `RECORD` layouts with `cyclic_fields > 0` until a GC-aware wrapper representation is added. `OpaqueHost` back-edges to Emela types must be declared in `fields`.
- `em_notify_unlock` callbacks must not re-enter `EmHost` APIs; `em_gen_end(0)` cleanup must not self-join or wait on a concurrent natural-end report for the same generator.
- Production duplicate-complete currently aborts in the standalone header prototype; full `LaunchUnwind` exit `101` handling belongs in runtime integration.
- `EmPipe` sibling cancellation relies on the caller delivering `EmLaunchStop` (immediately after callback return if waiting in join).
- `ILP32` layout (`Hdr` 20 B, SSO 24 B) is syntax-checked only; runtime execution has been verified on 64-bit macOS arm64 (Apple Clang 21 and GCC 16.2).

## Verification

```sh
./build/stage2 test . --lib lib -o build/selftest && ./build/selftest
./build/stage2 test . --lib lib --target js -o build/selftest.mjs && node build/selftest.mjs
./build/stage2 test . --lib lib --target wasm -o build/selftest.wasm && wasmtime run --dir=. build/selftest.wasm
./bin/conformance ./build/stage2 build/no-stage-0
emela-owl --selfhost . --review --complexity --json
```
