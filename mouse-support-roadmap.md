# Mouse support roadmap for yaft

First-class mouse tracking for **yaft** (framebuffer) and **yaftx** (X11). Mouse is a peer of keyboard input and drawing — not an optional bolt-on.

This document is the living milestone plan. Update status and notes as work lands.

| Field | Value |
|-------|--------|
| **Branch** | `develop` (local) |
| **Policy** | Finish one milestone → build/check-in → wait for go-ahead (unless told to continue) |
| **Last updated** | 2026-07-16 |

---

## Status overview

| Milestone | Title | Status | Commit(s) |
|-----------|--------|--------|-----------|
| **M1** | Protocol core (shared) | **Done** | `5a63799` |
| **M2** | yaftx native mouse (X11) | **Done** | `6914e94` |
| **M3** | Framebuffer device input (Linux) | **Done** | `8abcd0f` |
| **M4** | Soft pointer + sixel-safe redraw | **Done** | `a1f1f26` |
| **M5** | Selection & paste | **Done** | `66975fe` |
| **M6** | Polish, docs, terminfo | **Done** | (this commit) |

---

## Goals

1. Apps receive standard **xterm mouse tracking**: DECSET **9 / 1000 / 1002 / 1003** plus **SGR 1006**.
2. Mouse is polled in the **same event loop** as keyboard / PTY (first-class fd or X events).
3. On the framebuffer console, a **soft pointer** is drawn without corrupting **sixel** cells.
4. When report mode is off (or Shift overrides capture): **select / paste** UX similar to fbterm/gpm.
5. **Wheel**, **modifiers**, **drag**, and large-grid **SGR** encoding work for modern TUIs (vim, tmux, etc.).

## Non-goals

| Out of scope | Notes |
|--------------|--------|
| Kitty graphics (`APC` / `_G`) | yaft has no kitty protocol; do not add it for mouse |
| urxvt 1015 mouse encoding | Unless a later need forces it |
| Multi-touch / absolute digitizers | Relative PS/2 + X absolute first |
| **libgpm** hard dependency | Stay dep-light; optional GPM *socket* protocol later if `/dev/input/mice` is insufficient |

## Reference model (fbterm)

| Piece | fbterm | yaft approach |
|-------|--------|----------------|
| Source | GPM unix socket in I/O loop | Linux: `/dev/input/mice` in `select`; X11: Button/Motion |
| Position | Cell `x,y` + clamp | Pixel soft-cursor → cells via `CELL_WIDTH` / `CELL_HEIGHT` |
| Pointer | Reverse-video under cursor | Same idea; restore sixel via normal `draw_line` |
| Report | Classic `CSI M` | Classic + **SGR 1006** (wide screens) |
| No report | Text select / paste | **M5** |
| Shift | Selection even if app captures mouse | Same (fbterm pattern) |

## Architecture

```
                    ┌─────────────────────────┐
  keyboard ────────►│                         │
  mouse fd/X ──────►│  main event loop        │──► ewrite(pty)  reports / keys
  pty master ──────►│  (select / XPending)    │──► parse() → cells / sixel
                    │                         │──► refresh() draw text+sixel
                    └─────────────────────────┘
                              │
                              ▼
                    mouse subsystem (mouse.h)
                    - DECSET modes
                    - report encode
                    - soft pointer state (M4)
                    - selection state (M5)
```

Frontends only translate device/X events into a common shape:

```c
struct mouse_event_t {
	int col, row;   /* 0-based cells */
	int button;     /* 0 L, 1 M, 2 R, 4 wheel up, 5 wheel down */
	bool press;     /* true press / false release; wheel: press-like */
	bool motion;
	int mods;       /* +4 shift +8 meta +16 ctrl */
};
```

## Protocol summary (emit to PTY)

| Mode | DECSET | Behavior |
|------|--------|----------|
| X10 | 9 | Press only, classic encode |
| VT200 | 1000 | Press + release |
| Button-event | 1002 | + drag motion while button down |
| Any-event | 1003 | + all motion |
| SGR | 1006 | Orthogonal encoding (`CSI < Cb ; Cx ; Cy M\|m`) |

- Coordinates: **1-based** cells on the wire.
- Wheel: buttons **64 / 65** (SGR / X11-style).
- Classic: each field is value+32; coords fail closed past ~223 (use SGR for large grids).
- Tracking modes are **mutually exclusive**; **1006 is orthogonal**.

