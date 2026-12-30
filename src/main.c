#include "config.h"
/**
 * @file main.c
 * @brief Application entry point, CLI option parsing, and Nano-compatible event loop.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _XOPEN_SOURCE_EXTENDED 1
#include "editor.h"
#include "backup.h"
#include "export.h"
#include "ui.h"
#include "theme.h"
#include "utf8.h"
#include "version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <limits.h>
#include <ctype.h>

/** Global editor state instance managed by the main event loop. */
static Editor g_editor;
static volatile sig_atomic_t g_signal_exit = 0;

/* =========================================================================
 * Signals & CLI Information
 * ========================================================================= */

/**
 * @brief Async-signal-safe handler recording termination signal for event loop exit.
 */
static void handle_sigint(int sig)
{
	g_signal_exit = sig;
}

/**
 * @brief Print command-line usage instructions and Nano-compatible keybindings.
 */
static void print_usage(const char *prog)
{
	printf("%s - %s\n\n", MDE_APP_NAME, MDE_DESCRIPTION);
	printf("Usage: %s [options] [filename.md]\n\n", prog);
	printf("Options:\n");
	printf("  -h, --help         Display this help message and exit\n");
	printf("  -v, --version      Output version and build information and exit\n");
	printf("  -w, --wrap <spec>  Set line wrap mode ('soft', 'hard', 'off', or 20-255; default soft)\n");
	printf("      --css <file>   Custom CSS stylesheet file or URL for HTML export\n\n");
	printf("Keybindings (Nano-compatible):\n");
	printf("  Ctrl+G / F1      Get Help overlay (Cheat Sheet, Markdown Guide & User Guide)\n");
	printf("  Ctrl+X           Exit editor (prompts if unsaved)\n");
	printf("  Ctrl+S           Save current file\n");
	printf("  Ctrl+O           Open file dialogue\n");
	printf("  Ctrl+W           Write Out (Save As file dialogue)\n");
	printf("  Ctrl+F / Ctrl+Q  Find forward / Search backward (Alt+C:Case, Alt+X:Regex)\n");
	printf("  Ctrl+R / Alt+R   Search and Replace (Yes / No / All; also Ctrl+\\)\n");
	printf("  Alt+W / F3       Repeat search (Shift+F3 repeats backward)\n");
	printf("  Ctrl+K / Ctrl+U  Cut (selection or line) / Paste (Uncut)\n");
	printf("  Alt+6            Copy (selection or line)\n");
	printf("  Alt+A / Ctrl+6   Set or unset selection mark (also Ctrl+Space)\n");
	printf("  Alt+U / Alt+E    Undo / Redo\n");
	printf("  Alt+Q / Alt+J    Reflow paragraph, list, ':' indent, quote, footnote, or table (soft unflow if no wrap col)\n");
	printf("  Ctrl+C           Display cursor location (Cancel in prompts)\n");
	printf("  Ctrl+/ / Alt+G   Go to line and optional column (also Alt+:)\n");
	printf("  Alt+M / F11 / ^] Jump to matching bracket or Markdown delimiter (also Alt+])\n");
	printf("  Alt+D            Document & selection statistics\n");
	printf("  Ctrl+Y / Ctrl+V  Previous Page / Next Page\n");
	printf("  Ctrl+A / Ctrl+E  Beginning / End of line\n");
	printf("  Ctrl+Left/Right  Jump backward / forward by word\n");
	printf("  Ctrl+B/P/N       Move Left / Up / Down (or Arrow keys)\n");
	printf("  Ctrl+H / Ctrl+D  Backspace / Delete character\n");
	printf("  Ctrl+L           Refresh screen\n");
	printf("  F2 / Alt+P       Cycle View Mode (Split / In-place / Preview)\n");
	printf("  F4 / Alt+L       Cycle line wrap mode (Hard / Off / Soft)\n");
	printf("  F5 / Alt+X       Open Export Menu (HTML, XML, EPUB, LaTeX, Man; includes linked files)\n");
	printf("  F6 / Alt+H       Insert hypertext file link [Label](file.md)\n");
	printf("  F7 / Alt+O       Follow file link, #heading anchor, or footnote ref/def\n");
	printf("  F8 / Alt+-       Navigate back to previous linked file or footnote\n");
	printf("  F9 / Alt+T       Open Document Outline (jump to heading)\n");
	printf("  Alt+N            Insert numbered Table of Contents (H1-H3) at cursor\n");
	printf("  F10 / F12 / M-K  Toggle bottom shortcut hint rows (hide / show)\n");
	printf("  Alt+I            Open Document & EPUB Metadata Editor\n");
	printf("  Alt+.            Open Settings & Preferences (wrap col, tab size, backup, search)\n");
	printf("  Ctrl+T           Toggle checkbox [- [ ] <-> - [x]]\n");
	printf("  Alt+B            Insert bold markers (**) or wrap selection\n");
	printf("  Alt+* / Alt+_    Insert italic markers (*) or wrap selection\n");
	printf("  Alt+C / Alt+`    Insert inline code markers (`) or wrap selection\n");
	printf("  Alt+S / Alt+~    Insert strikethrough markers (~~) or wrap selection\n");
	printf("  Alt+# / Alt+0-5  Cycle or toggle ATX heading level (H1-H6)\n");
	printf("  Enter            Smart list, task, and ':' indentation continuation\n");
	printf("  Tab / Shift+Tab  Indent / Unindent line or selection; navigate cells inside tables\n");
	printf("  Ins              Toggle Insert / Overwrite mode\n");
}

/**
 * @brief Print all application metadata, version, and build information from src/version.h.
 */
