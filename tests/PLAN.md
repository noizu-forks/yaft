# Test coverage & harness plan for yaft

Planning document for automated tests. **Not implemented yet** — roadmap for adding coverage around mouse work (M1–M3+) and selected existing core.

Related: `../mouse-support-roadmap.md`.

| Field | Value |
|-------|--------|
| **Status** | **Implemented** — Unity harness + `make test` / `make coverage` |
| **Last updated** | 2026-07-16 |
| **Runner** | [Unity](https://github.com/ThrowTheSwitch/Unity) v2.6.0 (`tests/unity/`) |
| **Constraint** | Host-side only; drives real `mouse.h` / `util.h` (yaft is an app amalgamation, not a `.a`) |

---

## 1. Codebase shape (test-relevant)

yaft is a **single-translation-unit amalgamation**:

| Binary | Entry | Include chain (conceptually) |
|--------|--------|------------------------------|
| `yaft` | `yaft.c` | `yaft.h` → `conf.h` → `util.h` → `mouse.h` → `fb/*` → `terminal.h` → `ctrlseq/*` → `parse.h` |
| `yaftx` | `x/yaftx.c` | same core + `x/x.h` |

Most “headers” contain **real function bodies**. There is no existing test suite and no `make test` target today.

### Layers by testability

| Layer | Location | Unit-testable? | Notes |
|-------|----------|----------------|-------|
| Mouse encode / mode / event | `mouse.h` | **Yes (high value)** | Pure-ish; I/O is `ewrite(term->fd, …)` |
| DECSET/DECRST mouse | `ctrlseq/csi.h` | **Yes** | Needs fake `term->esc.buf` with private `?` |
| CSI helpers | `util.h` `parse_arg`, `dec2num`, … | **Yes (cheap)** | |
| Cell / cursor / scroll | `terminal.h` | **Yes with `term_init`** | Heavy `terminal_t` but OK at 80×24 |
| Byte parser FSM | `parse.h` | Integration-ish | Host OK |
| PS/2 packet → events | `yaft.c` static | **Not today** | Extract first |
| Linux mice fd / select | `yaft.c` | **No (device)** | |
| X11 button/motion | `x/yaftx.c` | Manual / Xvfb | Thin mapping; protocol shared |
| Framebuffer draw / soft pointer pixels | `fb/*` | Manual / VT | M4 sixel invert on real console |
| Selection (M5) | future | Unit later | Keep logic in helpers |

### Structural hazards

1. **`yaft.h` defines globals** and includes large **`glyph.h`**.
2. **`conf.h`** has compile-time flags (`MOUSE_SUPPORT`, paths).
3. **`ewrite` is concrete** in `util.h` — stub via separate TU (don’t include `util.h`) or later function-pointer.
4. **CSI private modes** need `esc.buf` with `?`.
5. **`terminal_t` is large** — still fine for host tests at small geometry.

---

## 2. Recommended harness design

### Principles

- **No Check/CUnit/Criterion** by default.
- Tiny custom harness (~50–80 lines): assert macros, fail count, `main` + table of tests.
- **One C file = one test binary** (single TU), same amalgamation style as production.
- Host-only: **no fb, no real mouse, no root** for default CI.

### Capture PTY writes

Mouse correctness = bytes written to the app:

```c
void cap_reset(void);
ssize_t ewrite(int fd, const void *buf, size_t n); /* append to capture */
const char *cap_data(void);
size_t cap_len(void);
bool cap_eq(const void *expect, size_t n);
```

| Approach | When | Effort |
|----------|------|--------|
| **A. Mouse-only TU** — types + `mouse.h`, **no `util.h`**, local `ewrite` | Phase 1 | Lowest |
| **B. GNU ld `--wrap=ewrite`** | Full amalgam | Less portable |
| **C. Production: `ewrite` function pointer** | Phase 2 full parse | Small prod diff |

**Start with A.** Consider C only if full-stack parse tests need real `util.h` and capture.

### Minimal terminal for mouse tests

```c
struct terminal_t term;
memset(&term, 0, sizeof term);
term.cols = 80;
term.lines = 24;
term.fd = 3; /* dummy */
term.mode = MODE_MOUSE_BTN; /* or | MODE_MOUSE_SGR */
mouse_state_reset(&term.mouse);
```

Prefer including **`yaft.h`** for types (accept `glyph.h` cost) over duplicating enums.

---

## 3. Directory / file layout

```text
tests/
  PLAN.md              # this file
  README.md            # how to run (when implemented)
  harness.h            # ASSERT_*, RUN_TEST
  ewrite_cap.h         # capture + stub ewrite
  term_fixture.h       # memset / mini-init helpers
  test_mouse.c         # Phase 1: mouse.h protocol
  test_util.c          # Phase 2: parse_arg, dec2num, my_ceil
  test_csi_mouse.c     # Phase 2: set_mode / reset_mode
  test_ps2.c           # Phase 1.5 after extract
  # optional later:
  # test_parse_smoke.c
  # manual/            # vim/tmux/Xvfb checklists
```

Optional production extract for PS/2 unit tests:

```text
mouse_ps2.h   # pure decode packet → dx,dy,buttons,wheel + position update
```

---

## 4. Makefile targets (conceptual)

```make
TEST_CFLAGS = -std=c99 -pedantic -Wall -Wextra -O0 -g -I.
TEST_BIN = tests/test_mouse tests/test_util tests/test_csi_mouse

test: $(TEST_BIN)
	@fail=0; for t in $(TEST_BIN); do ./$$t || fail=1; done; exit $$fail

test-mouse: tests/test_mouse
	./tests/test_mouse
```

- Depend on **`glyph.h`** if tests include `yaft.h` (same as `yaft`).
- Do **not** link `-lX11` for host unit tests.
- Keep default `all: yaft` unchanged.

---

## 5. What to automate vs not

### Unit (host, fast, default CI)

- Mode mutex, gating (9 / 1000 / 1002 / 1003), SGR orthogonal
- Classic + SGR encode, wheel 64/65, mods, clamp, classic overflow, redundant motion
- `mouse_handle_event` pressed-mask order
- CSI DECSET/DECRST mouse bits (fake `esc.buf`)
- After extract: PS/2 signs, Y invert, edges, wheel, pixel clamp
- Cheap: `parse_arg`, `dec2num`, `my_ceil`

### Not automated (manual / VT / X)

- Real `/dev/fb0`, wallpaper, bpp variants
- Real `/dev/input/mice` permissions, IMPS/2 kernel behavior
- VT switch / KD_GRAPHICS
- Soft pointer **pixels** over sixel on console (M4 visual)
- X11 focus/grabs; vim/tmux “feel”
- Full UCS2 glyph table, DRCS, sixel encoder

---

## 6. First 15 concrete test cases

| # | Name | Assertion intent |
|---|------|------------------|
| 1 | `mouse_report_classic_left_press` | Mode 1000, L press (0,0) → 6-byte classic `CSI M` +32 encoding |
| 2 | `mouse_report_classic_middle_right` | Buttons 1/2 → correct Cb |
| 3 | `mouse_report_sgr_press_release` | 1000\|1006: press `M`, release `m` with real button |
| 4 | `mouse_report_x10_suppresses_release_and_motion` | Mode 9: release/motion → empty capture |
| 5 | `mouse_report_1000_suppresses_motion` | Motion silent |
| 6 | `mouse_report_1002_motion_needs_button` | Motion only if `pressed`; after L press, motion has 32\|btn |
| 7 | `mouse_report_1003_idle_motion` | Idle motion → Cb `3\|32` |
| 8 | `mouse_report_wheel_up_down_sgr` | Wheel → 64/65, final `M` |
| 9 | `mouse_report_classic_overflow_fail_closed` | Classic drop if cx/cy+32>255; SGR still writes |
| 10 | `mouse_report_clamp_and_1based` | OOB cells → clamped 1-based wire coords |
| 11 | `mouse_report_redundant_motion_filtered` | Duplicate motion suppressed |
| 12 | `mouse_set_tracking_mode_mutex` | 1000 then 1002 → only DRAG; SGR preserved |
| 13 | `mouse_handle_event_updates_mask_before_report` | Press then motion sees non-zero pressed |
| 14 | `mouse_handle_event_no_mode_no_report` | Mask updates, no write if modes off |
| 15 | `csi_set_reset_mouse_modes` | Fake `?` CSI 1000/1006 set and reset |

**Follow-ons:** util parse_arg / my_ceil; PS/2 left click + Y invert after extract.

---

## 7. Phased rollout

| Phase | Work | Effort | Exit |
|-------|------|--------|------|
| **0** | `harness.h`, dummy test, `make test` | 0.5 d | Green without devices |
| **1** | Cases 1–15 on `mouse.h` | 1–2 d | Protocol regressions gated |
| **1.5** | Extract PS/2 pure logic + packet tests | 0.5–1 d | M3 decode locked without hardware |
| **2** | util + CSI + optional `parse()` smoke | 1–2 d | Cheap core net |
| **3** | Manual/Xvfb matrix (M4–M6) | ongoing | Human checklist in README |

**Useful CI gate (Phase 0–1):** ~2–3 days.  
**With PS/2 extract:** ~3–4 days.

---

## 8. Refactoring

| Change | Needed for | Recommendation |
|--------|------------|----------------|
| Extract PS/2 handle from `yaft.c` | M3 unit tests | **Yes — small, high value** |
| Stub-friendly `ewrite` | Full amalgam capture | Optional Phase 2 |
| Split `yaft.h` types vs globals | Multi-file link | **No for now** |
| Runtime `MOUSE_SUPPORT` | On/off in one binary | **No** |

**Phase 1 needs zero production changes** if mouse tests stub `ewrite` and skip `util.h`.

---

## 9. What NOT to test automatically

- Real framebuffer mmap / VT process mode  
- Real mice device I/O and permissions  
- Pixel-perfect glyph or sixel rendering  
- `ewrite` EINTR sleep paths  
- install / man / terminfo content  
- Selection UX “feel” (buffer extract later for M5)

---

## 10. Decision record

1. Custom asserts; no heavy framework.  
2. Layout: `tests/` + `make test`.  
3. Mouse protocol first with stub `ewrite`.  
4. Refactor only PS/2 for M3 unit depth.  
5. Do not mock fb/X for default CI.  
6. Manual matrix for device/X/sixel visual (roadmap M4–M6).

### Critical production files

- `mouse.h` — primary unit under test  
- `yaft.c` — PS/2 extract candidate  
- `ctrlseq/csi.h` — DECSET/DECRST  
- `util.h` — `ewrite` / parse helpers  
- `makefile` — add `test` without changing default `all`
