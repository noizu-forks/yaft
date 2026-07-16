/* See LICENSE for licence details. */
/*
 * Unity suite: xterm mouse protocol + selection gating.
 * Drives production mouse.h (not a reimplementation).
 *
 * Build: make test-mouse / make test
 */
#define _XOPEN_SOURCE 600

#include "../yaft.h"
#include "../conf.h"
#include "ewrite_cap.h"
#include "../mouse.h"
#include "term_fixture.h"
#include "unity/unity.h"

static struct term_fixture fx;

void setUp(void)
{
	term_fixture_init(&fx);
	ewrite_cap_reset();
}

void tearDown(void)
{
}

/* --- helpers that call shipped APIs --- */

static void set_mode(enum term_mode track, int sgr)
{
	mouse_set_tracking_mode(&fx.term, track);
	if (sgr)
		fx.term.mode |= MODE_MOUSE_SGR;
	else
		fx.term.mode &= ~MODE_MOUSE_SGR;
}

static void report(int button, bool press, bool motion, int col, int row, int mods)
{
	mouse_report(&fx.term, button, press, motion, col, row, mods);
}

static void event(int button, bool press, bool motion, int col, int row, int mods)
{
	struct mouse_event_t ev;

	ev.button = button;
	ev.press  = press;
	ev.motion = motion;
	ev.col    = col;
	ev.row    = row;
	ev.mods   = mods;
	mouse_process_event(&fx.term, &ev);
}

/* ========== protocol encoding ========== */

void test_mouse_report_classic_left_press(void)
{
	/* Mode 1000, L press at (0,0) → ESC [ M + (0+32)(1+32)(1+32) */
	unsigned char expect[] = { 0x1b, '[', 'M', 32 + 0, 32 + 1, 32 + 1 };

	set_mode(MODE_MOUSE_BTN, 0);
	report(MOUSE_BTN_LEFT, true, false, 0, 0, 0);
	TEST_ASSERT_EQUAL_UINT(sizeof(expect), ewrite_cap_length());
	TEST_ASSERT_EQUAL_MEMORY(expect, ewrite_cap_data(), sizeof(expect));
}

void test_mouse_report_classic_middle_right(void)
{
	unsigned char mid[] = { 0x1b, '[', 'M', 32 + 1, 32 + 1, 32 + 1 };
	unsigned char right[] = { 0x1b, '[', 'M', 32 + 2, 32 + 1, 32 + 1 };

	set_mode(MODE_MOUSE_BTN, 0);
	report(MOUSE_BTN_MIDDLE, true, false, 0, 0, 0);
	TEST_ASSERT_EQUAL_MEMORY(mid, ewrite_cap_data(), sizeof(mid));

	ewrite_cap_reset();
	report(MOUSE_BTN_RIGHT, true, false, 0, 0, 0);
	TEST_ASSERT_EQUAL_MEMORY(right, ewrite_cap_data(), sizeof(right));
}

void test_mouse_report_sgr_press_release(void)
{
	set_mode(MODE_MOUSE_BTN, 1);
	report(MOUSE_BTN_LEFT, true, false, 0, 0, 0);
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<0;1;1M"));

	ewrite_cap_reset();
	report(MOUSE_BTN_LEFT, false, false, 0, 0, 0);
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<0;1;1m"));
}

void test_mouse_report_x10_suppresses_release_and_motion(void)
{
	set_mode(MODE_MOUSE_X10, 0);
	report(MOUSE_BTN_LEFT, false, false, 0, 0, 0);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());

	report(MOUSE_BTN_LEFT, true, true, 1, 1, 0);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());

	/* press still works */
	report(MOUSE_BTN_LEFT, true, false, 0, 0, 0);
	TEST_ASSERT_TRUE(ewrite_cap_length() > 0);
}

void test_mouse_report_1000_suppresses_motion(void)
{
	set_mode(MODE_MOUSE_BTN, 0);
	fx.term.mouse.pressed = (1 << MOUSE_BTN_LEFT);
	report(MOUSE_BTN_LEFT, false, true, 2, 2, 0);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());
}

void test_mouse_report_1002_motion_needs_button(void)
{
	set_mode(MODE_MOUSE_DRAG, 1);
	/* no button held → silent */
	fx.term.mouse.pressed = 0;
	report(MOUSE_BTN_LEFT, false, true, 1, 1, 0);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());

	/* left held → motion with 32|0 */
	fx.term.mouse.pressed = (1 << MOUSE_BTN_LEFT);
	report(MOUSE_BTN_LEFT, false, true, 1, 1, 0);
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<32;2;2M"));
}

void test_mouse_report_1003_idle_motion(void)
{
	set_mode(MODE_MOUSE_ANY, 1);
	fx.term.mouse.pressed = 0;
	report(MOUSE_BTN_LEFT, false, true, 3, 4, 0);
	/* Cb = 3|32 = 35 */
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<35;4;5M"));
}