## Sixel compatibility rules (binding for M4+)

yaft cells hold either a glyph or a sixel pixmap (`cell_t.has_pixmap`).

1. Soft pointer **must not** overwrite cell metadata — only the **display** for one cell.
2. Draw pointer: invert/overlay in the framebuffer buffer at cell `(col,row)`.
3. Clear pointer: set `line_dirty[row]` and redraw through the normal path (`draw_sixel` when `has_pixmap`).
4. Before PTY-driven redraw under the pointer: clear pointer first (fbterm clears on PTY output).
5. Reports use **cell** coordinates only; clicking a sixel image reports the cell under the pointer (correct for sixel-aware tools).

---

## Milestone 1 — Protocol core (shared, no device I/O)

**Status:** Done (`5a63799`)  
**Intent:** Modes and encoding live in the terminal core so both ports share one implementation. No user-visible events yet.

### Why this first

Without shared modes/encoding, X11 and framebuffer paths would diverge. Device I/O without a correct report path is wasted work.

### Sub-tasks

| # | Task | Detail |
|---|------|--------|
| 1 | Mode bits in `yaft.h` | `MODE_MOUSE_X10` (9), `MODE_MOUSE_BTN` (1000), `MODE_MOUSE_DRAG` (1002), `MODE_MOUSE_ANY` (1003), `MODE_MOUSE_SGR` (1006); `#define MODE_MOUSE (...)` aggregate |
| 2 | `mouse_state_t` on `terminal_t` | Last reported col/row/cb; soft pointer col/row + visible; pressed button mask; pixel soft-cursor `px,py` for later fb input |
| 3 | `mouse.h` (header-only) | `mouse_mode_active`, `mouse_set/clear_tracking_mode`, `mouse_report`, `mouse_handle_event`; classic `CSI M Cb Cx Cy` and SGR; mutual exclusion of tracking modes; redundant-motion filter; clamp; classic overflow guard |
| 4 | CSI DECSET/DECRST | Wire modes 9, 1000, 1002, 1003, 1006 in `ctrlseq/csi.h` `set_mode` / `reset_mode` |
| 5 | `reset()` | Clear mouse modes/state via `mouse_state_reset` in `terminal.h` |
| 6 | `conf.h` | `MOUSE_SUPPORT` (default true); `mouse_path` for Linux (used in M3) |
| 7 | `makefile` | Add `mouse.h` to `HDR` |

### Check-in criteria

- [x] `make yaft` and `make yaftx` build with `-Wall -Wextra -pedantic`
- [x] Modes toggle via CSI (debug logs available)
- [x] No behavior change for users without frontend events

### Files

`yaft.h`, `mouse.h` (new), `ctrlseq/csi.h`, `terminal.h`, `conf.h`, `makefile`, include from `yaft.c` / `x/yaftx.c`

### Notes / pitfalls

- Tracking modes replace each other; SGR stacks independently.
- `mouse_report` must no-op when `!MOUSE_SUPPORT` or no tracking mode.
- Pressed-button mask is updated in `mouse_handle_event` **before** report so drag motion sees the correct button.

---

## Milestone 2 — yaftx native mouse (X11)

**Status:** Done (`6914e94`)  
**Intent:** Prove protocol end-to-end under X where events are easy; validate against real apps.

### Why this second

X11 gives absolute coordinates and reliable button/motion events without device permission issues. Protocol bugs show up here before VT work.

### Sub-tasks

| # | Task | Detail |
|---|------|--------|
| 1 | Event masks | `XSelectInput`: add `ButtonPressMask \| ButtonReleaseMask \| PointerMotionMask` (`x/x.h`) |
| 2 | Handlers | `xbutton` (press/release), `xmotion` → fill `mouse_event_t` → `mouse_handle_event` |
| 3 | Mapping | X buttons 1–5 → L/M/R/wheel up/down; Shift / Mod1 / Control → xterm Cb mods (+4/+8/+16) |
| 4 | Soft pointer on X | **Skip** — rely on WM/OS cursor (full soft pointer is framebuffer M4) |
| 5 | Manual tests | vim `mouse=a`, tmux `mouse on`, SGR + classic dump (`printf '\e[?1000h\e[?1006h'; cat -v`) |

