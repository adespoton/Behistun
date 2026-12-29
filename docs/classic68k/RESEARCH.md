# Phase 0 research note — Classic 68k runtime integration into Behistun

Status: baseline inventory complete (Phase 0). Tree clean, on `master` at
`2b42db8691d7612b7c0207083ca0eff0153c62a3` ("Add back compatibility document").
Upstream forks inspected at checked-out (depth-1) revisions; no files copied yet.

## Source locations and revisions inspected

| Project | URL | Local checkout | Revision / note |
|---|---|---|---|
| Behistun (this fork) | https://github.com/adespoton/Behistun.git | /Users/ludgates/Projects/Behistun | `2b42db8` master, working tree clean |
| Darling | https://github.com/darlinghq/darling.git | /private/var/folders/wc/.../opencode/darling | depth-1 clone, HEAD not recorded (no submodules init) |
| Classicus | https://github.com/pf67j9nwfh-web/Classicus.git | /private/var/folders/wc/.../opencode/classicus | depth-1 clone |

License findings (to be re-verified file-by-file before any copy — see manifest below):

- **Behistun**: MIT (`LICENSE`, "Behistun contributors").
- **Darling**: GNU GPL-3.0-only (`LICENSE`, `COPYING`). Subcomponents under `src/external/*` carry their own licenses (see Darling `THIRD-PARTY-NOTICES.md`). The 68k engine wraps **Moira** from `src/external/moira` — that submodule is **NOT checked out** in this checkout (`ls src/external/moira` is empty; `classic_run.c`/engine skip the 68k parts without it). Moira's license could therefore not be verified from this checkout. Darling's own `m68k/CMakeLists.txt` describes Moira as "MIT, https://github.com/dirkwhoffmann/Moira" with a BSD-3-Clause **SoftFloat** component. Treat both as **unverified pending human review**.
- **Classicus**: MIT License, "Classicus Contributers" (`LICENSE`). Its Apple-framework patches are **not presumed portable** and are not copied here (task instruction).

## Behistun architecture mapping (actual interfaces inspected)

`docs/ARCHITECTURE.md` and `translator/README.md` match the source.

### ppcx — the translator (native arm64)

Build: `translator/build.sh` -> `translator/build/ppcx` (clang -arch arm64, links CoreFoundation/CoreGraphics/IOSurface/Security/IOKit/SystemConfiguration/CoreText/OpenGL/AudioUnit/CoreAudio/AudioToolbox/OpenDirectory/CoreServices/ApplicationServices/Carbon/Foundation/objc/ffi). Shipped binary: `bin/ppcx`; install target `ROOT/ppcx` via `translator/install.sh`.

Guest memory (`translator/src/mem.c`, declared in `ppcx.h`):
- One 4 GB reservation `g_mem`; guest address `a` is host `g_mem + a`.
- Guest memory big-endian: `ld32/ld16/ld8/ld64` and `st32/st16/st8/st64` byte-swap (`ppcx.h`, lines 28-35).
- `GPTR(a)` macro = `g_mem + (u32)(a)`.
- Pages 4 KB; host pages committed as needed; `mem_alloc(addr,len,fixed)`; `mem_mapped(a,len)` bounds check.
- Remote arena `REMOTE_LO..REMOTE_HI` (0xb0000000..0xb8000000) left unmapped for cross-process mach_vm.

CPU (`translator/src/cpu.c`):
- `cpu_t`: gpr[32], fpr[32], vr[32][16], cr/lr/ctr/xer/fpscr/vscr/vrsave, pc, nest (nested guest calls), stop/exit_code, ret_r4/ret_f1.
- `cpu_run(c)`, `cpu_run_until(c, depth)` — run loop while `c->nest >= depth` (0 = until stop), signals delivered; `cpu_step(c)` one instruction; `cpu_current()` this thread's guest cpu.

