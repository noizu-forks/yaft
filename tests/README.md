# yaft tests (Unity)

Host-side unit tests for the **shared terminal modules** (not a separate C library — yaft is a single-TU application; `mouse.h` / `util.h` are the testable seams).

## Framework

[Unity](https://github.com/ThrowTheSwitch/Unity) v2.6.0, vendored under `tests/unity/`.

## Run

```bash
# ensure glyph.h exists (same as building yaft)
make glyph.h
make test
```

Individual suites:

```bash
make test-mouse
make test-util
```

## Coverage (gcov)

```bash
make coverage
# HTML (if genhtml/lcov available):
make coverage-html
```

Reports land in `coverage/` (gitignored artifacts may be cleaned with `make clean-test`).

### File sets and thresholds

| Set | Production files | Threshold |
|-----|------------------|-----------|
| **New features** | `mouse.h` (optional `mouse_ps2.h` if added) | **≥80%** lines |
| **Overall** | All production `.h`/`.c` appearing in the gcov run (today: `mouse.h` + `util.h`), **excluding** `tests/*`, Unity, `glyph.h`, `tools/` | **≥50%** lines |

`make coverage` runs `tests/coverage_metrics.py` and writes `coverage/coverage-metrics.txt` with pass/fail against those thresholds.

## Layout

| Path | Role |
|------|------|
| `unity/` | Unity runner sources |
| `ewrite_cap.h` | Stub `ewrite` that captures PTY-bound bytes |
| `term_fixture.h` | Minimal `terminal_t` + cells for mouse tests |
| `test_mouse.c` | Protocol encode/gate + selection (drives `mouse.h`) |
| `test_util.c` | `parse_arg` / `dec2num` / `my_ceil` (drives `util.h`) |
| `PLAN.md` | Longer coverage roadmap |

## What is not tested here

Framebuffer, `/dev/input/mice`, X11, VT switch, pixel soft-pointer over sixel — see `PLAN.md` and `mouse-support-roadmap.md`.
