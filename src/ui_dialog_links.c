/**
 * @file ui_dialog_links.c
 * @brief Modal dead-link and heading anchor validator dialog (Alt+V).
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "ui_internal.h"
#include "editor.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINK_VALIDATOR_MAX 256

/** @brief Display a scrollable modal listing broken local file links and missing #anchors. */
bool ui_show_link_validator(Editor *ed)
{
	if (!ed) return false;

	LinkIssue *issues = (LinkIssue *)malloc(LINK_VALIDATOR_MAX * sizeof(LinkIssue));
	if (!issues) return false;

	size_t total_links = 0;
	size_t total_issues = editor_validate_links(ed, issues, LINK_VALIDATOR_MAX, &total_links);
	size_t shown_count = total_issues < LINK_VALIDATOR_MAX ? total_issues : LINK_VALIDATOR_MAX;

	if (total_issues == 0) {
		free(issues);
		editor_set_status(ed, "Link Validator: all %zu local links OK", total_links);
		return false;
	}

	int rows, cols, win_h, win_w, win_y, win_x;
	getmaxyx(stdscr, rows, cols);
	calc_file_dialog_geom(rows, cols, &win_h, &win_w, &win_y, &win_x);

	WINDOW *win = newwin(win_h, win_w, win_y, win_x);
	if (!win) {
		free(issues);
		return false;
	}
	keypad(win, TRUE);
	wbkgd(win, COLOR_PAIR(CP_HELP_BOX));
	curs_set(0);

	int sel = 0;
	int scroll = 0;
	bool jumped = false;

	while (1) {
		werase(win);
		box(win, 0, 0);

		char title_buf[96];
		snprintf(title_buf, sizeof(title_buf),
			 " Link Validator: %zu broken / %zu checked ", total_issues, total_links);
		int tx = (win_w - (int)strlen(title_buf)) / 2;
		if (tx < 1) tx = 1;
		wattron(win, COLOR_PAIR(CP_STATUS_BAR_DIRTY) | A_BOLD);
		mvwaddnstr(win, 0, tx, title_buf, win_w - 2);
		wattroff(win, COLOR_PAIR(CP_STATUS_BAR_DIRTY) | A_BOLD);

		int list_h = win_h - 4;
		if (list_h < 1) list_h = 1;
		if (sel < 0) sel = 0;
		if (sel >= (int)shown_count) sel = (int)shown_count - 1;
		if (sel < scroll) scroll = sel;
		if (sel >= scroll + list_h) scroll = sel - list_h + 1;

		for (int i = 0; i < list_h; ++i) {
			int idx = scroll + i;
			int y = 1 + i;
			if (idx >= (int)shown_count) break;

			const LinkIssue *it = &issues[idx];
			bool is_sel = (idx == sel);

			if (is_sel) {
				wattron(win, COLOR_PAIR(CP_STATUS_BAR_ACCENT) | A_REVERSE | A_BOLD);
				for (int x = 1; x < win_w - 1; ++x) mvwaddch(win, y, x, ' ');
				mvwaddstr(win, y, 2, "▶ ");
			} else {
				wattron(win, COLOR_PAIR(CP_HELP_BOX));
				mvwaddstr(win, y, 2, "  ");
			}

			char entry[420];
			snprintf(entry, sizeof(entry), "L%-4zu %s  [%s]",
				 it->row + 1, it->target, it->reason);
			if (win_w > 6) {
				mvwaddnstr(win, y, 4, entry, win_w - 6);
			}

			if (is_sel) {
				wattroff(win, COLOR_PAIR(CP_STATUS_BAR_ACCENT) | A_REVERSE | A_BOLD);
			} else {
				wattroff(win, COLOR_PAIR(CP_HELP_BOX));
			}
		}

		draw_box_hrule(win, win_h - 2, win_w);
		if (win_w > 4) {
			wattron(win, COLOR_PAIR(CP_MARKER) | A_DIM);
			mvwaddnstr(win, win_h - 1, 2,
				   " [Enter] Jump to Link  [↑/↓/PgUp/PgDn] Browse  [Esc/^C/q] Close ",
				   win_w - 4);
			wattroff(win, COLOR_PAIR(CP_MARKER) | A_DIM);
		}

		wrefresh(win);

		int ch = wgetch(win);
		if (ch == ERR) continue;
		if (ch == KEY_RESIZE) {
			delwin(win);
			ed->rendered_dirty = true;
			erase();
			ui_draw(ed);
			getmaxyx(stdscr, rows, cols);
			calc_file_dialog_geom(rows, cols, &win_h, &win_w, &win_y, &win_x);
			win = newwin(win_h, win_w, win_y, win_x);
			if (!win) {
				free(issues);
				return false;
			}
			keypad(win, TRUE);
			wbkgd(win, COLOR_PAIR(CP_HELP_BOX));
			curs_set(0);
			continue;
		}
		if (ch == 27 || ch == 'q' || ch == 'Q' || ch == CTRL_KEY('c') || ch == CTRL_KEY('g')) {
			break;
		} else if (ch == '\n' || ch == '\r') {
			editor_goto_line(ed, issues[sel].row + 1, issues[sel].col + 1);
			editor_set_status(ed, "Broken link (L%zu): %s (%s)",
					  issues[sel].row + 1, issues[sel].target, issues[sel].reason);
			jumped = true;
			break;
		} else if (ch == KEY_UP || ch == 'k' || ch == 'K') {
			if (sel > 0) sel--;
		} else if (ch == KEY_DOWN || ch == 'j' || ch == 'J') {
			if (sel + 1 < (int)shown_count) sel++;
		} else if (ch == KEY_PPAGE) {
			sel -= list_h;
			if (sel < 0) sel = 0;
		} else if (ch == KEY_NPAGE) {
			sel += list_h;
			if (sel >= (int)shown_count) sel = (int)shown_count - 1;
		} else if (ch == KEY_HOME) {
			sel = 0;
		} else if (ch == KEY_END) {
			sel = (int)shown_count - 1;
		}
	}

	free(issues);
	delwin(win);
	curs_set(1);
	touchwin(stdscr);
	ui_draw(ed);
	return jumped;
}