static void print_version(void)
{
	printf("%s (%s) version %s (%d.%d.%d)\n",
		   MDE_APP_NAME, MDE_APP_TITLE, MDE_VERSION_STRING,
		   MDE_VERSION_MAJOR, MDE_VERSION_MINOR, MDE_VERSION_PATCH);
	printf("Description: %s\n", MDE_DESCRIPTION);
	printf("Built:       %s %s\n", MDE_BUILD_DATE, MDE_BUILD_TIME);
	printf("Author:      %s\n", MDE_AUTHOR);
	printf("Maintainer:  %s\n", MDE_MAINTAINER);
}

/* =========================================================================
 * Interactive Command Helpers
 * ========================================================================= */

/**
 * @brief Guard any operation that destroys, replaces, or exits the current buffer.
 *
 * Whenever the current buffer has unsaved changes, prompts the user to save
 * (opening Write Out if untitled), discard, or cancel. If saving fails or the
 * user cancels, returns false so the caller preserves the current buffer.
 *
 * @param action_desc Short verb phrase shown in the prompt (e.g. "exit", "loading 'ch1.md'").
 * @return true if safe to proceed with replacing/exiting the buffer, false to abort.
 */
static bool confirm_buffer_destroy(const char *action_desc)
{
	if (!editor_has_unsaved_changes(&g_editor)) return true;

	int action = ui_confirm_unsaved(&g_editor, action_desc);
	if (action == 1) {
		if (!g_editor.buffer.file_path) {
			char save_path[PATH_MAX];
			if (ui_file_dialog(&g_editor, FILE_DIALOG_SAVE_AS, save_path, sizeof(save_path))) {
				return editor_save(&g_editor, save_path);
			}
			editor_set_status(&g_editor, "Cancelled");
			return false;
		}
		return editor_save(&g_editor, NULL);
	}
	if (action == -1) {
		editor_set_status(&g_editor, "Cancelled");
	} else if (action == 0 && g_editor.buffer.file_path) {
		/* User explicitly discarded unsaved changes: clean up orphaned #file# autosave */
		backup_remove_autosave(g_editor.buffer.file_path);
	}
	return (action == 0);
}

/**
 * @brief Confirm saving or discarding unsaved edits before loading another file.
 * @param target_path Optional destination file path shown in the prompt.
 * @return true if safe to proceed, false if the user cancelled or save failed.
 */
static bool confirm_switch_file(const char *target_path)
{
	if (!editor_has_unsaved_changes(&g_editor)) return true;

	char action_desc[128];
	if (target_path && target_path[0]) {
		const char *slash = strrchr(target_path, '/');
		const char *base = slash ? (slash + 1) : target_path;
		snprintf(action_desc, sizeof(action_desc), "loading '%s'", base);
	} else {
		snprintf(action_desc, sizeof(action_desc), "switching file");
	}
	return confirm_buffer_destroy(action_desc);
}

/**
 * @brief Open the file picker to insert a relative Markdown hyperlink at the cursor.
 */
static void handle_insert_file_link(void)
{
	char link_path[PATH_MAX];
	if (ui_file_dialog(&g_editor, FILE_DIALOG_LINK, link_path, sizeof(link_path))) {
		editor_insert_file_link(&g_editor, link_path);
	}
}

/**
 * @brief Follow a local Markdown file link or `#heading` anchor under the cursor.
 *
 * When following the link loads a different file and the current buffer has
 * unsaved modifications, prompts the user to save or discard changes first.
 */
static void handle_follow_link(void)
{
	char target_path[PATH_MAX] = {0};
	if (editor_link_will_switch_file(&g_editor, target_path, sizeof(target_path))) {
		if (!confirm_switch_file(target_path)) {
			return;
		}
	}
	editor_follow_link(&g_editor);
}

/**
 * @brief Return to the previously visited linked file in navigation history.
 */
static void handle_navigate_back(void)
{
	if (g_editor.link_history_count == 0) {
		editor_set_status(&g_editor, "No previous file in link history");
		return;
	}
	const char *prev_path = g_editor.link_history[g_editor.link_history_count - 1].file_path;
	if (!confirm_switch_file(prev_path)) return;
	editor_navigate_back(&g_editor);
}


/**
 * @brief Prompt the user for a 1-based line number and optional column to jump to.
 */
static void prompt_goto_line(void)
{
	char goto_buf[64];
	if (ui_prompt(&g_editor, "Enter line number[, column]", goto_buf, sizeof(goto_buf))) {
		char *p = goto_buf;
		while (*p == ' ' || *p == '\t') p++;
		char *end1 = NULL;
		unsigned long ln = strtoul(p, &end1, 10);
		if (end1 != p && ln > 0) {
			unsigned long col = 1;
			while (*end1 == ' ' || *end1 == '\t' || *end1 == ',' || *end1 == ':') end1++;
			if (*end1 != '\0') {
				char *end2 = NULL;
				unsigned long c = strtoul(end1, &end2, 10);
				if (end2 != end1 && c > 0) col = c;
			}
			editor_goto_line(&g_editor, (size_t)ln, (size_t)col);
		} else {
			editor_set_status(&g_editor, "Invalid line number");
		}
	}
}

/* =========================================================================
 * Input Event Dispatch (Mouse, Meta/Alt, Control & Printable Keys)
 * ========================================================================= */

/**
 * @brief Map screen coordinates from a mouse click to buffer cursor row and col.
 *
 * Translates click (x, y) coordinates into buffer coordinates, accounting
 * for active view mode (editor, split, or preview) and line number gutter.
 *
 * @param click_x Screen horizontal coordinate.
 * @param click_y Screen vertical coordinate.
 */
