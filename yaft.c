/* See LICENSE for licence details. */
/* yaft.c: include main function */
#include "yaft.h"
#include "conf.h"
#include "util.h"
#include "mouse.h"
#include "fb/common.h"
#include "terminal.h"
#include "ctrlseq/esc.h"
#include "ctrlseq/csi.h"
#include "ctrlseq/osc.h"
#include "ctrlseq/dcs.h"
#include "parse.h"

void sig_handler(int signo)
{
	sigset_t sigset;
	/* global */
	extern volatile sig_atomic_t vt_active;
	extern volatile sig_atomic_t child_alive;
	extern volatile sig_atomic_t need_redraw;

	logging(DEBUG, "caught signal! no:%d\n", signo);

	if (signo == SIGCHLD) {
		child_alive = false;
		wait(NULL);
	} else if (signo == SIGUSR1) { /* vt activate */
		vt_active   = true;
		need_redraw = true;
		ioctl(STDIN_FILENO, VT_RELDISP, VT_ACKACQ);
	} else if (signo == SIGUSR2) { /* vt deactivate */
		vt_active = false;
		ioctl(STDIN_FILENO, VT_RELDISP, 1);

		if (BACKGROUND_DRAW) { /* update passive cursor */
			need_redraw = true;
		} else {               /* sleep until next vt switching */
			sigfillset(&sigset);
			sigdelset(&sigset, SIGUSR1);
			sigsuspend(&sigset);
		}
	}
}

void set_rawmode(int fd, struct termios *save_tm)
{
	struct termios tm;

	tm = *save_tm;
	tm.c_iflag     = tm.c_oflag = 0;
	tm.c_cflag    &= ~CSIZE;
	tm.c_cflag    |= CS8;
	tm.c_lflag    &= ~(ECHO | ISIG | ICANON);
	tm.c_cc[VMIN]  = 1; /* min data size (byte) */
	tm.c_cc[VTIME] = 0; /* time out */
	etcsetattr(fd, TCSAFLUSH, &tm);
}

bool tty_init(struct termios *termios_orig)
{
	struct sigaction sigact;

	memset(&sigact, 0, sizeof(struct sigaction));
	sigact.sa_handler = sig_handler;
	sigact.sa_flags   = SA_RESTART;
	esigaction(SIGCHLD, &sigact, NULL);

	if (VT_CONTROL) {
		esigaction(SIGUSR1, &sigact, NULL);
		esigaction(SIGUSR2, &sigact, NULL);

		struct vt_mode vtm;
		vtm.mode   = VT_PROCESS;
		vtm.waitv  = 0;
		vtm.acqsig = SIGUSR1;
		vtm.relsig = SIGUSR2;
		vtm.frsig  = 0;

		if (ioctl(STDIN_FILENO, VT_SETMODE, &vtm))
			logging(WARN, "ioctl: VT_SETMODE failed (maybe here is not console)\n");

		if (FORCE_TEXT_MODE == false) {
			if (ioctl(STDIN_FILENO, KDSETMODE, KD_GRAPHICS))
				logging(WARN, "ioctl: KDSETMODE failed (maybe here is not console)\n");
		}
	}

	etcgetattr(STDIN_FILENO, termios_orig);
	set_rawmode(STDIN_FILENO, termios_orig);
	ewrite(STDIN_FILENO, "\033[?25l", 6); /* make cusor invisible */

	return true;
}

void tty_die(struct termios *termios_orig)
{
 	/* no error handling */
	struct sigaction sigact;
	struct vt_mode vtm;

	memset(&sigact, 0, sizeof(struct sigaction));
	sigact.sa_handler = SIG_DFL;
	sigaction(SIGCHLD, &sigact, NULL);

	if (VT_CONTROL) {
		sigaction(SIGUSR1, &sigact, NULL);
		sigaction(SIGUSR2, &sigact, NULL);

		vtm.mode   = VT_AUTO;
		vtm.waitv  = 0;
		vtm.relsig = vtm.acqsig = vtm.frsig = 0;

		ioctl(STDIN_FILENO, VT_SETMODE, &vtm);

		if (FORCE_TEXT_MODE == false)
			ioctl(STDIN_FILENO, KDSETMODE, KD_TEXT);
	}

	tcsetattr(STDIN_FILENO, TCSAFLUSH, termios_orig);
	fflush(stdout);
	ewrite(STDIN_FILENO, "\033[?25h", 6); /* make cursor visible */
}

