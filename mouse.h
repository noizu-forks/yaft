/* See LICENSE for licence details. */
/* mouse.h: xterm mouse tracking — modes, encoding, shared event handling */

/* modifier bits matching xterm Cb encoding */
enum mouse_mod {
	MOUSE_MOD_SHIFT = 4,
	MOUSE_MOD_META  = 8,
	MOUSE_MOD_CTRL  = 16,
};

/* button indices used by frontends and mouse_report() */
enum mouse_button {
	MOUSE_BTN_LEFT      = 0,
	MOUSE_BTN_MIDDLE    = 1,
	MOUSE_BTN_RIGHT     = 2,
	MOUSE_BTN_RELEASE   = 3, /* classic X10/X11 release code */
	MOUSE_BTN_WHEEL_UP  = 4,
	MOUSE_BTN_WHEEL_DOWN = 5,
};

/* device-neutral event produced by frontends (X11, /dev/input/mice, …) */
struct mouse_event_t {
	int col, row; /* 0-based cells */
	int button;   /* mouse_button: 0/1/2 or 4/5 wheel */
	bool press;   /* true = press, false = release; wheel always press-like */
	bool motion;  /* true = motion / drag report */
	int mods;     /* MOUSE_MOD_* bits */
};

static inline void mouse_state_reset(struct mouse_state_t *ms)
{
	ms->last_col    = -1;
	ms->last_row    = -1;
	ms->last_cb     = -1;
	ms->pressed     = 0;
	ms->px          = 0;
	ms->py          = 0;
	ms->ptr_col     = -1;
	ms->ptr_row     = -1;
	ms->ptr_visible = false;
	ms->sel_anchor_col = ms->sel_anchor_row = 0;
	ms->sel_end_col    = ms->sel_end_row    = 0;
	ms->sel_dragging   = false;
	ms->sel_visible    = false;
	ms->sel_len        = 0;
	ms->sel_text[0]    = '\0';
}

static inline bool mouse_mode_active(const struct terminal_t *term)
{
	return (term->mode & MODE_MOUSE) != 0;
}

static inline void mouse_set_tracking_mode(struct terminal_t *term, enum term_mode bit)
{
	term->mode = (enum term_mode)((term->mode & ~MODE_MOUSE) | bit);
}

static inline void mouse_clear_tracking_mode(struct terminal_t *term, enum term_mode bit)
{
	term->mode = (enum term_mode)(term->mode & ~bit);
}

/*
 * Encode and write one mouse report to the PTY, if current modes allow it.
 *
 * button: 0 L, 1 M, 2 R, 4 wheel up, 5 wheel down (release uses press=false)
 * col/row: 0-based; converted to 1-based for the wire format
 * mods: MOUSE_MOD_* bits already encoded as xterm values (4/8/16)
 * motion: true for drag / any-event motion
 */