static void set_cursor_from_click(int click_x, int click_y, bool is_click_or_release)
{
	int num_hints = ui_get_active_hint_rows(&g_editor, g_editor.screen_rows);
	int text_max_y = g_editor.screen_rows - num_hints - 1;

	if (click_y >= 1 && click_y < text_max_y) {
		int split_col = g_editor.screen_cols / 2;
		bool in_preview = (g_editor.view_mode == VIEW_PREVIEW) ||
						  (g_editor.view_mode == VIEW_SPLIT && click_x > split_col);

		if (in_preview) {
			size_t rend_idx = g_editor.preview_scroll_row + (size_t)(click_y - 1);
			if (rend_idx < g_editor.rendered_doc.count) {
				size_t target_row = g_editor.rendered_doc.lines[rend_idx].source_row;
				if (target_row < buffer_line_count(&g_editor.buffer)) {
					editor_break_undo_group(&g_editor);
					g_editor.cursor_row = target_row;
					const char *l = buffer_line(&g_editor.buffer, target_row);
					int offset_x = (g_editor.view_mode == VIEW_SPLIT) ? (split_col + 1) : 0;
					int target_vcol = click_x >= offset_x + 2 ? (click_x - offset_x - 2) : 0;
					g_editor.cursor_col = utf8_col_to_byte_tabs(l, target_vcol, g_editor.tab_size);
					editor_sync_target_col(&g_editor);

					if (is_click_or_release && !editor_has_selection(&g_editor)) {
						char link_target[PATH_MAX];
						char anchor[128];
						if (editor_extract_link_at_cursor(&g_editor, link_target, sizeof(link_target), anchor, sizeof(anchor)) ||
							editor_is_footnote_at_cursor(&g_editor)) {
							handle_follow_link();
						}
					}
				}
			}
		} else {
			size_t total_lines = buffer_line_count(&g_editor.buffer);
			int digits = 1;
			size_t tmp = total_lines;
			while (tmp >= 10) { digits++; tmp /= 10; }
			if (digits < 3) digits = 3;
			int gutter = digits + 4;

			if (g_editor.wrap_mode == WRAP_MODE_SOFT) {
				int content_w = g_editor.editor_width - gutter;
				if (content_w < 1) content_w = 1;

				int target_y = click_y - 1;
				int cur_y = 0;
				size_t found_row = g_editor.scroll_row;
				int found_subline = 0;
				bool found = false;

				for (size_t r = g_editor.scroll_row; r < total_lines; ++r) {
					int r_vrows = editor_line_visual_rows(&g_editor, r, content_w);
					int skip = (r == g_editor.scroll_row && g_editor.scroll_subline > 0)
						? g_editor.scroll_subline : 0;
					if (skip >= r_vrows) skip = r_vrows - 1;
					int vis_rows = r_vrows - skip;

					if (target_y >= cur_y && target_y < cur_y + vis_rows) {
						found_row = r;
						found_subline = skip + (target_y - cur_y);
						found = true;
						break;
					}
					cur_y += vis_rows;
				}

				if (found && found_row < total_lines) {
					editor_break_undo_group(&g_editor);
					g_editor.cursor_row = found_row;
					int offset_x = (click_x >= gutter) ? (click_x - gutter) : 0;
					g_editor.cursor_col = editor_soft_wrap_col_to_byte(&g_editor, found_row,
																	   found_subline, offset_x, content_w);
					editor_sync_target_col(&g_editor);
				}
			} else {
				size_t target_row = g_editor.scroll_row + (size_t)(click_y - 1);
				if (target_row < total_lines) {
					editor_break_undo_group(&g_editor);
					g_editor.cursor_row = target_row;
					const char *l = buffer_line(&g_editor.buffer, target_row);
					int target_vcol = (click_x >= gutter) ? (click_x - gutter + (int)g_editor.scroll_col) : 0;
					g_editor.cursor_col = utf8_col_to_byte_tabs(l, target_vcol, g_editor.tab_size);
					editor_sync_target_col(&g_editor);
				}
			}
		}
	}
}

static void handle_key_event(int ch, char *search_buf, size_t search_cap,
			     bool *last_search_forward);

/**
 * @brief Dispatch an editor command triggered by clicking a bottom shortcut hint badge.
 */