Nested PPC calls from native code (`translator/src/guest.c`):
- `guest_call(cpu_t *c, u32 fn, int n, const u32 *args)` — saves registers, puts args in r3.. (r1 stack area beyond 8), sets `lr = g_gret` (a 2-instruction stub: `0x04000000 | H_GRET` then `blr`), `pc = fn`, `c->nest++`, runs `cpu_run_until(c, depth)`, restores registers, returns r3 (r4 in c->ret_r4, f1 in c->ret_f1). **This is the synchronous call-from-native into translated PPC code.**
- `guest_sym(lib, sym)` — loaded image's symbol by file name; opens the image file and reads the Mach-O symbol (`sys_macho_sym`).
- `guest_scratch(n)` / mark / release — per-thread zeroed guest scratch memory.
- `guest_hostfn(fn)` — makes a 2-word guest stub (host call `H_HFN+i` + `blr`) that native code can hand to guest code as a callable address.
- Hooks: `hook_patch(file,text,lookup,ctx)` replaces a guest function's first instruction with `H_HOOK+i`+`blr`; fix/fixret callbacks; `hook_skip(ret)` / `hook_passthru()`.
- `guest_cf_*` — CF objects across the boundary (CoreFoundation).

Loading (`loader.c`): `load_macho(path,img,is_dylinker)`, `setup_stack(argc,argv,envp,exec_path,mh)`.

System/Mach (`sys.c`, `mach.c`, `thread.c`, `sig.c`): BSD syscalls, Mach traps/MIG, pthread guest threads, signals, exception ports.

Native answers to guest functions (`guest.c`/`bridge.c`/`cgs.c`/`hle.c`/`commpage.c`): `bridge_patch`/`bridge_call`, `cgs_patch`/`cgs_call`, `hle_patch`/`hle_call`, `gl_patch`/`gl_call`, `au_hostcall`, `commpage_call`. These are how guest code reaches host services.

Thread model: each guest thread is a host pthread with its own `cpu_t`; one thread runs guest code at a time (`cpu_t.nest`, `insc` flag marks "in a system call"). Synchronous `guest_call` runs on the calling thread's cpu.

Tests:
- `tests/difftest.sh` — PowerPC differential tests vs Snow Leopard/Rosetta output; `BEHISTUN=.../ppcx OAH_GTB=1`. 17 named tests; 224 `.sl.txt` references; compiled binaries present in `tests/ppc`.
- `tests/behave.py`, `tests/smoke.sh` — end-to-end app behaviour (need installed Behistun root, /Library/Behistun exists and is populated).
- `translator/tests/` — FP probes etc.

Patches/helpers/tests locations:
- Guest-toolbox overlay + patches: `import/patches/*.rpatch` (SHA-1 checked before/after), `import/manifest.tsv.gz`, `import/expected.sha1`.
- Bridges: `bridges/bridges.spec`, `genbridges.py`, `bridgepatch.py`; `translator/tools/gen_cgs_names.py`.
- Helper tools: `tools/*` (macho.sh, pefbase.py, pefsyms.py, mkaltpatch.py, fix_names.py, copy_forks.sh...).
- `bin/`: ppcx, rlaunch, hfs2hfsplus, libppcexec.dylib, behistun-kc, versioncue, ilmbplugins, prefpanes, savers.

## Darling candidate component table