bool fork_and_exec(int *master, const char *cmd, char *const argv[], int lines, int cols)
{
	pid_t pid;
	struct winsize ws = {.ws_row = lines, .ws_col = cols,
		/* XXX: this variables are UNUSED (man tty_ioctl),
			but useful for calculating terminal cell size */
		.ws_ypixel = CELL_HEIGHT * lines, .ws_xpixel = CELL_WIDTH * cols};

	pid = eforkpty(master, NULL, NULL, &ws);
	if (pid < 0)
		return false;
	else if (pid == 0) { /* child */
		esetenv("TERM", term_name, 1);
		eexecvp(cmd, argv);
		/* never reach here */
		exit(EXIT_FAILURE);
	}
	return true;
}

/* Linux PS/2/IMPS/2 mouse via /dev/input/mice (mousedev). Non-Linux: stubs. */
enum {
	MOUSE_PKT_PS2  = 3,
	MOUSE_PKT_IMPS = 4,
	MOUSE_ACC_MAX  = 64,
};

struct mouse_dev_t {
	int fd;
	int packet_size;           /* 3 = PS/2, 4 = IMPS/2 (wheel) */
	int prev_buttons;          /* PS/2 button bits: L=1 R=2 M=4 */
	uint8_t acc[MOUSE_ACC_MAX];
	int acc_len;
};

static void mouse_dev_die(struct mouse_dev_t *md)
{
	if (md->fd >= 0) {
		eclose(md->fd);
		md->fd = -1;
	}
}

/*
 * Open mouse device. Never fails boot: missing/unreadable device → WARN, fd=-1.
 * Best-effort IMPS/2 enable for wheel (often ignored by mousedev; 3-byte still works).
 */
static bool mouse_dev_init(struct mouse_dev_t *md, struct terminal_t *term)
{
	md->fd           = -1;
	md->packet_size  = MOUSE_PKT_PS2;
	md->prev_buttons = 0;
	md->acc_len      = 0;

	if (!MOUSE_SUPPORT)
		return true;

#if defined(__linux__)
	{
		extern const char *mouse_path;
		int fd, flags;
		/* IMPS/2 sample-rate sequence + Get ID (best-effort) */
		static const unsigned char imps2_seq[] = {
			0xF3, 200, 0xF3, 100, 0xF3, 80, 0xF2
		};

		fd = open(mouse_path, O_RDWR | O_NONBLOCK);
		if (fd < 0) {
			/* retry read-only (some setups disallow write) */
			fd = open(mouse_path, O_RDONLY | O_NONBLOCK);
		}
		if (fd < 0) {
			logging(WARN, "mouse: cannot open \"%s\": %s (continuing without mouse)\n",
				mouse_path, strerror(errno));
			return true;
		}

		/* ensure non-blocking even if open flags were ignored */
		flags = fcntl(fd, F_GETFL, 0);
		if (flags >= 0)
			fcntl(fd, F_SETFL, flags | O_NONBLOCK);

		if (write(fd, imps2_seq, sizeof(imps2_seq)) == (ssize_t)sizeof(imps2_seq)) {
			uint8_t drain[32];
			/* discard ACKs / device ID so they are not parsed as motion */
			while (read(fd, drain, sizeof(drain)) > 0)
				;
			md->packet_size = MOUSE_PKT_IMPS;
			logging(DEBUG, "mouse: requested IMPS/2 (4-byte packets) on %s\n", mouse_path);
		} else {
			md->packet_size = MOUSE_PKT_PS2;
			logging(DEBUG, "mouse: using PS/2 (3-byte packets) on %s\n", mouse_path);
		}

		/* soft cursor starts mid-screen (input position only; drawing is M4) */
		term->mouse.px = term->width  / 2;
		term->mouse.py = term->height / 2;

		md->fd = fd;
		logging(DEBUG, "mouse: opened %s fd=%d\n", mouse_path, fd);
	}
#else
	(void) term;
	logging(DEBUG, "mouse: device input not supported on this OS\n");
#endif
	return true;
}

/* map PS/2 button bit index (0=L,1=R,2=M) to mouse_button enum */
static int ps2_bit_to_button(int bit)
{
	switch (bit) {
	case 0: return MOUSE_BTN_LEFT;
	case 1: return MOUSE_BTN_RIGHT;
	case 2: return MOUSE_BTN_MIDDLE;
	default: return -1;
	}
}