### Check-in criteria

- [x] Click/drag/wheel reach the PTY when modes enabled (code path complete)
- [x] No reports when modes off (`mouse_mode_active` + `mouse_report` gates)
- [x] Resize + keyboard paths unchanged
- [x] Clean `make yaft yaftx`

### Files

`x/x.h`, `x/yaftx.c` (+ shared `mouse.h` as needed)

### Implementation notes (as landed)

- Pixel → cell: `col = e->x / CELL_WIDTH`, `row = e->y / CELL_HEIGHT`.
- Wheel: X sends press+release; only **press** is reported (matches xterm-style wheel).
- Motion only attempts report when a mouse tracking mode is active (avoids useless work).
- Soft pointer deliberately not drawn on X.

### Manual smoke

```bash
./yaftx
# in shell:
printf '\e[?1000h\e[?1006h'
cat -v   # click/drag/wheel should show CSI < ... M/m
# or: vim -c 'set mouse=a'
```

---

## Milestone 3 — Framebuffer device input (Linux)

**Status:** Done (implemented; commit when ready)  
**Intent:** Mouse is a first-class **fd** beside stdin/PTY on the Linux VT, analogous to keyboard.

### Why this third

Console path is the primary yaft product. Depends on M1 report path; benefits from M2 having proven encoding.

### Sub-tasks

| # | Task | Detail |
|---|------|--------|
| 1 | Config | `mouse_path` default `"/dev/input/mice"` (already in `conf.h` from M1) |
| 2 | Open / die | `mouse_dev_init` / `mouse_dev_die`: open non-blocking; **WARN and continue** if missing — never fail boot |
| 3 | Event loop | Include mouse fd in `select` in `yaft.c`; correct `maxfd`; handle alongside `STDIN_FILENO` and `term.fd` |
| 4 | Packet parse | Read 3-byte PS/2 / IMPS/2 packets; accumulate partial reads across `select` wakes |
| 5 | Soft cursor (input only) | Maintain `term->mouse.px,py`; invert Y for PS/2 if needed; clamp to terminal pixel size; convert to cells |
| 6 | Edges | Detect press/release transitions; build `mouse_event_t`; call `mouse_handle_event` |
| 7 | Wheel | Best-effort: IMPS/2 magic sequence on open if trivial; else buttons 1–3 only and document |
| 8 | Portability | `#if defined(__linux__)`; non-Linux builds compile with mouse fd stubbed/disabled |
| 9 | VT switch | Keep fd open; **ignore** events when `!vt_active` (same discipline as draw/keyboard) |

### Check-in criteria

- [ ] On a Linux VT with readable `/dev/input/mice`, `1000h`/`1006h` produces reports *(manual — needs real VT + permissions)*
- [x] Missing device: yaft still runs, one WARN *(open fails → WARN, fd=-1)*
- [x] Non-Linux builds: device path `#if __linux__` only; stubs leave fd=-1
- [x] `make yaft yaftx` clean (`-Wall -Wextra -pedantic`)

### Files

`yaft.c` (primary) — `mouse_dev_*`, `check_fds` maxfd fix; `conf.h` already had `mouse_path`

### Implementation notes (as landed)

- Open `mouse_path` (`O_RDWR|O_NONBLOCK`, fallback `O_RDONLY`); never abort boot.
- Best-effort IMPS/2 sample-rate sequence for 4-byte wheel packets; drain ACKs; else 3-byte PS/2.
- Accumulator + bit3 resync; Y axis inverted for screen coords; overflow bits zero that axis delta.
- Button edges → press/release; motion → `mouse_handle_event` motion; wheel from 4th byte if present.
- Ignore interpretation when `!vt_active` (still `read` to drain).
- Soft cursor `px,py` only (no draw — M4).

### Design details

**PS/2 relative packet (3 bytes, typical):**

| Byte | Content |
|------|---------|
| 0 | Bit 0–2: L/R/M buttons; bit 3 always 1 in standard stream; sign bits for X/Y |
| 1 | X delta |
| 2 | Y delta (often inverted vs screen) |

**Permissions:** user typically needs membership in the `input` group (or root) to read `/dev/input/mice`. Document in M6 if not already obvious at M3 check-in.

