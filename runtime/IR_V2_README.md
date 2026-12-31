# IR v2 Stack and C11 Runtime v2

This repository includes the independent, additive Phase 2 IR v2 stack (`src/ir2_*.emel`, 26 modules) alongside the hardened ISO C11 runtime headers (`runtime/emela_rt.h`, `runtime/emela_conc_rt.h`). The default Phase 1 IR pipeline (`src/ir_pipeline.emel`) remains unchanged until an explicit switch-over.

## Modules (`src/ir2_*.emel`, 26 files)

| Layer | Modules |
|---|---|
| M0–M2 (Core, Effects, Facts, Handlers, RC/Frame, Flatten, Pipeline) | `ir2_arena.emel`, `ir2_types.emel`, `ir2_cfg.emel`, `ir2_effects.emel`, `ir2_facts.emel`, `ir2_handlers.emel`, `ir2_rc_frame.emel`, `ir2_flatten.emel`, `ir2_pipeline.emel`, `ir2_all_tests.emel` |
| M3 (Layout, Materialize, Resource Verify) | `ir2_layout.emel`, `ir2_materialize.emel`, `ir2_resource_verify.emel`, `ir2_m3_full_tests.emel` |
| M4 (Machine & FlatArray SIMD) | `ir2_machine.emel`, `ir2_simd.emel`, `ir2_m4_tests.emel` |
| M5 (Core Lowering, Driver, C11 Outline) | `ir2_core_lower.emel`, `ir2_driver.emel`, `ir2_c11_outline.emel`, `ir2_m5_tests.emel` |
| Harvest & General C11 | `ir2_harvest.emel`, `ir2_general_lower.emel`, `ir2_general_c11.emel`, `ir2_harvest_tests.emel` |
| End-to-End | `ir2_complete_e2e_tests.emel` |

## C11 Runtime Headers (`runtime/`)

- `emela_rt.h`: Canonical SSO-24 representation (`0..23` inline, `24` heap `owner + offset`, `25..255` reserved niche aborting on Dup/Drop), 32-byte `Hdr` on 64-bit ABI (`_Static_assert`), `em_update` `shape == RECORD` guard, non-recursive Drop, `#if defined(EMELA_LEAK_CHECK) && EMELA_LEAK_CHECK`, and `#pragma STDC FP_CONTRACT OFF`.
- `emela_conc_rt.h`: §3 concurrency primitives (`EmTree` init/destroy, `LaunchState`, unbounded dynamic `OrderedNotes` separate from 10-cap `EmStarvationWaiters`, `HostTask`/`HostPin` with 32-bit/64-bit generation wrap, `Generator` close/natural-end sync, `LinearCont`).

## Key Boundaries

- RC/borrow operations in `emela_rt.h` are single-thread owned.
- `em_notify_unlock` callbacks must not re-enter `EmHost` APIs; `em_gen_end(0)` cleanup must not self-join or wait on a concurrent natural-end report for the same generator.
- Production duplicate-complete currently aborts in the standalone header prototype; full `LaunchUnwind` exit `101` handling belongs in runtime integration.
- `EmPipe` sibling cancellation relies on the caller delivering `EmLaunchStop` (immediately after callback return if waiting in join).
- `ILP32` layout (`Hdr` 20 B, SSO 24 B) is syntax-checked only; runtime execution has been verified on 64-bit macOS arm64 (Apple Clang 21 and GCC 16.2).

## Verification

```sh
bin/test asm
bin/test js
bin/test wasm
emela-owl --selfhost . --review --complexity --json
```