static bool dispatch_clicked_hint(const char *key, char *search_buf, size_t search_cap,
				  bool *last_search_forward)
{
	if (!key || !key[0]) return false;

	if (strcmp(key, "^S") == 0) {
		handle_key_event(CTRL_KEY('s'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^O") == 0) {
		handle_key_event(CTRL_KEY('o'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^R") == 0) {
		handle_key_event(CTRL_KEY('r'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^X") == 0) {
		handle_key_event(CTRL_KEY('x'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^G") == 0) {
		handle_key_event(CTRL_KEY('g'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^W") == 0) {
		handle_key_event(CTRL_KEY('w'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^F") == 0) {
		handle_key_event(CTRL_KEY('f'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^K") == 0) {
		handle_key_event(CTRL_KEY('k'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^U") == 0) {
		handle_key_event(CTRL_KEY('u'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^T") == 0) {
		handle_key_event(CTRL_KEY('t'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "^C") == 0) {
		handle_key_event(CTRL_KEY('c'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F2") == 0) {
		handle_key_event(KEY_F(2), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F3") == 0) {
		handle_key_event(KEY_F(3), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F4") == 0) {
		handle_key_event(KEY_F(4), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F5") == 0) {
		handle_key_event(KEY_F(5), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F6") == 0) {
		handle_key_event(KEY_F(6), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F7") == 0) {
		handle_key_event(KEY_F(7), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F8") == 0) {
		handle_key_event(KEY_F(8), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F9") == 0) {
		handle_key_event(KEY_F(9), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "F10") == 0) {
		handle_key_event(KEY_F(10), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "M-U") == 0) {
		editor_undo(&g_editor);
	} else if (strcmp(key, "M-E") == 0) {
		editor_redo(&g_editor);
	} else if (strcmp(key, "M-A") == 0) {
		editor_toggle_mark(&g_editor);
	} else if (strcmp(key, "M-6") == 0) {
		if (editor_has_selection(&g_editor)) editor_copy(&g_editor);
		else editor_copy_line(&g_editor);
	} else if (strcmp(key, "M-G") == 0) {
		handle_key_event(CTRL_KEY('_'), search_buf, search_cap, last_search_forward);
	} else if (strcmp(key, "M-M") == 0) {
		editor_jump_matching_pair(&g_editor);
	} else if (strcmp(key, "M-B") == 0) {
		editor_wrap_format(&g_editor, "**");
	} else if (strcmp(key, "M-*") == 0) {
		editor_wrap_format(&g_editor, "*");
	} else if (strcmp(key, "M-`") == 0) {
		editor_wrap_format(&g_editor, "`");
	} else if (strcmp(key, "M-S") == 0) {
		editor_wrap_format(&g_editor, "~~");
	} else if (strcmp(key, "M-Q") == 0) {
		editor_reflow_paragraph(&g_editor);
	} else if (strcmp(key, "M-I") == 0) {
		ui_dialog_metadata(&g_editor);
	} else if (strcmp(key, "M-R") == 0) {
		ui_search_and_replace(&g_editor, search_buf, search_cap);
	} else if (strcmp(key, "M-D") == 0) {
		ui_show_document_stats(&g_editor);
	} else if (strcmp(key, "Tab") == 0) {
		editor_indent(&g_editor);
	} else if (strcmp(key, "M-{") == 0) {
		editor_unindent(&g_editor);
	} else if (strcmp(key, "Esc") == 0) {
		editor_clear_mark(&g_editor);
	} else {
		return false;
	}
	return true;
}

/**
 * @brief Handle ncurses mouse wheel scrolling, drag selection, hint clicks, and paste.
 */
static void handle_mouse_event(char *search_buf, size_t search_cap, bool *last_search_forward)
{
	MEVENT mevent;
	if (getmouse(&mevent) != OK) return;

	if (mevent.bstate & BUTTON4_PRESSED) {
		editor_move_up(&g_editor);
		editor_move_up(&g_editor);
	} else if (mevent.bstate & BUTTON5_PRESSED) {
		editor_move_down(&g_editor);
		editor_move_down(&g_editor);
	} else if (mevent.bstate & BUTTON1_PRESSED) {
		if (ui_hit_test_shortcut_hint(&g_editor, mevent.x, mevent.y) != NULL) {
			return;
		}
		set_cursor_from_click(mevent.x, mevent.y, false);
		int split_col = g_editor.screen_cols / 2;
		bool in_preview = (g_editor.view_mode == VIEW_PREVIEW) ||
						  (g_editor.view_mode == VIEW_SPLIT && mevent.x > split_col);
		if (!in_preview) {
			editor_set_mark(&g_editor);
		}
	} else if (mevent.bstate & (BUTTON1_RELEASED | BUTTON1_CLICKED)) {
		const char *clicked_key = ui_hit_test_shortcut_hint(&g_editor, mevent.x, mevent.y);
		if (clicked_key) {
			dispatch_clicked_hint(clicked_key, search_buf, search_cap, last_search_forward);
			return;
		}
		set_cursor_from_click(mevent.x, mevent.y, true);
		if (editor_has_selection(&g_editor)) {
			editor_copy(&g_editor);
		}
	} else if (mevent.bstate & (BUTTON2_CLICKED | BUTTON3_CLICKED
#ifdef BUTTON2_PRESSED
		| BUTTON2_PRESSED
#endif
#ifdef BUTTON3_PRESSED
		| BUTTON3_PRESSED
#endif
	)) {
		set_cursor_from_click(mevent.x, mevent.y, false);
		editor_paste(&g_editor);
	}
}

/** @brief Read bracketed paste payload until ESC[201~ and paste atomically. */
static void handle_bracketed_paste(void)
{
	size_t cap = 4096;
	size_t len = 0;
	char *buf = (char *)malloc(cap);
	if (!buf)
		return;

	static const char end_seq[] = "\033[201~";
	const size_t end_len = sizeof(end_seq) - 1;
	size_t match = 0;

	while (1) {
		int c = getch();
		if (c == ERR)
			break;

		if (c == (unsigned char)end_seq[match]) {
			match++;
			if (match == end_len)
				break;
			continue;
		}

		if (match > 0) {
			if (len + match + 2 >= cap) {
				cap = (len + match + 64) * 2;
				char *nb = (char *)realloc(buf, cap);
				if (!nb) {
					free(buf);
					return;
				}
				buf = nb;
			}
			memcpy(buf + len, end_seq, match);
			len += match;
			match = 0;
			if (c == (unsigned char)end_seq[0]) {
				match = 1;
				continue;
			}
		}

		if (c == '\r') {
			/* Normalize CR or CRLF to LF */
			nodelay(stdscr, TRUE);
			int peek = getch();
			nodelay(stdscr, FALSE);
			if (peek != '\n' && peek != ERR)
				ungetch(peek);
			c = '\n';
		}

		if (c >= 0 && c <= 255) {
			if (len + 2 >= cap) {
				cap *= 2;
				char *nb = (char *)realloc(buf, cap);
				if (!nb) {
					free(buf);
					return;
				}
				buf = nb;
			}
			buf[len++] = (char)c;
		}
	}

	buf[len] = '\0';
	if (len > 0) {
		editor_paste_text(&g_editor, buf, len);
		editor_set_status(&g_editor, "Pasted %zu bytes", len);
	}
	free(buf);
}

/** @brief Check for and handle an autosave recovery file (#filename#) for path. */
static void check_autosave_recovery(const char *path)
{
	if (!path || !path[0])
		return;
	if (!backup_has_autosave(path, NULL, 0))
		return;

	ui_draw(&g_editor);
	int choice = ui_confirm_recover(&g_editor, path);
	if (choice == 1) {
		editor_recover_autosave(&g_editor, path);
	} else if (choice == 0) {
		backup_remove_autosave(path);
		editor_set_status(&g_editor, "Discarded autosave for %s", path);
	}
}

/**
 * @brief Check whether the currently open file changed on disk in the background.
 *
 * If the buffer has no unsaved edits, silently reloads from disk while trying
 * to preserve cursor and viewport position. If the buffer is modified, prompts
 * the user to either reload from disk or keep the modified buffer.
 *
 * @return true if the buffer was reloaded or the user was prompted (screen needs redraw).
 */
static bool check_external_file_change(void)
{
	if (!buffer_file_changed_on_disk(&g_editor.buffer)) {
		return false;
	}

	if (!editor_has_unsaved_changes(&g_editor)) {
		return editor_reload(&g_editor, true);
	}

	if (ui_confirm_reload(&g_editor)) {
		editor_reload(&g_editor, false);
	} else {
		buffer_refresh_disk_stat(&g_editor.buffer);
		const char *path = g_editor.buffer.file_path;
		const char *slash = path ? strrchr(path, '/') : NULL;
		const char *base = (slash && slash[1]) ? (slash + 1) : (path ? path : "[No Name]");
		editor_set_status(&g_editor, "Kept modified buffer (%s)", base);
	}
	return true;
}

static void handle_meta_key(char *search_buf, size_t search_cap, bool *last_search_forward)
{
	nodelay(stdscr, TRUE);
	int next = getch();
	nodelay(stdscr, FALSE);

	if (next == ERR) {
		/* Standalone Escape keypress: clear active selection mark */
		if (g_editor.mark_active) {
			editor_clear_mark(&g_editor);
		}
		return;
	}

	if (next == '[') {
		char seq[16] = {0};
		size_t idx = 0;
		nodelay(stdscr, TRUE);
		int c;
		while ((c = getch()) != ERR && idx + 1 < sizeof(seq)) {
			seq[idx++] = (char)c;
			if (isalpha((unsigned char)c) || c == '~') break;
		}
		nodelay(stdscr, FALSE);

		if (strcmp(seq, "1;5H") == 0 || strcmp(seq, "7;5~") == 0 || strcmp(seq, "1~") == 0) {
			editor_move_doc_start(&g_editor);
			return;
		} else if (strcmp(seq, "1;5F") == 0 || strcmp(seq, "8;5~") == 0 || strcmp(seq, "4~") == 0) {
			editor_move_doc_end(&g_editor);
			return;
		} else if (strcmp(seq, "1;5D") == 0 || strcmp(seq, "1;3D") == 0) {
			editor_move_word_left(&g_editor);
			return;
		} else if (strcmp(seq, "1;5C") == 0 || strcmp(seq, "1;3C") == 0) {
			editor_move_word_right(&g_editor);
			return;
		} else if (strcmp(seq, "H") == 0) {
			editor_move_home(&g_editor);
			return;
		} else if (strcmp(seq, "F") == 0) {
			editor_move_end(&g_editor);
			return;
		} else if (strcmp(seq, "3~") == 0) {
			editor_delete(&g_editor);
			return;
		} else if (strcmp(seq, "47;5u") == 0 || strcmp(seq, "47;6u") == 0 || strcmp(seq, "31;5u") == 0) {
			prompt_goto_line();
			return;
		} else if (strcmp(seq, "93;5u") == 0 || strcmp(seq, "93;6u") == 0 || strcmp(seq, "29~") == 0 || strcmp(seq, "23~") == 0) {
			editor_jump_matching_pair(&g_editor);
			return;
		} else if (strcmp(seq, "200~") == 0) {
			handle_bracketed_paste();
			return;
		} else if (strcmp(seq, "1;2R") == 0) {
			if (search_buf[0]) {
				*last_search_forward = false;
				editor_search_find_next(&g_editor, search_buf, false);
			}
			return;
		}
	} else if (next == 'O') {
		nodelay(stdscr, TRUE);
		int c = getch();
		nodelay(stdscr, FALSE);
		if (c == 'H') {
			editor_move_home(&g_editor);
			return;
		} else if (c == 'F') {
			editor_move_end(&g_editor);
			return;
		}
	}

	switch (next) {
	case 'u':
	case 'U':
		editor_undo(&g_editor);
		break;
	case 'e':
	case 'E':
		editor_redo(&g_editor);
		break;
	case 'a':
	case 'A':
		editor_toggle_mark(&g_editor);
		break;
	case '6':
		if (editor_has_selection(&g_editor)) {
			editor_copy(&g_editor);
		} else {
			editor_copy_line(&g_editor);
		}
		break;
	case 'w':
	case 'W':
		if (search_buf[0]) {
			*last_search_forward = true;
			editor_search_find_next(&g_editor, search_buf, true);
		} else {
			editor_set_status(&g_editor, "No previous search string");
		}
		break;
	case 'q':
	case 'Q':
	case 'j':
	case 'J':
		editor_reflow_paragraph(&g_editor);
		break;
	case 'r':
	case 'R':
		ui_search_and_replace(&g_editor, search_buf, search_cap);
		break;
	case 't':
	case 'T':
		ui_show_outline(&g_editor);
		break;
	case 'n':
	case 'N':
		editor_insert_toc(&g_editor);
		break;
	case 'g':
	case 'G':
		prompt_goto_line();
		break;
	case '\\':
		editor_move_doc_start(&g_editor);
		break;
	case '/':
		editor_move_doc_end(&g_editor);
		break;
	case '}':
		editor_indent(&g_editor);
		break;
	case '{':
		editor_unindent(&g_editor);
		break;
	case 'p':
	case 'P':
		editor_cycle_view_mode(&g_editor);
		break;
	case 'l':
	case 'L':
		editor_cycle_wrap_mode(&g_editor);
		break;
	case 'b':
	case 'B':
		editor_wrap_format(&g_editor, "**");
		break;
	case '*':
	case '_':
		editor_wrap_format(&g_editor, "*");
		break;
	case 'c':
	case 'C':
	case '`':
		editor_wrap_format(&g_editor, "`");
		break;
	case 's':
	case 'S':
	case '~':
		editor_wrap_format(&g_editor, "~~");
		break;
	case '#':
	case '0':
		editor_cycle_heading(&g_editor, 0);
		break;
	case '1':
	case '2':
	case '3':
	case '4':
	case '5':
		editor_cycle_heading(&g_editor, next - '0');
		break;
	case '.':
		ui_dialog_settings(&g_editor);
		break;
	case 'x':
	case 'X':
		ui_export_menu(&g_editor);
		break;
	case 'h':
	case 'H':
		handle_insert_file_link();
		break;
	case 'o':
	case 'O':
		handle_follow_link();
		break;
	case '-':
		handle_navigate_back();
		break;
	case 'd':
	case 'D':
		ui_show_document_stats(&g_editor);
		break;
	case 'i':
	case 'I':
		ui_dialog_metadata(&g_editor);
		break;
	case 'v':
	case 'V':
		ui_show_link_validator(&g_editor);
		break;
	case 'm':
	case 'M':
		editor_jump_matching_pair(&g_editor);
		break;
	case ':':
		prompt_goto_line();
		break;
	case ']':
		editor_jump_matching_pair(&g_editor);
		break;
	case 'k':
	case 'K':
		editor_toggle_keybindings(&g_editor);
		g_editor.rendered_dirty = true;
		clearok(stdscr, TRUE);
		erase();
		break;
	default:
		break;
	}
}

/**
 * @brief Dispatch a single control, function, navigation, or UTF-8 character key event.
 */
static void handle_key_event(int ch, char *search_buf, size_t search_cap,
							 bool *last_search_forward)
{
	if (ch == CTRL_KEY('x')) {
		/* Exit requested (Nano ^X): prompt to save if buffer has unsaved changes */
		if (confirm_buffer_destroy("exit")) {
			g_editor.quit_requested = true;
		}
	} else if (ch == CTRL_KEY('s')) {
		/* Save current file directly (Nano ^S) */
		if (!g_editor.buffer.file_path) {
			char save_path[PATH_MAX];
			if (ui_file_dialog(&g_editor, FILE_DIALOG_SAVE_AS, save_path, sizeof(save_path))) {
				editor_save(&g_editor, save_path);
			}
		} else if (buffer_file_changed_on_disk(&g_editor.buffer) && ui_confirm_reload(&g_editor)) {
			editor_reload(&g_editor, false);
		} else {
			editor_save(&g_editor, NULL);
		}
	} else if (ch == CTRL_KEY('o')) {
		/* Open file dialog (^O) */
		char open_path[PATH_MAX];
		if (ui_file_dialog(&g_editor, FILE_DIALOG_OPEN, open_path, sizeof(open_path))) {
			if (confirm_switch_file(open_path)) {
				if (editor_open(&g_editor, open_path)) {
					check_autosave_recovery(open_path);
				}
			}
		}
	} else if (ch == CTRL_KEY('w')) {
		/* Write Out / Save As file dialog (^W) */
		char save_path[PATH_MAX];
		if (ui_file_dialog(&g_editor, FILE_DIALOG_SAVE_AS, save_path, sizeof(save_path))) {
			editor_save(&g_editor, save_path);
		}
	} else if (ch == CTRL_KEY('g') || ch == KEY_F(1)) {
		/* Get Help overlay (Nano ^G / F1) */
		ui_show_help(&g_editor);
	} else if (ch == CTRL_KEY('f')) {
		/* Find: Search forward (^F) */
		if (ui_prompt(&g_editor, "Search", search_buf, search_cap)) {
			*last_search_forward = true;
			editor_search_find_next(&g_editor, search_buf, true);
		} else {
			g_editor.search_active = false;
		}
	} else if (ch == CTRL_KEY('q')) {
		/* Search backward (^Q) */
		if (ui_prompt(&g_editor, "Search Backward", search_buf, search_cap)) {
			*last_search_forward = false;
			editor_search_find_next(&g_editor, search_buf, false);
		} else {
			g_editor.search_active = false;
		}
	} else if (ch == CTRL_KEY('r') || ch == CTRL_KEY('\\')) {
		/* Search and Replace (^R / ^\) */
		ui_search_and_replace(&g_editor, search_buf, search_cap);
	} else if (ch == KEY_F(3)) {
		if (search_buf[0]) {
			editor_search_find_next(&g_editor, search_buf, *last_search_forward);
		}
	} else if (ch == KEY_F(15)) {
		if (search_buf[0]) {
			*last_search_forward = false;
			editor_search_find_next(&g_editor, search_buf, false);
		} else {
			editor_set_status(&g_editor, "No previous search string");
		}
	} else if (ch == CTRL_KEY('k')) {
		/* Cut active selection, or cut entire current line if no mark is set (Nano ^K) */
		if (editor_has_selection(&g_editor)) {
			editor_cut(&g_editor);
		} else {
			editor_cut_line(&g_editor);
		}
	} else if (ch == CTRL_KEY('u')) {
		/* Paste / Uncut from clipboard (Nano ^U) */
		editor_paste(&g_editor);
	} else if (ch == CTRL_KEY('c')) {
		/* Report cursor location (Nano ^C) */
		editor_report_position(&g_editor);
	} else if (ch == CTRL_KEY('l')) {
		/* Refresh / redraw screen (Nano ^L) */
		g_editor.rendered_dirty = true;
		clearok(stdscr, TRUE);
		erase();
	} else if (ch == CTRL_KEY('_')) {
		/* Go to line (Nano ^_ / ^/) */
		prompt_goto_line();
	} else if (ch == 0 || ch == CTRL_KEY('^')) {
		/* Set / unset selection mark (Nano ^^ / Ctrl+Space) */
		editor_toggle_mark(&g_editor);
	} else if (ch == CTRL_KEY('t')) {
		/* Toggle Markdown task checkbox [- [ ] <-> - [x]] */
		editor_toggle_checkbox(&g_editor);
	} else if (ch == KEY_F(2)) {
		editor_cycle_view_mode(&g_editor);
	} else if (ch == KEY_F(4)) {
		editor_cycle_wrap_mode(&g_editor);
	} else if (ch == KEY_F(5)) {
		ui_export_menu(&g_editor);
	} else if (ch == KEY_F(6)) {
		handle_insert_file_link();
	} else if (ch == KEY_F(7)) {
		handle_follow_link();
	} else if (ch == CTRL_KEY(']') || ch == KEY_F(11)) {
		editor_jump_matching_pair(&g_editor);
	} else if (ch == KEY_F(8)) {
		handle_navigate_back();
	} else if (ch == KEY_F(9)) {
		ui_show_outline(&g_editor);
	} else if (ch == KEY_F(10) || ch == KEY_F(12)) {
		editor_toggle_keybindings(&g_editor);
		g_editor.rendered_dirty = true;
		clearok(stdscr, TRUE);
		erase();
	} else if (ch == KEY_LEFT || ch == CTRL_KEY('b')) {
		editor_move_left(&g_editor);
	} else if (ch == KEY_RIGHT) {
		editor_move_right(&g_editor);
	} else if (ch == KEY_UP || ch == CTRL_KEY('p')) {
		editor_move_up(&g_editor);
	} else if (ch == KEY_DOWN || ch == CTRL_KEY('n')) {
		editor_move_down(&g_editor);
	} else if (ch == KEY_HOME || ch == CTRL_KEY('a')) {
		editor_move_home(&g_editor);
	} else if (ch == KEY_END || ch == CTRL_KEY('e')) {
		editor_move_end(&g_editor);
	} else if (ch == KEY_PPAGE || ch == CTRL_KEY('y')) {
		editor_move_page_up(&g_editor);
	} else if (ch == KEY_NPAGE || ch == CTRL_KEY('v')) {
		editor_move_page_down(&g_editor);
	} else if (ch == KEY_BACKSPACE || ch == 127 || ch == CTRL_KEY('h')) {
		editor_backspace(&g_editor);
	} else if (ch == KEY_DC || ch == CTRL_KEY('d')) {
		editor_delete(&g_editor);
	} else if (ch == '\n' || ch == '\r') {
		editor_smart_enter(&g_editor);
	} else if (ch == '\t') {
		if (!editor_has_selection(&g_editor) && editor_table_jump_cell(&g_editor, true)) {
			/* Handled as Markdown table cell navigation */
		} else {
			editor_indent(&g_editor);
		}
	} else if (ch == KEY_BTAB) {
		if (!editor_has_selection(&g_editor) && editor_table_jump_cell(&g_editor, false)) {
			/* Handled as Markdown table cell navigation */
		} else {
			editor_unindent(&g_editor);
		}
	} else if (ch == KEY_IC
#ifdef KEY_SIC
			   || ch == KEY_SIC
#endif
			   ) {
		editor_toggle_insert_mode(&g_editor);
	} else if (ch >= 0xC0 && ch <= 0xFF) {
		/* Multi-byte UTF-8 sequence leading byte */
		char utf8_buf[8] = {0};
		utf8_buf[0] = (char)ch;
		size_t ulen = utf8_char_len((unsigned char)ch);
		if (ulen >= sizeof(utf8_buf)) ulen = sizeof(utf8_buf) - 1;
		size_t actual_len = 1;
		for (size_t b = 1; b < ulen; ++b) {
			int next_b = getch();
			if (next_b == ERR) break;
			utf8_buf[actual_len++] = (char)next_b;
		}
		editor_insert_char(&g_editor, utf8_buf, actual_len);
	} else if (ch >= 32 && ch <= 126) {
		/* Printable ASCII character */
		char c = (char)ch;
		editor_insert_char(&g_editor, &c, 1);
	} else if (ch >= KEY_MIN) {
		/* Extended ncurses keys (Ctrl+Left / Ctrl+Right / Alt+Left / Alt+Right) */
		const char *kname = keyname(ch);
		if (kname) {
			if (strcmp(kname, "kLFT5") == 0 || strcmp(kname, "kLFT3") == 0) {
				editor_move_word_left(&g_editor);
			} else if (strcmp(kname, "kRIT5") == 0 || strcmp(kname, "kRIT3") == 0) {
				editor_move_word_right(&g_editor);
			} else if (strcmp(kname, "kHOM5") == 0 || strcmp(kname, "kHOM3") == 0) {
				editor_move_doc_start(&g_editor);
			} else if (strcmp(kname, "kEND5") == 0 || strcmp(kname, "kEND3") == 0) {
				editor_move_doc_end(&g_editor);
			}
		}
	}
}

/* =========================================================================
 * Application Entry Point
 * ========================================================================= */

/**
 * @brief Program entry point: parse CLI flags, initialize TUI/editor, and run event loop.
 */
int main(int argc, char *argv[])
{
	const char *file_to_open = NULL;
	bool has_cli_wrap = false;
	WrapMode cli_wrap_mode = WRAP_MODE_SOFT;
	int cli_wrap_col = MDE_WRAP_COL_DEFAULT;

	for (int i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			print_usage(argv[0]);
			return 0;
		} else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
			print_version();
			return 0;
		} else if (strcmp(argv[i], "-w") == 0 || strcmp(argv[i], "--wrap") == 0) {
			if (i + 1 >= argc) {
				fprintf(stderr, "Error: %s requires an argument ('soft', 'hard', 'off', or 20-255)\n", argv[i]);
				return 1;
			}
			if (!editor_parse_wrap_spec(argv[++i], &cli_wrap_mode, &cli_wrap_col)) {
				fprintf(stderr, "Error: invalid wrap argument '%s' (expected 'soft', 'hard', 'off', or 20-255)\n", argv[i]);
				return 1;
			}
			has_cli_wrap = true;
		} else if (strncmp(argv[i], "--wrap=", 7) == 0) {
			if (!editor_parse_wrap_spec(argv[i] + 7, &cli_wrap_mode, &cli_wrap_col)) {
				fprintf(stderr, "Error: invalid wrap argument '%s' (expected 'soft', 'hard', 'off', or 20-255)\n", argv[i] + 7);
				return 1;
			}
			has_cli_wrap = true;
		} else if (strcmp(argv[i], "--css") == 0) {
			if (i + 1 >= argc) {
				fprintf(stderr, "Error: --css requires a file path or URL\n");
				return 1;
			}
			export_set_html_css(argv[++i]);
		} else if (strncmp(argv[i], "--css=", 6) == 0) {
			export_set_html_css(argv[i] + 6);
		} else if (strcmp(argv[i], "--") == 0) {
			if (i + 1 < argc) {
				file_to_open = argv[++i];
			}
			break;
		} else if (argv[i][0] == '-' && argv[i][1] != '\0') {
			fprintf(stderr, "Error: unknown option '%s'\n", argv[i]);
			fprintf(stderr, "Try '%s --help' for more information.\n", argv[0]);
			return 1;
		} else {
			file_to_open = argv[i];
		}
	}

	/* Leave SIGWINCH to ncurses for async-signal-safe KEY_RESIZE delivery */
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handle_sigint;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0; /* Allow blocking getch() to return ERR on SIGINT/SIGTERM */
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	ui_init();
	editor_init(&g_editor, file_to_open);
	bool opened_with_text = (file_to_open && file_to_open[0] &&
				 g_editor.view_mode == VIEW_PREVIEW);
	MdeConfig cfg;
	if (config_load(&cfg)) {
		if (!has_cli_wrap) {
			editor_set_wrap_mode(&g_editor, cfg.wrap_mode);
			if (cfg.wrap_col == MDE_WRAP_COL_OFF ||
				(cfg.wrap_col >= MDE_WRAP_COL_MIN && cfg.wrap_col <= MDE_WRAP_COL_MAX)) {
				g_editor.wrap_col = cfg.wrap_col;
			}
		}
		if (!opened_with_text && cfg.view_mode >= 0 && cfg.view_mode <= 2) {
			g_editor.view_mode = (ViewMode)cfg.view_mode;
		}
		if (cfg.tab_size >= MDE_TAB_SIZE_MIN && cfg.tab_size <= MDE_TAB_SIZE_MAX) {
			g_editor.tab_size = cfg.tab_size;
		}
		g_editor.make_backup = cfg.make_backup;
		g_editor.show_keybindings = cfg.show_keybindings;
		g_editor.hint_bar_mode = cfg.hint_bar_mode;
		g_editor.theme_id = cfg.theme_id;
		theme_apply((ThemeId)g_editor.theme_id);
		if (cfg.export_css[0] && export_get_html_css()[0] == '\0') {
			export_set_html_css(cfg.export_css);
		}
	}
	if (has_cli_wrap) {
		editor_set_wrap_mode(&g_editor, cli_wrap_mode);
		g_editor.wrap_col = cli_wrap_col;
	}

	if (file_to_open) {
		check_autosave_recovery(file_to_open);
	}

	char search_buf[128] = {0};
	bool last_search_forward = true;
	bool needs_redraw = true;
	bool status_was_shown = false;
	uint64_t last_file_check_ms = editor_get_time_ms();

	while (!g_editor.quit_requested && !g_signal_exit) {
		if (needs_redraw) {
			ui_draw(&g_editor);
			needs_redraw = false;
			status_was_shown = (g_editor.status_msg[0] != '\0' &&
					    time(NULL) - g_editor.status_time < 5);
		}

		timeout(MDE_FILE_WATCH_INTERVAL_MS);
		int ch = getch();
		timeout(-1);
		if (g_signal_exit) break;
		if (ch == ERR) {
			last_file_check_ms = editor_get_time_ms();
			if (check_external_file_change()) {
				needs_redraw = true;
			} else if (status_was_shown &&
				   time(NULL) - g_editor.status_time >= 5) {
				needs_redraw = true;
			}
			continue;
		}

		editor_touch_key(&g_editor);

		if (ch == KEY_RESIZE) {
			g_editor.rendered_dirty = true;
			erase();
		} else if (ch == KEY_MOUSE) {
			handle_mouse_event(search_buf, sizeof(search_buf), &last_search_forward);
		} else if (ch == 27) {
			handle_meta_key(search_buf, sizeof(search_buf), &last_search_forward);
		} else {
			handle_key_event(ch, search_buf, sizeof(search_buf), &last_search_forward);
		}

		uint64_t now_ms = editor_get_time_ms();
		if (now_ms >= last_file_check_ms &&
		    now_ms - last_file_check_ms >= MDE_FILE_WATCH_INTERVAL_MS) {
			last_file_check_ms = now_ms;
			check_external_file_change();
		}
		needs_redraw = true;
	}

	if (g_signal_exit) {
		if (g_editor.buffer.is_dirty && g_editor.buffer.file_path) {
			backup_create_autosave(g_editor.buffer.file_path, &g_editor.buffer);
		}
	} else if (!g_editor.buffer.is_dirty && g_editor.buffer.file_path) {
		backup_remove_autosave(g_editor.buffer.file_path);
	}
	editor_free(&g_editor);
	ui_shutdown();
	return 0;
}
