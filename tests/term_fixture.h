/* See LICENSE for licence details. */
/* Minimal terminal_t setup for host-side mouse tests (no framebuffer). */
#ifndef YAFT_TERM_FIXTURE_H
#define YAFT_TERM_FIXTURE_H

#include <string.h>
#include <stdlib.h>

enum {
	FIX_COLS  = 80,
	FIX_LINES = 24
};

/* row storage lives with the test TU */
struct term_fixture {
	struct terminal_t term;
	struct cell_t storage[FIX_LINES][FIX_COLS];
	struct cell_t *rows[FIX_LINES];
	bool line_dirty[FIX_LINES];
	bool tabstop[FIX_COLS];
};

static inline void term_fixture_init(struct term_fixture *fx)
{
	int r, c;
	uint32_t gi;

	memset(fx, 0, sizeof(*fx));
	for (r = 0; r < FIX_LINES; r++)
		fx->rows[r] = fx->storage[r];

	fx->term.cols  = FIX_COLS;
	fx->term.lines = FIX_LINES;
	fx->term.width  = FIX_COLS * CELL_WIDTH;
	fx->term.height = FIX_LINES * CELL_HEIGHT;
	fx->term.fd = 3;
	fx->term.cells = fx->rows;
	fx->term.line_dirty = fx->line_dirty;
	fx->term.tabstop = fx->tabstop;
	fx->term.mode = MODE_RESET;

	/* map built-in glyphs (same idea as term_init) */
	for (gi = 0; gi < UCS2_CHARS; gi++)
		fx->term.glyph[gi] = NULL;
	for (gi = 0; gi < (uint32_t)(sizeof(glyphs) / sizeof(glyphs[0])); gi++)
		fx->term.glyph[glyphs[gi].code] = &glyphs[gi];

	for (r = 0; r < FIX_LINES; r++) {
		for (c = 0; c < FIX_COLS; c++) {
			fx->storage[r][c].glyphp = fx->term.glyph[SPACE];
			fx->storage[r][c].width = HALF;
			fx->storage[r][c].has_pixmap = false;
			fx->storage[r][c].attribute = ATTR_RESET;
			fx->storage[r][c].color_pair.fg = DEFAULT_FG;
			fx->storage[r][c].color_pair.bg = DEFAULT_BG;
		}
	}

	mouse_state_reset(&fx->term.mouse);
}

static inline void term_fixture_put_ascii(struct term_fixture *fx, int row, int col, char ch)
{
	const struct glyph_t *g;

	if (row < 0 || row >= FIX_LINES || col < 0 || col >= FIX_COLS)
		return;
	g = fx->term.glyph[(unsigned char)ch];
	if (g == NULL)
		g = fx->term.glyph[SPACE];
	fx->storage[row][col].glyphp = g;
	fx->storage[row][col].width = HALF;
	fx->storage[row][col].has_pixmap = false;
}

#endif /* YAFT_TERM_FIXTURE_H */