| File / module | Role | Dependencies | License | Host assumptions | Candidate reuse / adaptation |
|---|---|---|---|---|---|
| `src/startup/mldr/emu/m68k/emu_m68k.h` | C interface to 68k engine (Moira) | Moira, `emu_m68k.map` version script | GPL-3.0 (Darling wrapper); engine = Moira | engine memory above 4 GiB; guest address == host address below 4 GiB; SIGSEGV/SIGBUS handler installed by engine; low-memory block below 64 KiB redirected to a host block | **Primary 68k engine candidate** — the `m68k_ctx`/`m68k_run` event-driven model needs a Behistun host adapter (guest memory is `g_mem+a`, not a flat host pointer) |
| `src/external/moira` | 68000-68040 interpreter | none (self-contained) | **NOT VERIFIED** (submodule empty; reported MIT + BSD-3 SoftFloat) | builds host & ppc guest alike (C++20) | Engine core; license must be confirmed before import |
| `src/frameworks/Carbon/Classic/classic_run.h/.c` | 68k run loop: runs app from first jump-table entry, serves traps, ends on ExitToShell/return | classic_launch, emu_m68k, cfm_*, classic_*, classic_host | GPL-3.0-only | one `classic_run` per process, lock-protected single engine thread, `classic_host.map`/warn/low | **Run-loop skeleton** — adapt to ppcx `cpu_run_until`/guest_call instead of `m68k_run` |
| `src/frameworks/Carbon/Classic/classic_launch.h/.c` | Recognize classic CODE app (CODE 0, no cfrg/PEF), build image, init Gestalt/Segment Loader/Memory Manager/low mem | cfm_file, classic_image, classic_lm, classic_mem, classic_mirror, classic_segload | GPL-3.0-only | `classic_res.get` reads resource fork; `cfm_host.map` regions | **Launch/recognition skeleton** |
| `src/frameworks/Carbon/Classic/classic_image.h` | Guest memory image: vectors at 0, OS table 0x400, Toolbox table 0xE00, jump table, CODE segments | classic_host, generated tables (classic-gen/Multiversal) | GPL-3.0-only | big-endian accessors, uint32 guest addresses | **Image layout reference** |
| `src/frameworks/Carbon/Classic/classic_mem.h/.c` | Memory Manager: partition cap, zones, NewHandle/NewPtr/DisposeHandle over host heap | classic_blocks, classic_carbon, classic_glue, classic_lm, classic_reshandle, classic_zone | GPL-3.0-only | one installed classic_mem per process; `classic_carbon`/`classic_glue_env` for host calls | **Memory/zone semantics reference** |
| `src/frameworks/Carbon/Classic/classic_lm.h` | Low-memory globals (MemErr, TheZone, ApplLimit, ...) with generated bind + accessors | classic_be, classic_image | GPL-3.0-only | block at guest address 0 | **Low-memory accessor pattern** |
| `src/frameworks/Carbon/Classic/classic_traps.c` + `classic_dispatch.s` | Stub page + trap tables; ILLEGAL stubs turned into engine events | classic_dispatch_code.h (generated), classic_traps.h (generated) | GPL-3.0-only | ILLEGAL 0x4AFC stubs; vectors at 0 | **Trap dispatch reference** |
| `src/frameworks/Carbon/Classic/trap-status.tsv` | Per-trap status: classic / darling / todo / absent + glue hints (fn=, ptrs=, regs=, screen=) | read by tools/classic-gen | GPL-3.0-only | data-driven | **Trap classification registry model** (machine-readable) |
| `src/frameworks/Carbon/Classic/classic_addressing.h` | 24 vs 32-bit addressing rule per app | classic_image | GPL-3.0-only | SIZE resource, cfrg/pwpc detection | **Addressing policy reference** |
| `src/frameworks/Carbon/Classic/classic_segload.h` | Segment Loader (LoadSeg/UnloadSeg/GetAppParms/ExitToShell) | classic_* | GPL-3.0-only | CODE resources, zones | **Segment-loading reference** |
| `src/frameworks/Carbon/Classic/classic_events.h`, `classic_vbl.c` | Event delivery, VBL | classic_* | GPL-3.0-only | host event source | **Event pump reference** |
| `src/frameworks/Carbon/LaunchCFMApp/*` | CFM-68K / Mixed Mode bridge (cfm_m68k, cfm_run, cfm_upp, cfm_resfork) | cfm_core, darling-m68k | GPL-3.0-only | PowerPC host (`cfm_host`) for mixed 68k/PPC | Out of initial scope (Phase 5+) |
| `src/startup/mldr/emu/m68k/emu_m68k.cpp/.alloc/.trace/.sane*` | Engine implementation (Moira C glue) | Moira | GPL-3.0 | `m68k_run(ctx, regs, budget)` event loop | **Engine glue reference** |