static inline void mouse_report(struct terminal_t *term, int button, bool press,
	bool motion, int col, int row, int mods)
{
	int cb, cx, cy;
	char buf[64];
	int len;
	enum term_mode track;

	if (!MOUSE_SUPPORT)
		return;

	track = (enum term_mode)(term->mode & MODE_MOUSE);
	if (track == 0)
		return;

	/* clamp to terminal grid */
	if (col < 0)
		col = 0;
	if (row < 0)
		row = 0;
	if (col >= term->cols)
		col = term->cols - 1;
	if (row >= term->lines)
		row = term->lines - 1;
	if (term->cols <= 0 || term->lines <= 0)
		return;

	/* mode gating */
	if (track == MODE_MOUSE_X10) {
		/* X10: press only, no motion, no release */
		if (!press || motion)
			return;
	} else if (track == MODE_MOUSE_BTN) {
		/* 1000: press + release, no motion */
		if (motion)
			return;
	} else if (track == MODE_MOUSE_DRAG) {
		/* 1002: press/release + motion while a button is held */
		if (motion && term->mouse.pressed == 0)
			return;
	}
	/* MODE_MOUSE_ANY: all motion allowed */

	/* build Cb (xterm button code) */
	if (button == MOUSE_BTN_WHEEL_UP || button == MOUSE_BTN_WHEEL_DOWN) {
		/* wheel: 64 / 65; always treated as a press-like event */
		cb = (button == MOUSE_BTN_WHEEL_UP) ? 64 : 65;
		cb |= mods;
	} else if (motion) {
		/* motion: button that is held, or 3 if none, plus 32 */
		if (term->mouse.pressed & (1 << MOUSE_BTN_LEFT))
			cb = 0;
		else if (term->mouse.pressed & (1 << MOUSE_BTN_MIDDLE))
			cb = 1;
		else if (term->mouse.pressed & (1 << MOUSE_BTN_RIGHT))
			cb = 2;
		else
			cb = 3;
		cb |= 32 | mods;
	} else if (!press) {
		/* release */
		if (term->mode & MODE_MOUSE_SGR)
			cb = button & 3; /* SGR uses real button + 'm' final */
		else
			cb = MOUSE_BTN_RELEASE;
		cb |= mods;
	} else {
		cb = button & 3;
		cb |= mods;
	}

	/* filter redundant motion reports */
	if (motion
		&& col == term->mouse.last_col
		&& row == term->mouse.last_row
		&& cb == term->mouse.last_cb)
		return;

	cx = col + 1; /* 1-based */
	cy = row + 1;

	if (term->mode & MODE_MOUSE_SGR) {
		/* SGR: press, motion, and wheel end with 'M'; release ends with 'm' */
		char final = (!press && !motion && button < MOUSE_BTN_WHEEL_UP) ? 'm' : 'M';
		len = snprintf(buf, sizeof(buf), "\033[<%d;%d;%d%c", cb, cx, cy, final);
	} else {
		/* classic: each field is value+32, max coordinate ~223 */
		if (cx + 32 > 255 || cy + 32 > 255)
			return;
		buf[0] = '\033';
		buf[1] = '[';
		buf[2] = 'M';
		buf[3] = (char)(cb + 32);
		buf[4] = (char)(cx + 32);
		buf[5] = (char)(cy + 32);
		len = 6;
	}

	if (len > 0)
		ewrite(term->fd, buf, (size_t)len);

	term->mouse.last_col = col;
	term->mouse.last_row = row;
	term->mouse.last_cb  = cb;
}

/* update pressed mask then report (frontends call this for button edges) */
static inline void mouse_handle_event(struct terminal_t *term, const struct mouse_event_t *ev)
{
	int button = ev->button;

	if (!MOUSE_SUPPORT)
		return;

	if (!ev->motion && button >= 0 && button <= 2) {
		if (ev->press)
			term->mouse.pressed |= (1 << button);
		else
			term->mouse.pressed &= ~(1 << button);
	}

	if (!mouse_mode_active(term))
		return;

	mouse_report(term, button, ev->press, ev->motion, ev->col, ev->row, ev->mods);
}

/*
 * Soft pointer (framebuffer console): cell highlight only — never mutates cell_t.
 * Call after updating input position; dirties old/new lines for refresh().
 * Shown regardless of DECSET mouse modes (console UX); yaftx skips drawing.
 */
static inline void mouse_soft_pointer_update(struct terminal_t *term, int col, int row)
{
	int old_col, old_row;

	if (!MOUSE_SUPPORT)
		return;

	if (term->cols <= 0 || term->lines <= 0)
		return;

	if (col < 0)
		col = 0;
	if (row < 0)
		row = 0;
	if (col >= term->cols)
		col = term->cols - 1;
	if (row >= term->lines)
		row = term->lines - 1;

	old_col = term->mouse.ptr_col;
	old_row = term->mouse.ptr_row;

	if (term->mouse.ptr_visible && old_col == col && old_row == row)
		return;

	if (term->mouse.ptr_visible
		&& old_row >= 0 && old_row < term->lines)
		term->line_dirty[old_row] = true;

	term->mouse.ptr_col     = col;
	term->mouse.ptr_row     = row;
	term->mouse.ptr_visible = true;
	term->line_dirty[row]   = true;
}

/* hide soft pointer and mark its line dirty (e.g. VT deactivate) */
static inline void mouse_soft_pointer_hide(struct terminal_t *term)
{
	if (!term->mouse.ptr_visible)
		return;

	if (term->mouse.ptr_row >= 0 && term->mouse.ptr_row < term->lines)
		term->line_dirty[term->mouse.ptr_row] = true;

	term->mouse.ptr_visible = false;
	term->mouse.ptr_col     = -1;
	term->mouse.ptr_row     = -1;
}