**Failure modes:**

- Device absent / EPERM → log once, set fd = -1, never block shell.
- Short reads → buffer remainder until 3 (or 4 if IMPS/2) bytes available.
- Garbled sync → resync by scanning for status byte with bit 3 set (optional robustness).

**Out of scope for M3:** soft pointer **drawing** (M4), selection (M5), GPM.

### Suggested test plan

```bash
# permissions
ls -l /dev/input/mice
# run on real VT (not nested under another fb term if possible)
YAFT=... ./yaft   # or plain ./yaft
printf '\e[?1000h\e[?1006h'; cat -v
# move/click physical mouse
```

---

## Milestone 4 — Soft pointer + sixel-safe redraw (framebuffer)

**Status:** Done  
**Intent:** Visible mouse position on the console (fbterm-style) without breaking sixel.

### Why this after M3

Need a live cell position stream from the device before drawing a pointer is meaningful. Drawing first would only exercise static paths.

### Sub-tasks

| # | Task | Detail |
|---|------|--------|
| 1 | Show pointer | On motion (and when useful for UX even if modes off): soft pointer at cell under cursor |
| 2 | Draw | Invert fg/bg for glyph cells **or** invert pixels for sixel cells in the **framebuffer buffer only** — do **not** clear `has_pixmap` |
| 3 | Clear | Set `line_dirty` and run normal `refresh` so sixel restores from `cell.pixmap` |
| 4 | Lifetime | Clear pointer before processing PTY output that redraws under the pointer (or at start of `refresh` if pointer cell dirty) |
| 5 | Interaction tests | Display a sixel image; move mouse over it; leave cell — image intact |

### Check-in criteria

- [x] Soft pointer state + dirty-line updates (`mouse_soft_pointer_*` in `mouse.h`)
- [x] Glyph cells: reverse video at pointer (display path only)
- [x] Sixel cells: `invert_cell_buf` on `fb->buf` only — does not clear `has_pixmap` / `pixmap`
- [x] Pointer follows PS/2 input; `refresh` after mouse packets
- [x] Pointer line kept dirty like text cursor so PTY redraw re-applies highlight
- [x] `make yaft yaftx` clean
- [ ] Manual on real VT: pointer over sixel, leave cell — image intact *(needs console)*

### Files

`mouse.h`, `fb/common.h`, `yaft.c`

### Implementation notes (as landed)

- **Never mutates `cell_t`** — invert/swap only in the framebuffer copy buffer / paint path.
- Leaving a cell: old line dirtied → full `draw_line` restores glyphs/sixel from cell data, then paints pointer on new cell only.
- yaftx: still OS cursor only (no soft pointer draw).
- See also `tests/PLAN.md` for automated coverage of protocol (soft-pointer pixel tests remain manual/VT).

---

## Milestone 5 — Selection & paste when report mode off

**Status:** Done (`66975fe`)  
**Intent:** Console UX parity with fbterm/gpm: select text with mouse when apps are not capturing mouse; Shift overrides capture.

### Why late

Reporting must work first (apps that take mouse should not fight half-baked selection). Selection is independent product UX on top of M3 (and soft pointer from M4 helps visually).

### Sub-tasks

| # | Task | Detail |
|---|------|--------|
| 1 | Anchor / end | Track selection when `!mouse_mode_active` **or** Shift held (even if 1000 on) |
| 2 | Highlight | Reverse attribute on display only, or mark dirty ranges and paint inverted |
| 3 | Copy | On release: copy selection to internal primary buffer (plain text; strip wide-cell doubles carefully) |
| 4 | Paste | Middle-click → write buffer to PTY; bracketed paste later if easy, plain insert first |
| 5 | Clipboard | yaftx: optional X PRIMARY/CLIPBOARD; framebuffer: internal paste only |

### Check-in criteria

- [x] Select + middle-click paste path implemented (`mouse_process_event`, extract, paste)
- [x] Shift forces selection (`mouse_want_selection`); no report on want_sel left-drag
- [x] Without Shift + modes on → `mouse_handle_event` report path only
- [x] Clean `make yaft yaftx`
- [ ] Live VT/X UX *(manual; optional)*

### Files

`mouse.h`, `yaft.h`, `yaft.c`, `x/yaftx.c`, `fb/common.h`

