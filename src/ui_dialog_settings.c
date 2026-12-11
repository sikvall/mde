/**
 * @file ui_dialog_settings.c
 * @brief Interactive modal dialog for configuring editor preferences and persisting config.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _XOPEN_SOURCE_EXTENDED 1
#include "ui_internal.h"
#include "editor.h"
#include "theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

enum {
	SET_WRAP_MODE = 0,
	SET_WRAP_COL,
	SET_TAB_SIZE,
	SET_MAKE_BACKUP,
	SET_SHOW_HINTS,
	SET_THEME,
	SET_SEARCH_CASE,
	SET_SEARCH_REGEX,
	SET_COUNT
};

static const char *hint_mode_label(HintBarMode mode)
{
	switch (mode) {
	case HINT_BAR_COMPACT:
		return "Compact (2 rows)";
	case HINT_BAR_HIDDEN:
		return "Hidden";
	case HINT_BAR_FULL:
	default:
		return "Full (5 rows)";
	}
}

static const char *wrap_mode_label(WrapMode mode)
{
	switch (mode) {
	case WRAP_MODE_HARD:
		return "Hard (break at column)";
	case WRAP_MODE_OFF:
		return "Off (horizontal scroll)";
	case WRAP_MODE_SOFT:
	default:
		return "Soft (visual wrap)";
	}
}

/** @brief Display an interactive Settings modal for wrap column, tab size, backup, and search modes. */
bool ui_dialog_settings(Editor *ed)
{
	if (!ed)
		return false;

	int rows, cols;
	getmaxyx(stdscr, rows, cols);
	int box_h = 18;
	int box_w = 60;
	if (box_h > rows - 2)
		box_h = rows - 2;
	if (box_w > cols - 2)
		box_w = cols - 2;
	if (box_h < 12 || box_w < 40)
		return false;

	int start_y = (rows - box_h) / 2;
	int start_x = (cols - box_w) / 2;

	WINDOW *win = newwin(box_h, box_w, start_y, start_x);
	if (!win)
		return false;
	keypad(win, TRUE);
	wbkgd(win, COLOR_PAIR(CP_HELP_BOX));
	curs_set(0);

	WrapMode wrap_mode = ed->wrap_mode;
	int wrap_col = ed->wrap_col;
	int tab_size = ed->tab_size;
	bool make_backup = ed->make_backup;
	HintBarMode hint_mode = ed->show_keybindings ? ed->hint_bar_mode : HINT_BAR_HIDDEN;
	int theme_id = ed->theme_id;
	int orig_theme_id = ed->theme_id;
	bool search_case = ed->search_case_sensitive;
	bool search_regex = ed->search_regex;

	char col_buf[16];
	snprintf(col_buf, sizeof(col_buf), "%d", wrap_col);
	char err_msg[96] = {0};

	int selected = 0;
	bool saved = false;

	while (1) {
		werase(win);
		box(win, 0, 0);

		wattron(win, COLOR_PAIR(CP_HEADER1) | A_BOLD);
		const char *title = "Editor Settings & Preferences";
		int tx = (box_w - (int)strlen(title)) / 2;
		if (tx < 2)
			tx = 2;
		mvwaddnstr(win, 1, tx, title, box_w - 4);
		wattroff(win, COLOR_PAIR(CP_HEADER1) | A_BOLD);

		draw_box_hrule(win, 2, box_w);

		const char *labels[SET_COUNT] = {
			"Wrap Mode",
			"Wrap Column (0/20-255)",
			"Tab / Indent Size",
			"Tilde Backup (~)",
			"Shortcut Hint Rows",
			"Color Theme",
			"Search Case-Sensitive",
			"Search Regex (ERE)"
		};

		for (int i = 0; i < SET_COUNT; ++i) {
			int y = 4 + i;
			if (y >= box_h - 3)
				break;

			char val_buf[48];
			switch (i) {
			case SET_WRAP_MODE:
				snprintf(val_buf, sizeof(val_buf), "< %s >", wrap_mode_label(wrap_mode));
				break;
			case SET_WRAP_COL:
				snprintf(val_buf, sizeof(val_buf), "[ %s ]", col_buf[0] ? col_buf : "0");
				break;
			case SET_TAB_SIZE:
				snprintf(val_buf, sizeof(val_buf), "< %d spaces >", tab_size);
				break;
			case SET_MAKE_BACKUP:
				snprintf(val_buf, sizeof(val_buf), "< %s >", make_backup ? "Enabled" : "Disabled");
				break;
			case SET_SHOW_HINTS:
				snprintf(val_buf, sizeof(val_buf), "< %s >", hint_mode_label(hint_mode));
				break;
			case SET_THEME:
				snprintf(val_buf, sizeof(val_buf), "< %s >", theme_display_name((ThemeId)theme_id));
				break;
			case SET_SEARCH_CASE:
				snprintf(val_buf, sizeof(val_buf), "< %s >", search_case ? "Case-Sensitive" : "Ignore Case");
				break;
			case SET_SEARCH_REGEX:
				snprintf(val_buf, sizeof(val_buf), "< %s >", search_regex ? "Enabled" : "Literal");
				break;
			default:
				val_buf[0] = '\0';
				break;
			}

			if (i == selected)
				wattron(win, COLOR_PAIR(CP_STATUS_BAR) | A_BOLD);
			else
				wattron(win, COLOR_PAIR(CP_HELP_BOX));

			mvwprintw(win, y, 2, " %-23s %-*.*s",
				  labels[i],
				  box_w - 29, box_w - 29, val_buf);

			if (i == selected)
				wattroff(win, COLOR_PAIR(CP_STATUS_BAR) | A_BOLD);
			else
				wattroff(win, COLOR_PAIR(CP_HELP_BOX));
		}

		if (err_msg[0] && box_h - 4 > 4 + SET_COUNT - 1) {
			wattron(win, COLOR_PAIR(CP_STATUS_BAR_DIRTY) | A_BOLD);
			mvwaddnstr(win, box_h - 4, 2, err_msg, box_w - 4);
			wattroff(win, COLOR_PAIR(CP_STATUS_BAR_DIRTY) | A_BOLD);
		}

		draw_box_hrule(win, box_h - 3, box_w);
		wattron(win, COLOR_PAIR(CP_MARKER) | A_DIM);
		const char *footer = "↑/↓: Select │ ←/→/Space: Change │ Enter/^S: Save │ Esc: Cancel";
		int fx = (box_w - (int)strlen(footer)) / 2;
		if (fx < 2)
			fx = 2;
		mvwaddnstr(win, box_h - 2, fx, footer, box_w - 4);
		wattroff(win, COLOR_PAIR(CP_MARKER) | A_DIM);

		wrefresh(win);

		int ch = wgetch(win);
		if (ch == ERR)
			continue;
		if (ch == KEY_RESIZE) {
			delwin(win);
			ed->rendered_dirty = true;
			erase();
			ui_draw(ed);
			getmaxyx(stdscr, rows, cols);
			box_h = 18;
			box_w = 60;
			if (box_h > rows - 2) box_h = rows - 2;
			if (box_w > cols - 2) box_w = cols - 2;
			if (box_h < 12) box_h = rows > 0 ? rows : 12;
			if (box_w < 40) box_w = cols > 0 ? cols : 40;
			start_y = (rows - box_h) / 2;
			start_x = (cols - box_w) / 2;
			if (start_y < 0) start_y = 0;
			if (start_x < 0) start_x = 0;
			win = newwin(box_h, box_w, start_y, start_x);
			if (!win) return false;
			keypad(win, TRUE);
			wbkgd(win, COLOR_PAIR(CP_HELP_BOX));
			curs_set(0);
			continue;
		}
		err_msg[0] = '\0';

		if (ch == 27 || ch == CTRL_KEY('c') || ch == 'q' || ch == 'Q') {
			if (theme_id != orig_theme_id) {
				theme_apply((ThemeId)orig_theme_id);
			}
			break;
		} else if (ch == '\n' || ch == '\r' || ch == CTRL_KEY('s')) {
			int parsed_col = 0;
			if (!editor_parse_wrap_col(col_buf[0] ? col_buf : "0", &parsed_col)) {
				snprintf(err_msg, sizeof(err_msg), "Invalid wrap column (use 0 or 20-255)");
				editor_set_status(ed, "Invalid wrap column (use 0 or 20-255)");
				continue;
			}
			ed->wrap_mode = wrap_mode;
			ed->wrap_col = parsed_col;
			ed->tab_size = tab_size;
			ed->make_backup = make_backup;
			ed->hint_bar_mode = hint_mode;
			ed->show_keybindings = (hint_mode != HINT_BAR_HIDDEN);
			ed->theme_id = theme_id;
			theme_apply((ThemeId)ed->theme_id);
			ed->search_case_sensitive = search_case;
			ed->search_regex = search_regex;
			if (ed->wrap_mode == WRAP_MODE_SOFT)
				ed->scroll_col = 0;
			ed->rendered_dirty = true;
			editor_save_config(ed);
			editor_set_status(ed, "Settings saved (wrap=%s/%d, tab=%d, theme=%s)",
					  wrap_mode == WRAP_MODE_HARD ? "hard" :
					  (wrap_mode == WRAP_MODE_OFF ? "off" : "soft"),
					  ed->wrap_col, ed->tab_size,
					  theme_display_name((ThemeId)ed->theme_id));
			saved = true;
			break;
		} else if (ch == KEY_UP || ch == CTRL_KEY('p')) {
			selected = (selected > 0) ? (selected - 1) : (SET_COUNT - 1);
		} else if (ch == KEY_DOWN || ch == CTRL_KEY('n') || ch == '\t') {
			selected = (selected + 1) % SET_COUNT;
		} else if (ch == KEY_LEFT || ch == KEY_RIGHT || ch == ' ') {
			int dir = (ch == KEY_LEFT) ? -1 : 1;
			switch (selected) {
			case SET_WRAP_MODE:
				wrap_mode = (WrapMode)(((int)wrap_mode + dir + 3) % 3);
				break;
			case SET_WRAP_COL: {
				int cur_c = atoi(col_buf);
				if (dir > 0) {
					if (cur_c == 0)
						cur_c = MDE_WRAP_COL_MIN;
					else if (cur_c < MDE_WRAP_COL_MAX)
						cur_c++;
				} else {
					if (cur_c <= MDE_WRAP_COL_MIN)
						cur_c = MDE_WRAP_COL_OFF;
					else
						cur_c--;
				}
				snprintf(col_buf, sizeof(col_buf), "%d", cur_c);
				break;
			}
			case SET_TAB_SIZE:
				tab_size += dir;
				if (tab_size < MDE_TAB_SIZE_MIN)
					tab_size = MDE_TAB_SIZE_MIN;
				if (tab_size > MDE_TAB_SIZE_MAX)
					tab_size = MDE_TAB_SIZE_MAX;
				break;
			case SET_MAKE_BACKUP:
				make_backup = !make_backup;
				break;
			case SET_SHOW_HINTS:
				hint_mode = (HintBarMode)(((int)hint_mode + dir + 3) % 3);
				break;
			case SET_THEME:
				theme_id = (theme_id + dir + (int)THEME_COUNT) % (int)THEME_COUNT;
				theme_apply((ThemeId)theme_id);
				wbkgd(win, COLOR_PAIR(CP_HELP_BOX));
				break;
			case SET_SEARCH_CASE:
				search_case = !search_case;
				break;
			case SET_SEARCH_REGEX:
				search_regex = !search_regex;
				break;
			default:
				break;
			}
		} else if (selected == SET_WRAP_COL && (ch == KEY_BACKSPACE || ch == 127 || ch == CTRL_KEY('h'))) {
			size_t clen = strlen(col_buf);
			if (clen > 0)
				col_buf[clen - 1] = '\0';
		} else if (selected == SET_WRAP_COL && isdigit((unsigned char)ch)) {
			size_t clen = strlen(col_buf);
			if (clen < 3) {
				col_buf[clen] = (char)ch;
				col_buf[clen + 1] = '\0';
			}
		}
	}

	delwin(win);
	clearok(stdscr, TRUE);
	touchwin(stdscr);
	ui_draw(ed);
	return saved;
}