void test_mouse_report_wheel_up_down_sgr(void)
{
	set_mode(MODE_MOUSE_BTN, 1);
	report(MOUSE_BTN_WHEEL_UP, true, false, 0, 0, 0);
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<64;1;1M"));

	ewrite_cap_reset();
	report(MOUSE_BTN_WHEEL_DOWN, true, false, 0, 0, 0);
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<65;1;1M"));
}

void test_mouse_report_classic_overflow_fail_closed(void)
{
	/* classic: cx+32 > 255 fails closed; SGR allows large grids.
	 * Need cols > 223 so clamp does not shrink the coordinate first. */
	fx.term.cols = 300;
	set_mode(MODE_MOUSE_BTN, 0);
	/* col 0-based 223 → wire 224 → 224+32=256 > 255 */
	report(MOUSE_BTN_LEFT, true, false, 223, 0, 0);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());

	set_mode(MODE_MOUSE_BTN, 1);
	report(MOUSE_BTN_LEFT, true, false, 223, 0, 0);
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<0;224;1M"));
}

void test_mouse_report_clamp_and_1based(void)
{
	set_mode(MODE_MOUSE_BTN, 1);
	report(MOUSE_BTN_LEFT, true, false, -1, 999, 0);
	/* clamp to (0,23) → wire (1,24) */
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<0;1;24M"));
}

void test_mouse_report_redundant_motion_filtered(void)
{
	set_mode(MODE_MOUSE_ANY, 1);
	fx.term.mouse.pressed = 0;
	report(MOUSE_BTN_LEFT, false, true, 1, 1, 0);
	TEST_ASSERT_TRUE(ewrite_cap_length() > 0);
	size_t first = ewrite_cap_length();

	/* identical motion → suppressed */
	report(MOUSE_BTN_LEFT, false, true, 1, 1, 0);
	TEST_ASSERT_EQUAL_UINT(first, ewrite_cap_length());

	/* new cell → second write */
	report(MOUSE_BTN_LEFT, false, true, 2, 1, 0);
	TEST_ASSERT_TRUE(ewrite_cap_length() > first);
}

void test_mouse_set_tracking_mode_mutex(void)
{
	mouse_set_tracking_mode(&fx.term, MODE_MOUSE_BTN);
	fx.term.mode |= MODE_MOUSE_SGR;
	TEST_ASSERT_TRUE((fx.term.mode & MODE_MOUSE_BTN) != 0);
	TEST_ASSERT_TRUE((fx.term.mode & MODE_MOUSE_SGR) != 0);

	mouse_set_tracking_mode(&fx.term, MODE_MOUSE_DRAG);
	TEST_ASSERT_TRUE((fx.term.mode & MODE_MOUSE_DRAG) != 0);
	TEST_ASSERT_TRUE((fx.term.mode & MODE_MOUSE_BTN) == 0);
	TEST_ASSERT_TRUE((fx.term.mode & MODE_MOUSE_SGR) != 0);
}

void test_mouse_handle_event_updates_mask_before_report(void)
{
	struct mouse_event_t press, motion;

	set_mode(MODE_MOUSE_DRAG, 1);
	press.button = MOUSE_BTN_LEFT;
	press.press = true;
	press.motion = false;
	press.col = 0;
	press.row = 0;
	press.mods = 0;
	mouse_handle_event(&fx.term, &press);
	TEST_ASSERT_TRUE((fx.term.mouse.pressed & (1 << MOUSE_BTN_LEFT)) != 0);

	ewrite_cap_reset();
	motion = press;
	motion.press = false;
	motion.motion = true;
	motion.col = 1;
	motion.row = 0;
	mouse_handle_event(&fx.term, &motion);
	/* motion with left held → Cb 32 */
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<32;2;1M"));
}

void test_mouse_handle_event_no_mode_no_report(void)
{
	struct mouse_event_t ev;

	fx.term.mode = MODE_RESET;
	ev.button = MOUSE_BTN_LEFT;
	ev.press = true;
	ev.motion = false;
	ev.col = 0;
	ev.row = 0;
	ev.mods = 0;
	mouse_handle_event(&fx.term, &ev);
	TEST_ASSERT_TRUE((fx.term.mouse.pressed & (1 << MOUSE_BTN_LEFT)) != 0);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());
}

void test_mouse_report_mods_shift_ctrl(void)
{
	set_mode(MODE_MOUSE_BTN, 1);
	report(MOUSE_BTN_LEFT, true, false, 0, 0, MOUSE_MOD_SHIFT | MOUSE_MOD_CTRL);
	/* Cb = 0|4|16 = 20 */
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<20;1;1M"));
}

/* ========== selection (M5) via mouse_process_event ========== */

void test_mouse_want_selection_modes(void)
{
	fx.term.mode = MODE_RESET;
	TEST_ASSERT_TRUE(mouse_want_selection(&fx.term, 0));

	fx.term.mode = MODE_MOUSE_BTN;
	TEST_ASSERT_FALSE(mouse_want_selection(&fx.term, 0));
	TEST_ASSERT_TRUE(mouse_want_selection(&fx.term, MOUSE_MOD_SHIFT));
}