/* console Shift state for selection override (Linux VT); 0 if unavailable */
static int mouse_console_mods(void)
{
#if defined(__linux__)
	/* TIOCL_GETSHIFTSTATE == 6: arg in/out char, bit0 often Shift */
	char arg = 6;
	if (ioctl(STDIN_FILENO, TIOCLINUX, &arg) == 0) {
		int mods = 0;
		if (arg & (1 << 0)) /* KG_SHIFT */
			mods |= MOUSE_MOD_SHIFT;
		if (arg & (1 << 2)) /* KG_CTRL */
			mods |= MOUSE_MOD_CTRL;
		if (arg & (1 << 3)) /* KG_ALT */
			mods |= MOUSE_MOD_META;
		return mods;
	}
#endif
	return 0;
}

static void mouse_emit(struct terminal_t *term, int button, bool press, bool motion,
	int col, int row, int mods)
{
	struct mouse_event_t ev;

	ev.col    = col;
	ev.row    = row;
	ev.button = button;
	ev.press  = press;
	ev.motion = motion;
	ev.mods   = mods | mouse_console_mods();
	mouse_process_event(term, &ev);
}

static void mouse_dev_handle_packet(struct terminal_t *term, struct mouse_dev_t *md,
	const uint8_t *pkt)
{
	int dx, dy, buttons, col, row, bit, btn, changed;
	int wheel = 0;
	bool moved;

	/* PS/2 status: bit3 should be 1 (used for resync by caller) */
	buttons = pkt[0] & 0x07;

	dx = (int)pkt[1];
	dy = (int)pkt[2];
	if (pkt[0] & 0x10) /* X sign */
		dx -= 256;
	if (pkt[0] & 0x20) /* Y sign */
		dy -= 256;
	/* overflow bits: clamp-ish by ignoring huge jumps */
	if (pkt[0] & 0x40)
		dx = 0;
	if (pkt[0] & 0x80)
		dy = 0;

	/* PS/2 +Y is away from user; screen +Y is down */
	term->mouse.px += dx;
	term->mouse.py -= dy;

	if (term->mouse.px < 0)
		term->mouse.px = 0;
	else if (term->mouse.px >= term->width)
		term->mouse.px = term->width - 1;

	if (term->mouse.py < 0)
		term->mouse.py = 0;
	else if (term->mouse.py >= term->height)
		term->mouse.py = term->height - 1;

	if (md->packet_size >= MOUSE_PKT_IMPS && pkt[3] != 0) {
		/* IMPS/2 wheel: typically -1 / +1 in low nibble; treat signed 8-bit */
		wheel = (int8_t)pkt[3];
	}

	col = term->mouse.px / CELL_WIDTH;
	row = term->mouse.py / CELL_HEIGHT;
	if (col >= term->cols)
		col = term->cols - 1;
	if (row >= term->lines)
		row = term->lines - 1;
	if (col < 0)
		col = 0;
	if (row < 0)
		row = 0;

	moved   = (dx != 0 || dy != 0);
	changed = buttons ^ md->prev_buttons;

	/* button edges first (press/release), then motion, then wheel */
	for (bit = 0; bit < 3; bit++) {
		if (!(changed & (1 << bit)))
			continue;
		btn = ps2_bit_to_button(bit);
		if (btn < 0)
			continue;
		mouse_emit(term, btn, (buttons & (1 << bit)) != 0, false, col, row, 0);
	}
	md->prev_buttons = buttons;

	if (moved)
		mouse_emit(term, MOUSE_BTN_LEFT, false, true, col, row, 0);

	if (wheel > 0)
		mouse_emit(term, MOUSE_BTN_WHEEL_UP, true, false, col, row, 0);
	else if (wheel < 0)
		mouse_emit(term, MOUSE_BTN_WHEEL_DOWN, true, false, col, row, 0);

	/* soft pointer follows input cell (visible even when report modes off) */
	mouse_soft_pointer_update(term, col, row);
}

/* returns true if any packet was consumed (caller may refresh for soft pointer) */
static bool mouse_dev_read(struct terminal_t *term, struct mouse_dev_t *md)
{
	uint8_t tmp[MOUSE_ACC_MAX];
	ssize_t n;
	int i, need;
	bool got_packet = false;

	if (md->fd < 0)
		return false;

	n = read(md->fd, tmp, sizeof(tmp));
	if (n <= 0)
		return false;

	/* always drain device; only interpret when VT is active */
	if (!vt_active)
		return false;

	/* append into accumulator (drop if pathological overflow) */
	if (md->acc_len + (int)n > MOUSE_ACC_MAX) {
		md->acc_len = 0;
	}
	if (md->acc_len + (int)n <= MOUSE_ACC_MAX) {
		memcpy(md->acc + md->acc_len, tmp, (size_t)n);
		md->acc_len += (int)n;
	}

	need = md->packet_size;
	i = 0;
	while (md->acc_len - i >= need) {
		/* resync: PS/2 byte0 bit3 always set */
		if ((md->acc[i] & 0x08) == 0) {
			i++;
			continue;
		}
		if (md->acc_len - i < need)
			break;
		mouse_dev_handle_packet(term, md, md->acc + i);
		got_packet = true;
		i += need;
	}

	if (i > 0) {
		md->acc_len -= i;
		if (md->acc_len > 0)
			memmove(md->acc, md->acc + i, (size_t)md->acc_len);
	}
	return got_packet;
}

