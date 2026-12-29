# Classic68k Implementation Status

This document tracks the current state of the classic Mac 68k runtime integration
in Behistun. It is intended to help future sessions know what works, what's
stubbed, and what needs to be implemented to make real 68k applications run
and function via the Behistun framework (windows, menus, events, Command-Q quit).

---

## Architecture Recap

- **Native ARM64 68k engine** (`m68k.c/h`) — interpreter, all 16 high nibbles covered
- **Translated PPC** — via `guest_call()` boundary from `ppcx` (Option A from ADR)
- **Host-native ARM64** — Carbon/AppKit front end (`classic_carbon.m`)
- **Guest memory** — ppcx's 4 GB reservation (`g_mem + a`), big-endian accessors only
- **No Linux/kernel module/Rosetta/Intel dependencies**
- **License**: Behistun-owned code only (MIT). No Darling/Moira/Classicus code copied.

---

## Trap Registry Status

`src/classic68k/traps.tsv` — machine-readable trap registry
Format: `word  name  status  note`

| Status | Count | Meaning |
|--------|-------|---------|
| CLASSIC | ~413 | Served by the classic runtime itself |
| DARLING | ~48 | Forwarded through translated PPC API via `guest_call()` |
| ABSENT | 1 | Shares `_Unimplemented` entry |
| TODO/UNSUPPORTED | 0 | None remaining |

**254 unique trap names** still carry `headless stub` in their note — these return
`noErr` (D0=0, A0=0 where applicable) but do no real work.

---

## What Works (Functional, Non-Headless)

### Segment Loader
- `LoadSeg` (0xA9F0) — loads CODE segments, redirects PC
- `ExitToShell` (0xA9F4) — ends the 68k run cleanly
- `GetAppParms`, `InitUtil`, `UnloadSeg`

### Memory Manager
- `NewPtr`/`DisposePtr`/`NewPtrClear` (0xA07D/0xA07E/0xA07F)
- `NewHandle`/`DisposeHandle`/`GetHandleSize`/`SetHandleSize`/`EmptyHandle` (0xA9E2-0xA9E7)
- `BlockMoveData`, `HandToHand`, `PtrToHand`, `PtrToXHand`, `HandAndHand`, `PtrAndHand` (0xA9E8-0xA9ED)
- `HLock`/`HUnlock` (0xA060/0xA061)
- `FreeMem` (0xA01C), `SetApplLimit` (0xA02D), `CompactMem` (0xA04C), `MaxApplZone` (0xA063)
- `GetZone` (0xA11A), `MaxMem` (0xA11D), `HandleZone` (0xA126), `NewEmptyHandle` (0xA166)
- `InitApplZone` (0xA02C), `HPurge` (0xA049), `HNoPurge` (0xA04A)

### Resource Manager
- `GetResource`/`Get1Resource`/`CountResources`/`Count1Types`/`Count1Resources`/`ReleaseResource`/`HomeResFile`/`CurResFile`

### QuickDraw (Headless but functional)
- `InitGraf`, `OpenPort`, `SetPort`, `GetPort`
- `DrawString`, `DrawChar`, `DrawText` — recorded in headless draw log
- `SetRect`, `OffsetRect`, `InsetRect`, `UnionRect`, `EqualRect`, `EmptyRect`, `PtInRect`, `Pt2Rect`
- `AddPt`, `SubPt`, `DeltaPoint`, `SetPt`, `EqualPt`

### Event Manager
- `GetNextEvent`, `EventAvail`, `WaitNextEvent` — return nullEvent or posted events
- `GetMouse`, `GetDblTime`, `TickCount` (0xA975 now reads `LM_Ticks`)

### Window Manager (Guest memory + Carbon front end)
- `NewWindow` (0xA93D) — creates window record + Carbon NSWindow
- `CloseWindow` (0xA93E), `ShowWindow` (0xA950), `HideWindow` (0xA93B)
- `SelectWindow` (0xA93C), `SendBehind` (0xA944), `HiliteWindow` (0xA94C)
- `SetWTitle`/`GetWTitle` (0xA951/0xA953)
- `InitWindows` (0xA96A) — initializes Carbon front end

### Menu Manager (Carbon front end)
- `InitMenus` (0xA930) — initializes Carbon front end
- `NewMenu` (0xA931) — creates Carbon NSMenu
- `DisposeMenu` (0xA932), `SetMenuBar` (0xA934), `GetMenuBar` (0xA935), `DrawMenuBar` (0xA936)
- `AppendMenu` (0xA933) — appends item to Carbon NSMenu

### Dialog Manager (Partial)
- `DrawDialog` — calls `classic_carbon_window_show()` to display windows via Carbon/AppKit
- `GetNewDialog`, `NewDialog`, `DisposDialog`, `ModalDialog`, `DialogSelect`, `FindDialogItem` — headless stubs return NIL/noErr