static inline bool mouse_soft_pointer_on_cell(const struct terminal_t *term,
	int line, int col)
{
	return MOUSE_SUPPORT
		&& term->mouse.ptr_visible
		&& term->mouse.ptr_row == line
		&& term->mouse.ptr_col == col;
}

/* --- selection / paste (M5) --- */

enum { MOUSE_UTF8_MAX = 3 };

/* select when app is not capturing mouse, or Shift forces console selection */
static inline bool mouse_want_selection(const struct terminal_t *term, int mods)
{
	return !mouse_mode_active(term) || (mods & MOUSE_MOD_SHIFT) != 0;
}

static inline void mouse_sel_dirty_rows(struct terminal_t *term, int r1, int r2)
{
	int r;

	if (term->lines <= 0)
		return;
	if (r1 > r2) {
		r = r1;
		r1 = r2;
		r2 = r;
	}
	if (r1 < 0)
		r1 = 0;
	if (r2 >= term->lines)
		r2 = term->lines - 1;
	for (r = r1; r <= r2; r++)
		term->line_dirty[r] = true;
}

/* normalize anchor/end to reading-order corners */
static inline void mouse_sel_norm(const struct terminal_t *term,
	int *c0, int *r0, int *c1, int *r1)
{
	int a, b, s, e;

	a = term->mouse.sel_anchor_row * term->cols + term->mouse.sel_anchor_col;
	b = term->mouse.sel_end_row * term->cols + term->mouse.sel_end_col;
	s = (a < b) ? a : b;
	e = (a < b) ? b : a;
	*c0 = s % term->cols;
	*r0 = s / term->cols;
	*c1 = e % term->cols;
	*r1 = e / term->cols;
}

static inline bool mouse_cell_in_selection(const struct terminal_t *term, int row, int col)
{
	int c0, r0, c1, r1, pos, s, e;

	if (!MOUSE_SUPPORT || !term->mouse.sel_visible || term->cols <= 0)
		return false;
	mouse_sel_norm(term, &c0, &r0, &c1, &r1);
	pos = row * term->cols + col;
	s = r0 * term->cols + c0;
	e = r1 * term->cols + c1;
	return pos >= s && pos <= e;
}

static inline int mouse_utf8_encode(uint32_t ucs, char out[MOUSE_UTF8_MAX + 1])
{
	if (ucs <= 0x7F) {
		out[0] = (char)ucs;
		out[1] = '\0';
		return 1;
	}
	if (ucs <= 0x7FF) {
		out[0] = (char)(0xC0 | ((ucs >> 6) & 0x1F));
		out[1] = (char)(0x80 | (ucs & 0x3F));
		out[2] = '\0';
		return 2;
	}
	if (ucs <= 0xFFFF) {
		out[0] = (char)(0xE0 | ((ucs >> 12) & 0x0F));
		out[1] = (char)(0x80 | ((ucs >> 6) & 0x3F));
		out[2] = (char)(0x80 | (ucs & 0x3F));
		out[3] = '\0';
		return 3;
	}
	return -1;
}

static inline void mouse_selection_clear(struct terminal_t *term)
{
	if (term->mouse.sel_visible) {
		mouse_sel_dirty_rows(term, term->mouse.sel_anchor_row, term->mouse.sel_end_row);
		term->mouse.sel_visible = false;
	}
	term->mouse.sel_dragging = false;
	term->mouse.sel_len = 0;
	term->mouse.sel_text[0] = '\0';
}

static inline void mouse_selection_begin(struct terminal_t *term, int col, int row)
{
	if (term->mouse.sel_visible)
		mouse_sel_dirty_rows(term, term->mouse.sel_anchor_row, term->mouse.sel_end_row);

	if (col < 0)
		col = 0;
	if (row < 0)
		row = 0;
	if (col >= term->cols)
		col = term->cols - 1;
	if (row >= term->lines)
		row = term->lines - 1;

	term->mouse.sel_anchor_col = term->mouse.sel_end_col = col;
	term->mouse.sel_anchor_row = term->mouse.sel_end_row = row;
	term->mouse.sel_dragging   = true;
	term->mouse.sel_visible    = true;
	term->mouse.sel_len        = 0;
	term->mouse.sel_text[0]    = '\0';
	term->line_dirty[row]      = true;
}

