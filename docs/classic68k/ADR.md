# Phase 1 — Architecture Decision Record (ADR)

## Context

Run early classic Mac applications (initial target: a pure 68000 CODE-resource app for a 128K-era Mac) as a compatibility layer inside Behistun on Apple-silicon macOS, using Behistun's translated Mac OS X 10.6 PowerPC environment (`ppcx`, native arm64) as the host for Toolbox/framework calls where technically valid.

Not in scope: full Darling port, full hardware/ROM emulator, Rosetta, Linux, kernel modules, Intel-only APIs. Classicus patches are a reference only and are not copied.

## Options

**A. Native ARM64 68k engine calls into translated PPC 10.6 code through a Behistun bridge.**

A 68k CPU engine (Darling-derived/Moira-inspired, Behistun-owned code for the PoC pending Moira license review) runs the 68k application. Classic/runtime-owned traps (Memory Manager, Segment Loader, A5 world, low-memory globals) are served by the engine itself. Specific traps needing Toolbox/framework services forward through an explicit, bounds-checked memory/ABI bridge to translated PPC code via ppcx's existing `guest_call()`. The 68k engine is the driver; PPC is callee.

**B. PPC guest-side Classic shim invokes PPC framework routines; a native ARM64 68k engine enters/exits that guest through explicit trampolines.**

A Classic shim runs as translated PPC guest code inside ppcx and owns the classic runtime state. A native 68k engine runs the application and enters/exits the PPC guest through trampolines for framework calls. Control flow is inverted (PPC shim drives, 68k is callee).

**C. Unified shared guest memory: 68k engine uses ppcx's `g_mem` directly so 68k and PPC observe the same memory.**

A variant of A where the 68k engine's memory *is* a region of ppcx's 4 GB reservation, so PPC code can read 68k application memory directly at `g_mem + a`. Requires adapting the 68k engine to ppcx's big-endian ld/st accessors instead of Moira's flat host-pointer model (guest address == host address).

## Evaluation

| Criterion | A | B | C |
|---|---|---|---|
| 68k and PPC observe same big-endian guest memory / low-memory globals? | No (separate spaces; data marshaled across bridge) | No (separate spaces; marshaled) | Yes (same `g_mem` region) |
| Guest addresses in host code? | 68k: engine-internal uint32; PPC: `g_mem + a` (ppcx `GPTR`) | Same as A | `g_mem + a` for both |
| Registers / stack / A5 / exception state / return values preserved across transition? | 68k engine saves own state; ppcx `guest_call` saves PPC gpr/fpr/lr/pc; bridge marshal args | Same as A, plus trampoline save/restore | Same as A, but shared memory means no data marshaling needed |
| Callbacks from PPC framework code back into 68k? | Via routine-descriptor trampolines that enter the 68k engine | PPC shim calls 68k engine via trampoline | Same as A |
| Trap call pumps/reenters guest event loop safely? | Engine run loop polls host between instruction slices (Darling `CLASSIC_RUN_BUDGET` pattern); `cpu_run_until` nest depth guards reentrancy | Same | Same |
| Thread owning interpreter/JIT and framework objects? | One host thread: runs 68k engine; PPC calls via `guest_call` on same thread (ppcx `cpu_t` per pthread) | Same | Same |
| PPC call ABI (struct layout, alignment, Pascal/C, 32-bit pointers)? | ppcx already implements PPC ABI (runs real PPC apps); bridge follows PPC calling convention for args/returns | Same | Same |
| Runtime traps: Darling-owned vs translated 10.6 API? | Classic/runtime traps served by engine; framework traps (QuickDraw, events, etc.) forwarded to translated 10.6 via PPC bridge | Same | Same |
| Minimizes Darling Linux-specific infrastructure? | Yes: imports no kernel/Mach IPC/filesystem/process loader; only engine + classic runtime concepts adapted to ppcx | Yes | Yes |
| License/code-copying risk | Low for PoC: Behistun-owned minimal 68000 interpreter; Moira not copied until license verified | Low | Medium: adapting Moira to ppcx accessors requires copying/modifying GPL Moira (license unverified — submodule empty) |
| Memory model mismatch (Moira wants guest==host address; ppcx is `g_mem + a`) | Avoided for PoC (separate memory) | Avoided | Must be resolved (Moira modification or accessor adapter) |

### Findings from source inspection