---

## What Still Needs Real Implementation

The following trap groups are headless stubs and must be implemented for real apps
to display windows, menus, and respond to events:

### High Priority (GUI Functionality)

| Trap | Word | What it does | Why needed |
|------|------|-------------|------------|
| `ModalDialog` | 0xA9B0 | Runs modal dialog event loop | Apps need dialogs |
| `DialogSelect` | 0xA9B2 | Handles dialog mouse/key events | Dialog interaction |
| `FindDialogItem` | 0xA9B7 | Find dialog item for event | Dialog interaction |
| `GetNewDialog` | 0xA980 | Create dialog from DLOG template | Dialog resources |
| `NewDialog` | 0xA981 | Create dialog programmatically | Dialog creation |
| `DisposDialog` | 0xA982 | Dispose a dialog | Dialog cleanup |
| `GetNewWindow` | 0xA952 | Create window from WIND template | Window resources |
| `Get1Resource` | 0xA999 | Load resource by type+ID | Resource loading |
| `MenuSelect` | 0xA93D | Track mouse in menu bar | Menu interaction |
| `MenuKey` | 0xA93E | Handle keyboard menu shortcut | Keyboard access |
| `EnableItem`/`DisableItem` | 0xA939/0xA93A | Enable/disable menu items | Menu state |
| `CheckItem` | 0xA945 | Check/uncheck menu item | Menu state |
| `SetItemIcon` | 0xA940 | Set menu item icon | Menu display |
| `GetMenuHandle` | 0xA949 | Get menu handle by ID | Menu lookup |
| `CalcMenuSize` | 0xA948 | Calculate menu size | Menu layout |
| `InsertMenu`/`DeleteMenu` | 0xA935/0xA936 | Insert/delete menu from bar | Menu bar management |
| `InsertMenuItem`/`DeleteMenuItem` | 0xA952/0xA953 | Insert/delete menu item | Menu item management |

### QuickDraw Drawing (Pixel Output)
| Trap | Word | What it does |
|------|------|-------------|
| `FrameRect`/`PaintRect`/`EraseRect`/`InvertRect`/`FillRect` | 0xA841-0xA845 | Rectangle drawing |
| `FrameOval`/`PaintOval`/`EraseOval`/`InvertOval`/`FillOval` | 0xA846-0xA84A | Oval drawing |
| `FrameRoundRect`/`PaintRoundRect`/... | 0xA84B-0xA84F | Rounded rect drawing |
| `FrameArc`/`PaintArc`/... | 0xA850-0xA854 | Arc drawing |
| `FramePoly`/`PaintPoly`/... | 0xA855-0xA859 | Polygon drawing |
| `FrameRgn`/`PaintRgn`/... | 0xA85A-0xA85E | Region drawing |
| `LineTo`/`MoveTo`/`Line` | 0xA83C/0xA83A/0xA83D | Line drawing |
| `ClipRect`/`GetClip`/`SetClip` | 0xA83E/0xA83F/0xA840 | Clipping |
| `BackColor`/`ForeColor` | 0xA866/0xA867 | Color setting |
| `PenSize`/`PenMode`/`PenPat`/`PenNormal` | 0xA833-0xA834 | Pen state |

### Control Manager
| Trap | Word | What it does |
|------|------|-------------|
| `NewControl`/`DisposeControl`/`KillControls` | 0xA946/0xA947/0xA948 | Control lifecycle |
| `ShowControl`/`HideControl`/`HiliteControl` | 0xA949/0xA94A/0xA94B | Control visibility |
| `SetCtlValue`/`GetCtlValue`/`SetCtlMin`/... | 0xA954-0xA959 | Control values |

### File Manager (Resource Fork Access)
| Trap | Word | What it does |
|------|------|-------------|
| `FSOpen`/`FSRead`/`FSWrite`/`FSClose` | 0xA200-0xA203 | File I/O |
| `GetEOF`/`SetEOF`/`GetFPos`/`SetFPos` | 0xA204-0xA207 | File positioning |
| `GetCatInfo`/`SetCatInfo` | 0xA216/0xA217 | Catalog info |
| `GetVInfo`/`GetVolInfo` | 0xA21D/0xA21F | Volume info |

---

## How to Add a New Trap Implementation

### Step 1: Add to `traps.tsv`

```
0xA9B0	ModalDialog	CLASSIC	runs a modal dialog event loop (Carbon front end)
```

### Step 2: Add dispatch handler in `trap_dispatch.c`

Find the appropriate manager section (e.g., "Dialog Manager traps") and add:

