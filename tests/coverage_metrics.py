#!/usr/bin/env python3
"""Compute production coverage metrics from gcov files.

New features: production mouse.h (and optional mouse_*.h pure helpers).
Overall: all shipped production headers/sources present as .gcov, excluding
tests/, unity, glyph.h, tools/.

Usage: coverage_metrics.py <coverage_dir> [output.txt]
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

# Basename keys after gcov (may be mouse.h.gcov or path-mangled)
NEW_FEATURE_BASENAMES = {
	"mouse.h",
}
# If present, count toward new features too
NEW_FEATURE_EXTRA = {
	"mouse_ps2.h",
}

EXCLUDE_BASENAME_SUBSTR = (
	"test_",
	"unity",
	"ewrite_cap",
	"term_fixture",
	"glyph.h",
	"PLAN",
)


def parse_gcov(path: Path) -> tuple[int, int]:
	"""Return (hit, executable) line counts from a .gcov file."""
	hit = miss = 0
	for line in path.read_text(errors="replace").splitlines():
		parts = line.split(":", 2)
		if len(parts) < 3:
			continue
		cnt = parts[0].strip()
		try:
			int(parts[1].strip())
		except ValueError:
			continue
		if cnt == "-":
			continue
		if cnt == "#####":
			miss += 1
		else:
			try:
				int(cnt)
				hit += 1
			except ValueError:
				pass
	return hit, hit + miss


def source_key(path: Path) -> str:
	"""Normalize gcov filename to a source basename."""
	name = path.name
	if name.endswith(".gcov"):
		name = name[: -len(".gcov")]
	# gcov -p may produce '#path#file.h'
	if "#" in name:
		name = name.split("#")[-1]
	if name.startswith(".."):
		name = name.split("/")[-1]
	return name


def is_excluded(key: str) -> bool:
	if key.endswith(".c") and key.startswith("test_"):
		return True
	for sub in EXCLUDE_BASENAME_SUBSTR:
		if sub in key:
			return True
	return False


def is_production(key: str) -> bool:
	if is_excluded(key):
		return False
	# shipped app seams we care about
	if key.endswith(".h") or key.endswith(".c"):
		return key in NEW_FEATURE_BASENAMES or key in NEW_FEATURE_EXTRA \
			or key in {"util.h", "yaft.h", "conf.h", "terminal.h", "parse.h",
				"color.h", "yaft.c", "csi.h", "esc.h", "osc.h", "dcs.h"} \
			or key.endswith(".h") and not key.startswith("test")
	return False


def main() -> int:
	cov_dir = Path(sys.argv[1] if len(sys.argv) > 1 else "coverage")
	out_path = Path(sys.argv[2]) if len(sys.argv) > 2 else None

	files = sorted(cov_dir.glob("*.gcov"))
	rows: list[tuple[str, int, int, float]] = []
	for f in files:
		key = source_key(f)
		h, t = parse_gcov(f)
		if t == 0:
			continue
		rows.append((key, h, t, 100.0 * h / t))

	# Prefer non-empty production rows
	prod = [(k, h, t, p) for k, h, t, p in rows if is_production(k) and t > 0]
	# Deduplicate by key keeping max executable (prefer fuller reports)
	by_key: dict[str, tuple[int, int, float]] = {}
	for k, h, t, p in prod:
		if k not in by_key or t > by_key[k][1]:
			by_key[k] = (h, t, p)

	nf_h = nf_t = 0
	ov_h = ov_t = 0
	lines: list[str] = []
	lines.append("Coverage file sets")
	lines.append("==================")
	lines.append("new_features: production mouse.h (+ optional mouse_ps2.h if present)")
	lines.append("overall: production sources in coverage/ excluding tests/, unity, glyph, tools")
	lines.append("")
	lines.append("Per-file production:")
	for k in sorted(by_key):
		h, t, p = by_key[k]
		lines.append(f"  {k}: {h}/{t} lines = {p:.2f}%")
		ov_h += h
		ov_t += t
		if k in NEW_FEATURE_BASENAMES or k in NEW_FEATURE_EXTRA:
			nf_h += h
			nf_t += t

	nf_pct = 100.0 * nf_h / nf_t if nf_t else 0.0
	ov_pct = 100.0 * ov_h / ov_t if ov_t else 0.0
	lines.append("")
	lines.append(f"NEW_FEATURES_LINES: {nf_h}/{nf_t} = {nf_pct:.2f}%  (threshold 80%)")
	lines.append(f"OVERALL_PROD_LINES: {ov_h}/{ov_t} = {ov_pct:.2f}%  (threshold 50%)")
	lines.append(f"NEW_FEATURES_PASS: {'YES' if nf_pct >= 80.0 and nf_t > 0 else 'NO'}")
	lines.append(f"OVERALL_PASS: {'YES' if ov_pct >= 50.0 and ov_t > 0 else 'NO'}")

	text = "\n".join(lines) + "\n"
	print(text, end="")
	if out_path:
		out_path.write_text(text)
	return 0 if nf_pct >= 80.0 and ov_pct >= 50.0 and nf_t > 0 and ov_t > 0 else 1


if __name__ == "__main__":
	sys.exit(main())