### Design details

**Mode interaction:**

| Situation | Behavior |
|-----------|----------|
| No tracking mode | Drag selects; middle pastes |
| Tracking on, no Shift | `mouse_report` only (M1–M3 path) |
| Tracking on, Shift held | Selection (do not report), fbterm-style |
| Wheel during selection | Prefer scroll report only if app mode; else ignore or line-scroll later |

**Text extraction:**

- Iterate cells from anchor to end in reading order.
- Skip `NEXT_TO_WIDE` cells; use glyph codepoints; respect line wraps.

**Security / size:**

- Cap selection buffer size (e.g. one screen or N KB) to avoid pathological pastes.

---

## Milestone 6 — Polish, docs, terminfo

**Status:** Not started  
**Intent:** Document behavior, permissions, and regression-check the full feature.

### Sub-tasks

| # | Task | Detail |
|---|------|--------|
| 1 | README | Feature bullet; `/dev/input/mice` permissions (`input` group); mode summary; yaftx note |
| 2 | man page | `man/yaft.1` mouse section (modes, env, limits) |
| 3 | Terminfo | Confirm `info/yaft.src` `kmous=\E[M` still correct; note SGR is runtime (`1006h`) |
| 4 | ChangeLog | Entry for mouse support milestones |
| 5 | Optional 1005 | UTF-8 mouse encoding if classic path still needed on huge grids without 1006 (low priority) |
| 6 | Final regression | Keys, VT switch, sixel sample, mouse apps (vim/tmux), missing mice device |

### Check-in criteria

- [ ] Docs match behavior
- [ ] Clean builds; no new warnings
- [ ] Roadmap status table updated to Done

### Files

`README.md`, `man/yaft.1`, `ChangeLog`, possibly `info/yaft.src`, this roadmap

---

## Critical files (overall)

| File | Role |
|------|------|
| `yaft.h` | Mode bits + `mouse_state_t` on `terminal_t` |
| `mouse.h` | Modes, report, soft pointer, selection (shared) |
| `ctrlseq/csi.h` | DECSET/DECRST mouse modes |
| `terminal.h` | `reset()` clears mouse; dirty-line helpers |
| `yaft.c` | Mouse fd in main loop (peer of stdin) — **M3+** |
| `x/yaftx.c`, `x/x.h` | X mouse events — **M2 done** |
| `fb/common.h` | Pointer draw helpers if needed — **M4** |
| `conf.h` | `MOUSE_SUPPORT`, `mouse_path` |
| `makefile` | `HDR` |
| `README.md`, `man/yaft.1`, `ChangeLog` | Docs — **M6** |

---

## Verification matrix

| Milestone | Build | Functional |
|-----------|-------|------------|
| M1 | `make yaft yaftx` | CSI `?1000h` sets mode |
| M2 | `make yaftx` | vim/tmux mouse; SGR dump |
| M3 | `make yaft` on VT | Reports from physical mouse |
| M4 | `make yaft` | Pointer over sixel OK |
| M5 | both | Select/paste; Shift override |
| M6 | both | Docs + full regression |

---

## Implementation order & check-in policy

1. Implement **only one milestone** at a time.
2. After each: build targets touched, update this file’s status table, short status note, **pause** for confirmation.
3. Do not skip check-ins unless explicitly told to run through (e.g. “continue through M5”).
4. Prefer small commits matching milestone boundaries (as with M1/M2).

## Defaults (resolved)

| Topic | Choice |
|-------|--------|
| GPM vs `/dev/input/mice` | **mice first** (no libgpm); GPM socket optional later |
| Kitty graphics | **Out of scope** |
| Soft pointer on yaftx | **Skip** (OS cursor); full soft pointer on fb |
| Selection | Full scope in **M5**, after reporting works |
| Sixel | **In scope** for pointer safety (M4); no special mouse protocol |

---

## Changelog of this roadmap

| Date | Note |
|------|------|
| 2026-07-16 | Initial write from plan; M1 + M2 marked done with commits `5a63799`, `6914e94` |
| 2026-07-16 | M3 implemented in `yaft.c` (Linux `/dev/input/mice`); committed `8abcd0f` |
| 2026-07-16 | M4 soft pointer + sixel-safe display invert; test harness plan in `tests/PLAN.md` |