static inline void mouse_selection_update(struct terminal_t *term, int col, int row)
{
	int old_r0, old_r1;

	if (!term->mouse.sel_dragging)
		return;

	if (col < 0)
		col = 0;
	if (row < 0)
		row = 0;
	if (col >= term->cols)
		col = term->cols - 1;
	if (row >= term->lines)
		row = term->lines - 1;

	old_r0 = term->mouse.sel_anchor_row;
	old_r1 = term->mouse.sel_end_row;
	term->mouse.sel_end_col = col;
	term->mouse.sel_end_row = row;
	mouse_sel_dirty_rows(term, old_r0, old_r1);
	mouse_sel_dirty_rows(term, term->mouse.sel_anchor_row, term->mouse.sel_end_row);
}

/* copy selected cells → sel_text (skip NEXT_TO_WIDE; newline between rows) */
static inline void mouse_selection_extract(struct terminal_t *term)
{
	int c0, r0, c1, r1, r, c, n;
	int prev_row = -1;
	char ubuf[MOUSE_UTF8_MAX + 1];
	struct cell_t *cellp;
	uint32_t code;

	term->mouse.sel_len = 0;
	term->mouse.sel_text[0] = '\0';
	if (!term->mouse.sel_visible || term->cols <= 0 || term->lines <= 0)
		return;

	mouse_sel_norm(term, &c0, &r0, &c1, &r1);

	for (r = r0; r <= r1; r++) {
		int cs = (r == r0) ? c0 : 0;
		int ce = (r == r1) ? c1 : term->cols - 1;

		if (prev_row >= 0 && term->mouse.sel_len + 1 < MOUSE_SEL_CAP) {
			term->mouse.sel_text[term->mouse.sel_len++] = '\n';
			term->mouse.sel_text[term->mouse.sel_len] = '\0';
		}
		prev_row = r;

		for (c = cs; c <= ce; c++) {
			cellp = &term->cells[r][c];
			if (cellp->width == NEXT_TO_WIDE)
				continue;
			if (cellp->has_pixmap)
				code = (uint32_t)SPACE;
			else if (cellp->glyphp)
				code = cellp->glyphp->code;
			else
				code = (uint32_t)SPACE;

			n = mouse_utf8_encode(code, ubuf);
			if (n < 0)
				continue;
			if (term->mouse.sel_len + (size_t)n >= MOUSE_SEL_CAP)
				return;
			memcpy(term->mouse.sel_text + term->mouse.sel_len, ubuf, (size_t)n);
			term->mouse.sel_len += (size_t)n;
			term->mouse.sel_text[term->mouse.sel_len] = '\0';
		}
	}
}

static inline void mouse_selection_finish(struct terminal_t *term)
{
	term->mouse.sel_dragging = false;
	mouse_selection_extract(term);
	/* keep sel_visible so highlight remains until next selection */
}

static inline void mouse_selection_paste(struct terminal_t *term)
{
	if (term->mouse.sel_len > 0)
		ewrite(term->fd, term->mouse.sel_text, term->mouse.sel_len);
}

/*
 * Frontend entry: selection (console UX) vs xterm report modes.
 * Shift forces selection even when DECSET tracking is on (no report while selecting).
 */
static inline void mouse_process_event(struct terminal_t *term, const struct mouse_event_t *ev)
{
	bool want_sel;

	if (!MOUSE_SUPPORT)
		return;

	want_sel = mouse_want_selection(term, ev->mods);

	/* middle-click paste when not delivering mouse to the app */
	if (!ev->motion && ev->button == MOUSE_BTN_MIDDLE && ev->press && want_sel) {
		mouse_selection_paste(term);
		return;
	}

	/* left-drag selection */
	if (want_sel && ev->button == MOUSE_BTN_LEFT && !ev->motion && ev->press) {
		mouse_selection_begin(term, ev->col, ev->row);
		term->mouse.pressed |= (1 << MOUSE_BTN_LEFT);
		return;
	}
	if (want_sel && ev->button == MOUSE_BTN_LEFT && !ev->motion && !ev->press) {
		if (term->mouse.sel_dragging)
			mouse_selection_finish(term);
		term->mouse.pressed &= ~(1 << MOUSE_BTN_LEFT);
		return;
	}
	if (want_sel && ev->motion && term->mouse.sel_dragging) {
		mouse_selection_update(term, ev->col, ev->row);
		return;
	}

	/* Shift/console mode: do not send motion reports while selection preferred */
	if (want_sel && ev->motion)
		return;

	/* app mouse tracking */
	mouse_handle_event(term, ev);
}