void test_mouse_process_select_no_report_when_modes_off(void)
{
	fx.term.mode = MODE_RESET;
	event(MOUSE_BTN_LEFT, true, false, 0, 0, 0);
	TEST_ASSERT_TRUE(fx.term.mouse.sel_dragging);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());

	event(MOUSE_BTN_LEFT, false, true, 5, 0, 0);
	TEST_ASSERT_EQUAL_INT(5, fx.term.mouse.sel_end_col);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());

	event(MOUSE_BTN_LEFT, false, false, 5, 0, 0);
	TEST_ASSERT_FALSE(fx.term.mouse.sel_dragging);
	TEST_ASSERT_TRUE(fx.term.mouse.sel_visible);
}

void test_mouse_process_shift_select_suppresses_report(void)
{
	set_mode(MODE_MOUSE_BTN, 1);
	/* with Shift: selection, not report */
	event(MOUSE_BTN_LEFT, true, false, 1, 1, MOUSE_MOD_SHIFT);
	TEST_ASSERT_TRUE(fx.term.mouse.sel_dragging);
	TEST_ASSERT_EQUAL_UINT(0, ewrite_cap_length());
}

void test_mouse_process_tracking_without_shift_reports(void)
{
	set_mode(MODE_MOUSE_BTN, 1);
	event(MOUSE_BTN_LEFT, true, false, 0, 0, 0);
	TEST_ASSERT_FALSE(fx.term.mouse.sel_dragging);
	TEST_ASSERT_TRUE(ewrite_cap_streq("\033[<0;1;1M"));
}

void test_mouse_selection_extract_and_paste(void)
{
	fx.term.mode = MODE_RESET;
	term_fixture_put_ascii(&fx, 0, 0, 'H');
	term_fixture_put_ascii(&fx, 0, 1, 'i');
	term_fixture_put_ascii(&fx, 0, 2, '!');

	event(MOUSE_BTN_LEFT, true, false, 0, 0, 0);
	event(MOUSE_BTN_LEFT, false, true, 2, 0, 0);
	event(MOUSE_BTN_LEFT, false, false, 2, 0, 0);

	TEST_ASSERT_EQUAL_UINT(3, fx.term.mouse.sel_len);
	TEST_ASSERT_EQUAL_MEMORY("Hi!", fx.term.mouse.sel_text, 3);

	ewrite_cap_reset();
	event(MOUSE_BTN_MIDDLE, true, false, 0, 0, 0);
	TEST_ASSERT_TRUE(ewrite_cap_streq("Hi!"));
}

void test_mouse_selection_skips_next_to_wide(void)
{
	fx.term.mode = MODE_RESET;
	term_fixture_put_ascii(&fx, 0, 0, 'A');
	fx.storage[0][1].width = NEXT_TO_WIDE;
	fx.storage[0][1].glyphp = fx.term.glyph[SPACE];
	term_fixture_put_ascii(&fx, 0, 2, 'B');

	mouse_selection_begin(&fx.term, 0, 0);
	mouse_selection_update(&fx.term, 2, 0);
	mouse_selection_finish(&fx.term);
	TEST_ASSERT_EQUAL_MEMORY("AB", fx.term.mouse.sel_text, 2);
	TEST_ASSERT_EQUAL_UINT(2, fx.term.mouse.sel_len);
}

/* ========== runner ========== */

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_mouse_report_classic_left_press);
	RUN_TEST(test_mouse_report_classic_middle_right);
	RUN_TEST(test_mouse_report_sgr_press_release);
	RUN_TEST(test_mouse_report_x10_suppresses_release_and_motion);
	RUN_TEST(test_mouse_report_1000_suppresses_motion);
	RUN_TEST(test_mouse_report_1002_motion_needs_button);
	RUN_TEST(test_mouse_report_1003_idle_motion);
	RUN_TEST(test_mouse_report_wheel_up_down_sgr);
	RUN_TEST(test_mouse_report_classic_overflow_fail_closed);
	RUN_TEST(test_mouse_report_clamp_and_1based);
	RUN_TEST(test_mouse_report_redundant_motion_filtered);
	RUN_TEST(test_mouse_set_tracking_mode_mutex);
	RUN_TEST(test_mouse_handle_event_updates_mask_before_report);
	RUN_TEST(test_mouse_handle_event_no_mode_no_report);
	RUN_TEST(test_mouse_report_mods_shift_ctrl);

	RUN_TEST(test_mouse_want_selection_modes);
	RUN_TEST(test_mouse_process_select_no_report_when_modes_off);
	RUN_TEST(test_mouse_process_shift_select_suppresses_report);
	RUN_TEST(test_mouse_process_tracking_without_shift_reports);
	RUN_TEST(test_mouse_selection_extract_and_paste);
	RUN_TEST(test_mouse_selection_skips_next_to_wide);

	return UNITY_END();
}