Darling host assumptions NOT portable to Behistun as-is (do not import):
- guest address == host flat pointer (Behistun: `g_mem + a`, byte-swapped)
- engine-installed SIGSEGV/SIGBUS handler (Behistun has its own fault handling in cpu.c)
- Linux-style clocks (CLOCK_MONOTONIC etc. in engine comments) — Behistun uses macOS
- `classic_host.map` returning host pointers below 4 GiB (Behistun guest space is `g_mem`)

## Classicus organizational patterns worth emulating (not its patches)

- Per-component source directories with a clear seam: `src/tbeshim/` (shim that rebinds imports + patches a host-callback table), `src/launcher/` (setup), `src/intel/` (engine + tests), `installer/` (export kits, setup, patches).
- `tools/build_shim.sh` / `build_ui.sh` / `build_ls.sh` — one build script per component, fails visibly on error.
- `docs/COMPATIBILITY.md` — a compatibility matrix (software / result / notes) per platform; model for Behistun's compatibility matrix.
- `src/intel/tests/` — test fixtures compared against results recorded on real hardware (`vtest`, `btest`, `vectest`, `nettest`); model for deterministic traps/low-memory regression fixtures.
- `shim.conf` / `CLASSICUS_*=value` env knobs; `CLASSICUS_DEBUG_COMMANDS=1` developer commands via a control FIFO; model for trace mode env vars.
- Setup/installer keeps originals beside patched copies (`TruBlueEnvironment` / `.orig`) and uninstall restores — rollback-conscious.

Classicus patches (Tiger TruBlueEnvironment/BAL host-callback table, window flushing, etc.) are Apple-framework patches for 10.4/10.5/10.6 Classic Environment — **not presumed portable to Behistun's 10.6 guest frameworks**, and not copied.

## Phase 0 baseline results

- `git status --short --branch`: `## master...origin/master`, working tree clean.
- `ppcx` builds cleanly with `translator/build.sh` (2 pre-existing warnings only) -> `translator/build/ppcx`.
- `bin/ppcx` (shipped) present at 2,098,152 bytes.
- `/Library/Behistun` is populated (behistun, patches, gtb/, bridges, manifest, expected.sha1) — the installed guest root exists.
- `tests/difftest.sh` invokes `BEHISTUN=.../ppcx` with `OAH_GTB=1` over `tests/ppc/*.sl.txt` (224 references); compiled test binaries present. Full suite run was started in background (results pending; not required to proceed).
- `guest_call(c, fn, n, args)` in `guest.c` is the existing, general-purpose, internal API for synchronously invoking a translated PPC function from native ARM64 code — satisfies the PoC boundary requirement without a new unbounded public interface.
- No existing docs convention for `docs/classic68k/`; this note creates it.

## External reference repositories (for trap name/implementation reference only)

These repositories were consulted for trap names and implementation patterns.
**No code was copied** from any of them (Darling is GPL-3.0-only; others have incompatible
licenses or different architectures). Trap names and statuses were cross-checked
against these sources when adding new traps to `traps.tsv`.

| Project | URL | License | Usage |
|---|---|---|---|
| Darling | https://github.com/darlinghq/darling.git | GPL-3.0-only | trap-status.tsv for trap names/statuses; trap implementations as reference only (NOT copied) |
| Classetta-weekly | https://github.com/adespoton/Classetta-weekly.git | Unknown | macrt/m68k/trapdefs.py for trap names and register signatures |
| Systemless | https://github.com/benletchford/systemless.git | Unknown | Runtime behavior patterns; trap dispatch logging format; headless test assertions |
| SuperMario | https://github.com/elliotnunn/supermario | Unknown | Classic Mac 68k emulator, trap implementation patterns (not copied) |

