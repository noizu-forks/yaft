CC ?= gcc
#CC ?= clang

CFLAGS  ?= -std=c99 -pedantic -Wall -Wextra -O3 -s -pipe
LDFLAGS ?=

XCFLAGS  ?= -std=c99 -pedantic -Wall -Wextra -I/usr/include/X11/ -O3 -s -pipe
XLDFLAGS ?= -lX11

HDR = glyph.h yaft.h conf.h color.h parse.h terminal.h util.h mouse.h \
	ctrlseq/esc.h ctrlseq/csi.h ctrlseq/osc.h ctrlseq/dcs.h \
	fb/common.h fb/linux.h fb/freebsd.h fb/netbsd.h fb/openbsd.h \
	x/x.h

DESTDIR   =
PREFIX    = $(DESTDIR)/usr
MANPREFIX = $(DESTDIR)/usr/share/man

all: yaft

yaft: mkfont_bdf

yaftx: mkfont_bdf

mkfont_bdf: tools/mkfont_bdf.c tools/mkfont_bdf.h tools/bdf.h tools/util.h
	$(CC) -o $@ $< $(CFLAGS) $(LDFLAGS)

glyph.h: mkfont_bdf
	# If you want to use your favorite fonts, please change following line
	# usage: mkfont_bdf ALIAS BDF1 BDF2 BDF3... > glyph.h
	# ALIAS: glyph substitution rule file (see table/alias for more detail)
	# BDF1 BDF2 BDF3...: monospace bdf files (must be the same size)
	# If there is more than one glyph of the same codepoint, the glyph included in the first bdf file is choosed
	./mkfont_bdf table/alias fonts/milkjf/milkjf_k16.bdf fonts/milkjf/milkjf_8x16r.bdf fonts/milkjf/milkjf_8x16.bdf fonts/terminus/ter-u16n.bdf > glyph.h

yaft: yaft.c $(HDR)
	# If you want to change configuration, please modify conf.h before make (see conf.h for more detail)
	$(CC) -o $@ $< $(CFLAGS) $(LDFLAGS)

yaftx: x/yaftx.c $(HDR)
	# If you want to change configuration, please modify conf.h before make (see conf.h for more detail)
	$(CC) -o $@ $< $(XCFLAGS) $(XLDFLAGS)

install:
	mkdir -p $(PREFIX)/share/terminfo
	tic -o $(PREFIX)/share/terminfo info/yaft.src
	mkdir -p $(PREFIX)/bin/
	install -m755 ./yaft $(PREFIX)/bin/yaft
	install -m755 ./yaft_wall $(PREFIX)/bin/yaft_wall
	mkdir -p $(MANPREFIX)/man1/
	install -m644 ./man/yaft.1 $(MANPREFIX)/man1/yaft.1

installx:
	mkdir -p $(PREFIX)/share/terminfo
	tic -o $(PREFIX)/share/terminfo info/yaft.src
	mkdir -p $(PREFIX)/bin/
	install -m755 ./yaftx $(PREFIX)/bin/yaftx

uninstall:
	rm -f $(PREFIX)/bin/yaft
	rm -f $(PREFIX)/bin/yaft_wall

uninstallx:
	rm -f $(PREFIX)/bin/yaftx

clean:
	rm -f yaft yaftx mkfont_bdf glyph.h
	$(MAKE) clean-test

# --- host unit tests (Unity) ---
# yaft is an amalgamated app, not a .a library; tests link header modules + Unity.
TEST_CFLAGS  ?= -std=c99 -pedantic -Wall -Wextra -O0 -g -I. -Itests
TEST_LDFLAGS ?=
UNITY_SRC     = tests/unity/unity.c
TEST_BIN      = tests/test_mouse tests/test_util
COV_DIR       = coverage

.PHONY: test test-mouse test-util clean-test coverage coverage-html

tests/test_mouse: tests/test_mouse.c $(UNITY_SRC) mouse.h yaft.h conf.h glyph.h \
		tests/ewrite_cap.h tests/term_fixture.h tests/unity/unity.h
	$(CC) -o $@ tests/test_mouse.c $(UNITY_SRC) $(TEST_CFLAGS) $(TEST_LDFLAGS)

tests/test_util: tests/test_util.c $(UNITY_SRC) yaft.h conf.h util.h glyph.h tests/unity/unity.h
	$(CC) -o $@ tests/test_util.c $(UNITY_SRC) $(TEST_CFLAGS) $(TEST_LDFLAGS)

test-mouse: glyph.h tests/test_mouse
	./tests/test_mouse

test-util: glyph.h tests/test_util
	./tests/test_util

test: glyph.h $(TEST_BIN)
	@fail=0; \
	for t in $(TEST_BIN); do \
		echo "==> $$t"; \
		./$$t || fail=1; \
	done; \
	exit $$fail

clean-test:
	rm -f $(TEST_BIN) tests/test_mouse tests/test_util
	rm -f tests/*.gcda tests/*.gcno tests/*.gcov tests/*.o
	rm -f *.gcda *.gcno *.gcov
	rm -rf $(COV_DIR)

# gcov coverage: build tests from tests/ so #include "../mouse.h" paths resolve for gcov.
# Metrics: tests/coverage_metrics.py → coverage/coverage-metrics.txt
#   new_features = mouse.h ≥80%   overall production = instrumented prod ≥50%
coverage: clean-test glyph.h
	@mkdir -p $(COV_DIR)
	cd tests && $(CC) -o test_mouse test_mouse.c unity/unity.c \
		-std=c99 -pedantic -Wall -Wextra -O0 -g -I.. -I. --coverage
	cd tests && $(CC) -o test_util test_util.c unity/unity.c \
		-std=c99 -pedantic -Wall -Wextra -O0 -g -I.. -I. --coverage
	cd tests && ./test_mouse && ./test_util
	cd tests && gcov -b test_mouse-test_mouse test_util-test_util \
		> ../$(COV_DIR)/gcov-summary.txt 2>&1
	@mv -f tests/*.gcov $(COV_DIR)/ 2>/dev/null || true
	@echo "---- gcov files ----"
	@grep -E "File |Lines executed" $(COV_DIR)/gcov-summary.txt || true
	python3 tests/coverage_metrics.py $(COV_DIR) $(COV_DIR)/coverage-metrics.txt
	@echo "metrics: $(COV_DIR)/coverage-metrics.txt"

coverage-html: coverage
	@command -v lcov >/dev/null 2>&1 || { echo "lcov not installed"; exit 1; }
	@command -v genhtml >/dev/null 2>&1 || { echo "genhtml not installed"; exit 1; }
	lcov --capture --directory tests --output-file $(COV_DIR)/coverage.info
	lcov --remove $(COV_DIR)/coverage.info '*/tests/unity/*' '/usr/*' --output-file $(COV_DIR)/coverage.info
	genhtml $(COV_DIR)/coverage.info --output-directory $(COV_DIR)/html
	@echo "open $(COV_DIR)/html/index.html"
