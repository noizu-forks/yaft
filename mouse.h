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