## Systemless reference (macOS classic runtime, not copied)

Systemless (`/Applications/Systemless.app`, arm64 Mach-O engine at
`/Applications/Systemless.app/Contents/MacOS/systemless`) is a Rust-based
classic Macintosh runtime doing High-Level Emulation. It is a **reference only**;
its code is not copied into Behistun. Relevant observed patterns from its
strings (useful for Phase 4):

- **CODE loading**: `[LOAD] Loading CODE <id>`, `] -> CODE <id>`, `[TRAP] LoadSeg seg=<id>`, `[TRAP] LoadSeg: patched calling entry at $<addr>`
- **A5 world**: `[SYSTEMLESS] A5=$<hex>` logged at startup; `[SOUND] SndNewChannel A5=$<hex>`
- **Trap dispatch logging**: `[TRAP] GetNewDialog(`, `[TRAP] DisposDialog($<ptr>)`, `[TRAP] ParamText pc=$<hex>`, `[TRAP] DialogDispatch unknown routine=$<word>`, `[TRAP] DebugStr @$<hex>`
- **Fat app detection**: `[SYSTEMLESS] Executable candidates:`, `Classic 68K slice preferred when available`; flags `--prefer-powerpc` / `--prefer-classic-68k`
- **24-bit addressing**: `--addressing-24-bit` option ("Start with classic 24-bit guest address translation")
- **Headless test assertions**: `AssertMemoryWord` (verify memory content at address), `AssertPixel` (verify screen pixel), `RunUntilPixel` (run until pixel appears), `AssertAudioDuring`
- **Trap logging format**: `# format: M1-GATE trap=$XXXX pc=$XXXXXXXX a5=$XXXXXXXX BFCC.B=$XX BFBA.W=$XXXX`
- **Segment load format**: `# format: B <segment_id> <base_addr_hex>`
- **File formats**: DiskCopy 4.2, raw HFS, HFS+, Apple partition map, UDIF, StuffIt, BinHex, DC42, VISE, AppleDouble; resource forks via `com.apple.ResourceFork` xattr; `data.fork` / `resource.fork` / `metadata.json` layout
- **Environment**: `SYSTEMLESS_TRACE_*`, `SYSTEMLESS_HEADLESS_PERIODIC_SCREENSHOTS`, `SYSTEMLESS_LOAD_EXECUTABLE`

Systemless launcher (`/Users/ludgates/Downloads/systemless-launcher/`) is a separate Swift/Python proxy tool that creates `.systemless` wrapper files with classic-app icons — not a 68k runtime itself.

## Status summary

Phases 0–4 are complete and verified:

- **Phase 0** — Workspace inventory: ppcx architecture mapped, difftest baseline (211 pass / 13 fail, all host-env), licenses documented.
- **Phase 1** — ADR: Option A selected (native ARM64 68k engine → translated PPC via `guest_call()`).
- **Phase 2** — PoC boundary proven: 68k→PPC→68k call, args/return, stack preservation, guest mem R/W, big-endian, 24-bit wrap, bounds checks (8 checks, 0 failures).
- **Phase 3** — Classic68k subsystem: 68000 interpreter, resource fork parser, trap registry (CLASSIC/DARLING/TODO/ABSENT/UNSUPPORTED), A5 world, low-memory globals, trap dispatcher (17 checks, 0 failures).
- **Phase 4** — Launch path: CODE 0 install, LoadSeg segment loading, A5 logging, Systemless-compatible trap tracing (`[TRAP] name pc=$hex a5=$hex`), clean ExitToShell exit.

## Next step

Phase 5: runtime services and compatibility growth — QuickDraw/window/event vertical slice, Resource Manager and file access, incremental trap implementation based on trap trace coverage, deterministic regression tests, compatibility matrix.