```c
case 0xA9B0:   /* ModalDialog: runs a modal dialog event loop. */
    /* A0 = dialog pointer, D0 = item hit (output) */
    classic_carbon_modal_dialog(r->a[0], &r->d[0]);
    r->a[0] = 0;
    return 0;
```

### Step 3: Add Carbon front end function in `classic_carbon.m`

```objective-c
int classic_carbon_modal_dialog(uint32_t dialog_ptr, uint16_t *item_out) {
    // Map guest dialog pointer to Carbon window, run modal loop
    // Set *item_out to the item that was hit
    return 0;
}
```

### Step 4: Declare in `classic_carbon.h`

```c
int classic_carbon_modal_dialog(uint32_t dialog_ptr, uint16_t *item_out);
```

### Step 5: Build and test

```bash
cd tests/classic68k && bash build.sh
./build/test_classic3
./build/test_po
./build/test_gui
```

---

## Cross-Reference Sources

These repositories were consulted for trap names and implementation patterns.
**No code was copied** from any of them (Darling is GPL-3.0-only; others have
incompatible licenses or different architectures).

| Project | URL | License | Usage |
|---------|-----|---------|-------|
| Darling | https://github.com/darlinghq/darling.git | GPL-3.0-only | trap-status.tsv for trap names/statuses (reference only) |
| Classetta-weekly | https://github.com/adespoton/Classetta-weekly.git | Unknown | macrt/m68k/trapdefs.py for trap names + register signatures |
| Systemless | https://github.com/benletchford/systemless.git | Unknown | Runtime behavior patterns; trap dispatch logging |
| SuperMario | https://github.com/elliotnunn/supermario | Unknown | Classic Mac 68k emulator, trap implementation patterns |

Local clones (when available): `/tmp/darling-ref`, `/tmp/classetta-ref`, `/tmp/systemless-ref`

---

## Build and Test

```bash
# Build all tests
cd /Users/ludgates/Projects/Behistun/tests/classic68k && bash build.sh

# Run unit tests
./build/test_classic3   # 15/15 pass
./build/test_po         # 8/8 pass
./build/test_gui        # all CHECK macros pass

# Test a real 68k app (will fault at uninitialized system state - expected)
CLASSIC68K_TRACE=traps ./build/test_real "/path/to/app"
```

---

## Test Software Requirements (from ADR)

Test software must:
1. Fully load (CODE 0 segment loads, jump table resolved)
2. Draw windows (NewWindow → Carbon NSWindow appears)
3. Draw menus (NewMenu → Carbon NSMenu appears)
4. Be quit via Command-Q (classic_carbon_poll returns quit)

Currently apps load CODE 0 and start executing, but fault at uninitialized system
state because the full OS (File Manager, complete Window/Menu/Event Manager) is
not yet implemented. This is expected per the project's "Blocked" section.

---

## Key Files

| File | Purpose |
|------|---------|
| `src/classic68k/traps.tsv` | Trap registry (word/name/status/note) |
| `src/classic68k/trap_dispatch.c` | Trap dispatcher — serves CLASSIC traps, forwards DARLING via guest_call |
| `src/classic68k/trap_registry.c/h` | Trap lookup, stats, tracing |
| `src/classic68k/classic.c` | CODE app recognizer, trap_name() for trace output |
| `src/classic68k/classic_run.c` | Launch/run loop with instruction timeout, Carbon init/poll/shutdown |
| `src/classic68k/classic_carbon.h/.m` | Carbon/AppKit front end (windows, menus, events, Command-Q) |
| `src/classic68k/classic_qd.c/h` | QuickDraw/Window/Event vertical slice |
| `src/classic68k/classic_mem.c/h` | Memory Manager bump allocator, handle management |
| `src/classic68k/classic_res.c/h` | Resource Manager implementation |
| `src/classic68k/m68k.c/h` | 68000/68020 CPU engine |
| `tests/classic68k/test_classic3.c` | Unit tests (15/15 pass) |
| `tests/classic68k/test_po.c` | Phase 2 proof of concept (8 tests pass) |
| `tests/classic68k/test_gui.c` | End-to-end GUI test |
| `tests/classic68k/trap_coverage.py` | Survey tool for discovering unserved traps |
| `docs/classic68k/ADR.md` | Architecture decision record (Option A) |
| `docs/classic68k/RESEARCH.md` | Research notes, license findings, reference URLs |
| `docs/classic68k/IMPLEMENTATION_STATUS.md` | This file |

---

## Git

- Remote: `git@github.com:adespoton/Behistun.git`
- Push: `ssh-agent bash -c 'ssh-add ~/.ssh/github_behistun 2>/dev/null; git push origin master'`
- All changes are additive — only files within `src/classic68k/` and `tests/classic68k/`