int check_fds(fd_set *fds, struct timeval *tv, int input, int master, int mouse)
{
	int nfds;

	FD_ZERO(fds);
	FD_SET(input, fds);
	FD_SET(master, fds);

	nfds = input;
	if (master > nfds)
		nfds = master;
	if (mouse >= 0) {
		FD_SET(mouse, fds);
		if (mouse > nfds)
			nfds = mouse;
	}

	tv->tv_sec  = 0;
	tv->tv_usec = SELECT_TIMEOUT;
	return eselect(nfds + 1, fds, NULL, NULL, tv);
}

int main(int argc, char *const argv[])
{
	extern const char *shell_cmd; /* defined in conf.h */
	const char *cmd;
	uint8_t buf[BUFSIZE];
	ssize_t size;
	fd_set fds;
	struct timeval tv;
	struct framebuffer_t fb;
	struct terminal_t term;
	struct mouse_dev_t mouse_dev;
	/* global */
	extern volatile sig_atomic_t need_redraw;
	extern volatile sig_atomic_t child_alive;
	extern struct termios termios_orig;

	/* init */
	if (setlocale(LC_ALL, "") == NULL) /* for wcwidth() */
		logging(WARN, "setlocale falied\n");

	if (!fb_init(&fb)) {
		logging(FATAL, "framebuffer initialize failed\n");
		goto fb_init_failed;
	}

	if (!term_init(&term, fb.info.width, fb.info.height)) {
		logging(FATAL, "terminal initialize failed\n");
		goto term_init_failed;
	}

	if (!tty_init(&termios_orig)) {
		logging(FATAL, "tty initialize failed\n");
		goto tty_init_failed;
	}

	/* mouse: optional; failure only WARNs inside mouse_dev_init */
	if (!mouse_dev_init(&mouse_dev, &term)) {
		logging(WARN, "mouse initialize failed (continuing)\n");
	}

	/* fork and exec shell */
	cmd = (argc < 2) ? shell_cmd: argv[1];
	if (!fork_and_exec(&term.fd, cmd, argv + 1, term.lines, term.cols)) {
		logging(FATAL, "forkpty failed\n");
		goto fork_failed;
	}
	child_alive = true;

	/* main loop */
	while (child_alive) {
		if (need_redraw) {
			need_redraw = false;
			cmap_update(fb.fd, fb.cmap); /* after VT switching, need to restore cmap (in 8bpp mode) */
			redraw(&term);
			refresh(&fb, &term);
		}

		if (check_fds(&fds, &tv, STDIN_FILENO, term.fd, mouse_dev.fd) == -1)
			continue;

		if (FD_ISSET(STDIN_FILENO, &fds)) {
			if ((size = read(STDIN_FILENO, buf, BUFSIZE)) > 0)
				ewrite(term.fd, buf, size);
		}
		if (FD_ISSET(term.fd, &fds)) {
			if ((size = read(term.fd, buf, BUFSIZE)) > 0) {
				if (VERBOSE)
					ewrite(STDOUT_FILENO, buf, size);
				parse(&term, buf, size);
				if (LAZY_DRAW && size == BUFSIZE)
					continue; /* maybe more data arrives soon */
				refresh(&fb, &term);
			}
		}
		if (mouse_dev.fd >= 0 && FD_ISSET(mouse_dev.fd, &fds)) {
			if (mouse_dev_read(&term, &mouse_dev))
				refresh(&fb, &term); /* soft pointer + any dirty lines */
		}
	}

	/* normal exit */
	mouse_dev_die(&mouse_dev);
	tty_die(&termios_orig);
	term_die(&term);
	fb_die(&fb);
	return EXIT_SUCCESS;

	/* error exit */
fork_failed:
	mouse_dev_die(&mouse_dev);
tty_init_failed:
	term_die(&term);
term_init_failed:
	fb_die(&fb);
fb_init_failed:
	return EXIT_FAILURE;
}