- `ppcx/guest.c` `guest_call(cpu_t*, u32 fn, int n, const u32*)` already provides synchronous native→PPC calls: saves registers, passes args in r3–r10 / stack, sets `lr` to a return stub (`H_GRET`), `pc = fn`, `nest++`, runs `cpu_run_until(c, depth)`, restores registers, returns r3. **This is the existing internal API for invoking a translated PPC function — no new unbounded public interface needed.**
- `cpu_run_until(c, depth)` runs while `c->nest >= depth`; `nest` guards reentrancy. Signals delivered at top level only (`depth == 0`).
- Guest memory: one 4 GB reservation at `PPCX_MEMBASE` (0x200000000000); `g_mem + a`; big-endian via `ld32/st32` etc. (`ppcx.h`). `mem_mapped(a, len)` bounds-checks.
- `guest_sym(lib, sym)` looks up a loaded image's symbol by reading the Mach-O symbol table.
- `guest_scratch(n)` provides per-thread zeroed guest scratch memory.
- Moira submodule (`src/external/moira`) is **not checked out**; its license could not be verified from this checkout. Darling's CMakeLists describes Moira as MIT with a BSD-3-Clause SoftFloat component — **unverified pending human review**.
- Darling's `classic_run.c`, `classic_launch.h/.c`, `classic_image.h`, `classic_mem.h`, `classic_lm.h`, `classic_traps.c`, `trap-status.tsv` provide the design reference (trap table at 0x400/0xE00, vectors at 0, jump table, CODE segments, partition, A5 world, low-memory mirror). All GPL-3.0-only — design reference only, not copied.
- Classicus patterns worth emulating: per-component source dirs with a clear seam; one build script per component; `docs/COMPATIBILITY.md` matrix; env-knob trace mode; originals kept beside patched copies (rollback-conscious). Classicus patches not copied (10.4/10.5/10.6 Classic Environment, not presumed portable to Behistun's 10.6 frameworks).

## Decision

**Option A** is selected for the initial implementation.

Rationale:
- It matches the natural control flow of classic Mac applications: the application is 68k code (CODE 0) that runs first; traps dispatch from 68k. The 68k engine drives; PPC framework code is callee.
- It reuses ppcx's existing, tested `guest_call()` / `cpu_run_until()` boundary — no new translator redesign, no unbounded "run arbitrary guest code" interface.
- It keeps the 68k engine, translated PPC, and host-native ARM64 clearly separated, with an explicit bounds-checked bridge at the boundary (constraint 6).
- It avoids copying unverified-license Moira code for the PoC; a Behistun-owned minimal 68000 interpreter proves the boundary first. Moira integration is deferred to Phase 3 pending license review and a memory-model adapter.
- It minimizes Darling Linux-specific infrastructure: no kernel, Mach IPC, filesystem namespace, or Linux process loader.

Option C (unified shared memory) is the ideal end state for GUI apps (PPC QuickDraw needs to read 68k application memory directly), but it requires resolving the Moira/ppcx memory-model mismatch and is deferred. Option B inverts control flow unnaturally and adds trampoline complexity without benefit.

## Assumptions and unknowns

1. **Moira license unverified** — the `src/external/moira` submodule is empty; Moira is not copied. Phase 2 uses a Behistun-owned minimal 68000 interpreter. Phase 3 re-evaluates Moira after license confirmation and a memory-model adapter (`g_mem` base accessors).
2. **Shared 68k/PPC memory not available at PoC** — 68k and PPC have separate memory spaces; cross-boundary data is explicitly marshaled (copied). This is sufficient for the initial synthetic fixture (scalar args/return, no cross-memory pointers). Full GUI apps (Phase 5) need Option C or equivalent.
3. **ppcx `guest_call` is sufficient** for synchronous 68k→PPC calls. No evidence yet that it cannot safely reenter; this is what Phase 2 proves.
4. **Trap classification** follows Darling's `trap-status.tsv` model (classic / darling / todo / absent) but is Behistun-owned and machine-readable.
5. **24-bit addressing** for the initial profile (68000, 128K-era); A5 world, jump table, stack, partition, low-memory state are guest-runtime-owned.
6. **No GUI in Phase 4** — headless path; event pump documented as minimum working path.

## Files changed in this phase

None yet (ADR only). `docs/classic68k/RESEARCH.md` was created in Phase 0.

## Next step

Phase 2: build the proof of concept — synthetic PPC guest function + synthetic 68000 routine, 68k→PPC call and back with args/return, stack preservation, guest-memory read/write, big-endian representation, 24-bit/low-memory bounds assertions.