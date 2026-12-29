#include "backup.h"
/**
 * @file editor.c
 * @brief Implementation of editor state management, navigation, and Markdown helpers.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "editor.h"
#include "config.h"
#include "utf8.h"
#include "markdown.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <ctype.h>
#include <unistd.h>
#include <limits.h>
#include <sys/stat.h>

/** @brief Return true if buf contains at least one non-whitespace character. */
static bool buffer_has_text(const Buffer *buf)
{
	if (!buf)
		return false;
	size_t n = buffer_line_count(buf);
	for (size_t r = 0; r < n; ++r) {
		const char *line = buffer_line(buf, r);
		if (!line)
			continue;
		for (size_t i = 0; line[i] != '\0'; ++i) {
			if (!isspace((unsigned char)line[i]))
				return true;
		}
	}
	return false;
}

/** @brief Initialize editor state, defaults, buffer, and optionally load filename. */
void editor_init(Editor *ed, const char *filename)
{
	if (!ed) return;
	memset(ed, 0, sizeof(Editor));
	buffer_init(&ed->buffer);
	rendered_doc_init(&ed->rendered_doc);

	ed->view_mode = VIEW_SPLIT; /* Default to dual-pane split view */
	ed->insert_mode = true;     /* Default to Insert mode (steady block cursor), press Ins for Overwrite */
	ed->wrap_mode = WRAP_MODE_SOFT; /* Default to responsive visual soft-wrapping */
	ed->wrap_col = MDE_WRAP_COL_DEFAULT; /* Default automatic line break at 68 columns */
	ed->tab_size = MDE_TAB_SIZE_DEFAULT;
	ed->make_backup = true;
	ed->last_autosave_time = 0;
	ed->search_case_sensitive = false;
	ed->search_regex = false;
	ed->rendered_dirty = true;
	ed->rendered_view_start = 0;
	ed->rendered_view_end = 0;
	ed->cursor_row = 0;
	ed->cursor_col = 0;
	ed->target_visual_col = 0;
	ed->target_soft_col = 0;
	ed->scroll_row = 0;
	ed->scroll_subline = 0;
	ed->scroll_col = 0;
	ed->preview_scroll_row = 0;
	ed->view_rows = 24;
	ed->quit_requested = false;
	ed->backup_made = false;
	ed->search_active = false;
	ed->mark_active = false;
	ed->mark_row = 0;
	ed->mark_col = 0;
	ed->clipboard = NULL;
	ed->clipboard_len = 0;
	ed->show_keybindings = true;
	ed->hint_bar_mode = HINT_BAR_FULL;
	ed->theme_id = 0;
	editor_touch_key(ed);

	if (filename && filename[0]) {
		if (!buffer_load(&ed->buffer, filename)) {
			/* New file with that path */
			ed->buffer.file_path = strdup(filename);
			editor_set_status(ed, "New file: %s", filename);
		} else {
			if (buffer_has_text(&ed->buffer)) {
				ed->view_mode = VIEW_PREVIEW;
				editor_set_status(ed, "Opened %s (%zu lines) - Reading mode (F2/M-P to edit)",
						  filename, buffer_line_count(&ed->buffer));
			} else {
				editor_set_status(ed, "Opened %s (%zu lines)",
						  filename, buffer_line_count(&ed->buffer));
			}
		}
	} else {
		editor_set_status(ed, "Welcome to mde - Press ^G for help, F2/M-P to toggle view");
	}
}

/** @brief Free all dynamic memory owned by ed (buffer, preview, clipboard, link history). */
void editor_free(Editor *ed)
{
	if (!ed) return;
	buffer_free(&ed->buffer);
	rendered_doc_free(&ed->rendered_doc);
	free(ed->clipboard);
	ed->clipboard = NULL;
	ed->clipboard_len = 0;
	for (size_t i = 0; i < ed->link_history_count; ++i) {
		free(ed->link_history[i].file_path);
		ed->link_history[i].file_path = NULL;
	}
	ed->link_history_count = 0;
}

/** @brief Close any open typing undo batch so the next mutation starts a new group. */
void editor_break_undo_group(Editor *ed)
{
	if (!ed) return;
	ed->undo_group_kind = 0;
}

/** @brief Start a fresh isolated undo group (closing any open typing batch). */
uint64_t editor_begin_undo_group(Editor *ed)
{
	if (!ed) return 1;
	ed->undo_group_kind = 0;
	return buffer_next_group(&ed->buffer);
}

static uint64_t acquire_typing_undo_group(Editor *ed, int kind)
{
	uint64_t now = ed->last_key_time;
	bool coalesce = (ed->undo_group_kind == kind &&
					 ed->cursor_row == ed->undo_group_row &&
					 ed->cursor_col == ed->undo_group_col &&
					 now >= ed->undo_group_time_ms &&
					 (now - ed->undo_group_time_ms) < 1500);
	if (coalesce) {
		return ed->buffer.current_group_id;
	}
	return buffer_next_group(&ed->buffer);
}

static void record_typing_undo_group(Editor *ed, int kind)
{
	ed->undo_group_kind = kind;
	ed->undo_group_row = ed->cursor_row;
	ed->undo_group_col = ed->cursor_col;
	ed->undo_group_time_ms = ed->last_key_time;
}

/** @brief Format and post a temporary notification message to the status bar. */
void editor_set_status(Editor *ed, const char *fmt, ...)
{
	if (!ed || !fmt) return;
	va_list args;
	va_start(args, fmt);
	vsnprintf(ed->status_msg, sizeof(ed->status_msg), fmt, args);
	va_end(args);
	ed->status_time = time(NULL);
}

/** @brief Cycle active view mode: VIEW_SPLIT -> VIEW_INPLACE -> VIEW_PREVIEW. */
void editor_cycle_view_mode(Editor *ed)
{
	if (!ed) return;
	ed->view_mode = (ViewMode)((ed->view_mode + 1) % 3);
	ed->rendered_dirty = true;
	switch (ed->view_mode) {
	case VIEW_SPLIT:
		editor_set_status(ed, "View: Dual-Pane Split (Editor | Rendered Preview)");
		break;
	case VIEW_INPLACE:
		editor_set_status(ed, "View: In-Place Rich Markdown Editor");
		break;
	case VIEW_PREVIEW:
		editor_set_status(ed, "View: Fullscreen Rendered Reader");
		break;
	default:
		break;
	}
}

/** @brief Cycle bottom shortcut hint bar mode: Full (5 rows) -> Compact (2 rows) -> Hidden -> Full. */
void editor_toggle_keybindings(Editor *ed)
{
	if (!ed) return;
	if (!ed->show_keybindings || ed->hint_bar_mode == HINT_BAR_HIDDEN) {
		ed->hint_bar_mode = HINT_BAR_FULL;
		ed->show_keybindings = true;
		editor_set_status(ed, "Keybindings: Full (5 rows) — press F10 for Compact");
	} else if (ed->hint_bar_mode == HINT_BAR_FULL) {
		ed->hint_bar_mode = HINT_BAR_COMPACT;
		ed->show_keybindings = true;
		editor_set_status(ed, "Keybindings: Compact (2 rows) — press F10 to Hide");
	} else {
		ed->hint_bar_mode = HINT_BAR_HIDDEN;
		ed->show_keybindings = false;
		editor_set_status(ed, "Keybindings: Hidden — press F10 for Full");
	}

	/* Persist user preference to ~/.config/mde/config */
	MdeConfig cfg;
	if (!config_load(&cfg)) {
		config_init_defaults(&cfg);
	}
	cfg.show_keybindings = ed->show_keybindings;
	cfg.hint_bar_mode = ed->hint_bar_mode;
	config_save(&cfg);
}

/** @brief Rebuild the cached RenderedDoc preview whenever marked dirty. */
void editor_refresh_rendered(Editor *ed)
{
	if (!ed || !ed->rendered_dirty) return;
	int p_width = ed->preview_width > 0 ? ed->preview_width : 80;

	size_t total_lines = buffer_line_count(&ed->buffer);
	if (total_lines > 1000) {
		/* Document is large (> 1,000 lines): render view-bound range with lookahead margin */
		size_t center = (ed->view_mode == VIEW_PREVIEW) ? ed->cursor_row : ed->scroll_row;
		size_t margin = 120;
		size_t start_row = center > margin ? (center - margin) : 0;
		size_t end_row = center + margin < total_lines ? (center + margin) : total_lines;

		render_document_range(&ed->buffer, p_width, start_row, end_row, &ed->rendered_doc);
		ed->rendered_view_start = start_row;
		ed->rendered_view_end = end_row;
	} else {
		render_document(&ed->buffer, p_width, &ed->rendered_doc);
		ed->rendered_view_start = 0;
		ed->rendered_view_end = total_lines;
	}
	ed->rendered_dirty = false;
}

/** @brief Move cursor one UTF-8 character left, wrapping to the previous line end. */
void editor_move_left(Editor *ed)
{
	if (!ed) return;
	editor_break_undo_group(ed);
	if (ed->cursor_col > 0) {
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		ed->cursor_col = utf8_prev_char(l, ed->cursor_col);
	} else if (ed->cursor_row > 0) {
		ed->cursor_row--;
		ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
	}
	editor_sync_target_col(ed);
}

/** @brief Move cursor one UTF-8 character right, wrapping to the next line start. */
void editor_move_right(Editor *ed)
{
	if (!ed) return;
	editor_break_undo_group(ed);
	size_t line_len = buffer_line_len(&ed->buffer, ed->cursor_row);
	if (ed->cursor_col < line_len) {
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		ed->cursor_col = utf8_next_char(l, ed->cursor_col, line_len);
	} else if (ed->cursor_row + 1 < buffer_line_count(&ed->buffer)) {
		ed->cursor_row++;
		ed->cursor_col = 0;
	}
	editor_sync_target_col(ed);
}

/** @brief Classify a byte as word-constituent (alphanumeric, '_', or UTF-8 multibyte). */
static bool is_word_byte(unsigned char c)
{
	return isalnum(c) || c == '_' || c >= 0x80;
}

/** @brief Move cursor backward by one word boundary, crossing to previous line end if at col 0. */
void editor_move_word_left(Editor *ed)
{
	if (!ed) return;
	editor_break_undo_group(ed);
	if (ed->cursor_col == 0) {
		if (ed->cursor_row > 0) {
			ed->cursor_row--;
			ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
		}
	} else {
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		size_t pos = ed->cursor_col;
		while (pos > 0) {
			size_t prev = utf8_prev_char(l, pos);
			if (!isspace((unsigned char)l[prev])) break;
			pos = prev;
		}
		if (pos > 0) {
			size_t prev = utf8_prev_char(l, pos);
			bool word_run = is_word_byte((unsigned char)l[prev]);
			while (pos > 0) {
				size_t p = utf8_prev_char(l, pos);
				unsigned char c = (unsigned char)l[p];
				if (isspace(c) || is_word_byte(c) != word_run) break;
				pos = p;
			}
		}
		ed->cursor_col = pos;
	}
	editor_sync_target_col(ed);
}

/** @brief Move cursor forward by one word boundary, crossing to next line start if at EOL. */
void editor_move_word_right(Editor *ed)
{
	if (!ed) return;
	editor_break_undo_group(ed);
	size_t line_len = buffer_line_len(&ed->buffer, ed->cursor_row);
	if (ed->cursor_col >= line_len) {
		if (ed->cursor_row + 1 < buffer_line_count(&ed->buffer)) {
			ed->cursor_row++;
			ed->cursor_col = 0;
		}
	} else {
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		size_t pos = ed->cursor_col;
		if (!isspace((unsigned char)l[pos])) {
			bool word_run = is_word_byte((unsigned char)l[pos]);
			while (pos < line_len) {
				unsigned char c = (unsigned char)l[pos];
				if (isspace(c) || is_word_byte(c) != word_run) break;
				pos = utf8_next_char(l, pos, line_len);
			}
		}
		while (pos < line_len && isspace((unsigned char)l[pos])) {
			pos = utf8_next_char(l, pos, line_len);
		}
		ed->cursor_col = pos;
	}
	editor_sync_target_col(ed);
}

/** @brief Return visible text column width of the editor pane (excluding gutter). */
int editor_get_content_width(const Editor *ed)
{
	if (!ed || ed->editor_width <= 0) return 80;
	size_t total_lines = buffer_line_count(&ed->buffer);
	int digits = 1;
	while (total_lines >= 10) { digits++; total_lines /= 10; }
	if (digits < 3) digits = 3;
	int gutter_w = digits + 4;
	int content_w = ed->editor_width - gutter_w;
	return content_w > 0 ? content_w : 1;
}

/** @brief Compute visual hanging indent columns for soft-wrapped list/blockquote lines. */
int editor_soft_wrap_hang_indent(const Editor *ed, size_t row, int content_w)
{
	if (!ed || row >= buffer_line_count(&ed->buffer) || content_w < 8) return 0;
	const char *line = buffer_line(&ed->buffer, row);
	size_t len = buffer_line_len(&ed->buffer, row);
	if (len == 0) return 0;

	size_t indent = 0;
	while (indent < len && (line[indent] == ' ' || line[indent] == '\t')) indent++;
	if (indent >= len) return 0;

	int hang = 0;
	size_t list_pref = 0;
	size_t colon_pref = 0;
	if (line[indent] == '>') {
		size_t bq = indent;
		while (bq < len && (line[bq] == '>' || line[bq] == ' ')) bq++;
		hang = utf8_visual_width_range_tabs(line, 0, bq, 0, ed->tab_size);
	} else if (md_detect_colon_indent(line, len, &colon_pref, NULL, NULL, 0) && colon_pref > indent) {
		hang = utf8_visual_width_range_tabs(line, 0, colon_pref, 0, ed->tab_size);
	} else if (md_detect_list(line, len, &list_pref, NULL, 0, NULL, NULL) && list_pref > indent) {
		hang = utf8_visual_width_range_tabs(line, 0, list_pref, 0, ed->tab_size);
	}

	if (hang <= 0 || hang > content_w - 4) return 0;
	return hang;
}

/** @brief Count total wrapped visual rows occupied by buffer row at content_w. */
int editor_line_visual_rows(const Editor *ed, size_t row, int content_w)
{
	if (!ed || row >= buffer_line_count(&ed->buffer)) return 1;
	if (content_w < 1) content_w = 1;
	const char *line = buffer_line(&ed->buffer, row);
	size_t len = buffer_line_len(&ed->buffer, row);
	int tab_size = ed->tab_size;
	int hang = editor_soft_wrap_hang_indent(ed, row, content_w);
	int subline = 0;
	int sub_col = 0;
	size_t byte_pos = 0;
	while (byte_pos < len) {
		size_t ch_len = utf8_char_len((unsigned char)line[byte_pos]);
		if (byte_pos + ch_len > len) ch_len = len - byte_pos;
		int ch_w = utf8_visual_width_range_tabs(line, byte_pos, byte_pos + ch_len, sub_col, tab_size);
		int min_col = (subline == 0) ? 0 : hang;
		if (sub_col > min_col && sub_col + ch_w > content_w) {
			subline++;
			sub_col = hang;
			ch_w = utf8_visual_width_range_tabs(line, byte_pos, byte_pos + ch_len, hang, tab_size);
		}
		sub_col += ch_w;
		byte_pos += ch_len;
	}
	return subline + 1;
}

/** @brief Map buffer (row, byte_col) to soft-wrapped (subline, sub_col) at content_w. */
void editor_soft_wrap_locate(const Editor *ed, size_t row, size_t byte_col,
							 int content_w, int *out_subline, int *out_sub_col)
{
	int subline = 0;
	int sub_col = 0;
	if (ed && row < buffer_line_count(&ed->buffer)) {
		if (content_w < 1) content_w = 1;
		const char *line = buffer_line(&ed->buffer, row);
		size_t len = buffer_line_len(&ed->buffer, row);
		if (byte_col > len) byte_col = len;
		int tab_size = ed->tab_size;
		int hang = editor_soft_wrap_hang_indent(ed, row, content_w);
		size_t byte_pos = 0;
		while (byte_pos < byte_col) {
			size_t ch_len = utf8_char_len((unsigned char)line[byte_pos]);
			if (byte_pos + ch_len > len) ch_len = len - byte_pos;
			int ch_w = utf8_visual_width_range_tabs(line, byte_pos, byte_pos + ch_len, sub_col, tab_size);
			int min_col = (subline == 0) ? 0 : hang;
			if (sub_col > min_col && sub_col + ch_w > content_w) {
				subline++;
				sub_col = hang;
				ch_w = utf8_visual_width_range_tabs(line, byte_pos, byte_pos + ch_len, hang, tab_size);
			}
			sub_col += ch_w;
			byte_pos += ch_len;
		}
		if (byte_col < len && sub_col > ((subline == 0) ? 0 : hang)) {
			size_t ch_len = utf8_char_len((unsigned char)line[byte_col]);
			if (byte_col + ch_len > len) ch_len = len - byte_col;
			int ch_w = utf8_visual_width_range_tabs(line, byte_col, byte_col + ch_len, sub_col, tab_size);
			if (sub_col + ch_w > content_w) {
				subline++;
				sub_col = hang;
			}
		}
	}
	if (out_subline) *out_subline = subline;
	if (out_sub_col) *out_sub_col = sub_col;
}

/** @brief Map soft-wrapped (target_subline, target_sub_col) back to a UTF-8 byte offset. */
size_t editor_soft_wrap_col_to_byte(const Editor *ed, size_t row,
									int target_subline, int target_sub_col, int content_w)
{
	if (!ed || row >= buffer_line_count(&ed->buffer)) return 0;
	if (content_w < 1) content_w = 1;
	if (target_subline < 0) target_subline = 0;
	if (target_sub_col < 0) target_sub_col = 0;

	const char *line = buffer_line(&ed->buffer, row);
	size_t len = buffer_line_len(&ed->buffer, row);
	int tab_size = ed->tab_size;
	int hang = editor_soft_wrap_hang_indent(ed, row, content_w);

	int subline = 0;
	int sub_col = 0;
	size_t byte_pos = 0;
	size_t last_char_on_target = 0;
	bool saw_target = (target_subline == 0);

	while (byte_pos < len) {
		size_t ch_len = utf8_char_len((unsigned char)line[byte_pos]);
		if (byte_pos + ch_len > len) ch_len = len - byte_pos;
		int ch_w = utf8_visual_width_range_tabs(line, byte_pos, byte_pos + ch_len, sub_col, tab_size);
		int min_col = (subline == 0) ? 0 : hang;
		if (sub_col > min_col && sub_col + ch_w > content_w) {
			if (subline == target_subline) {
				return saw_target ? last_char_on_target : byte_pos;
			}
			subline++;
			sub_col = hang;
			if (subline == target_subline) {
				saw_target = true;
				last_char_on_target = byte_pos;
			}
			ch_w = utf8_visual_width_range_tabs(line, byte_pos, byte_pos + ch_len, hang, tab_size);
		}
		if (subline == target_subline) {
			if (sub_col >= target_sub_col || sub_col + ch_w > target_sub_col) {
				return byte_pos;
			}
			last_char_on_target = byte_pos;
		}
		sub_col += ch_w;
		byte_pos += ch_len;
	}
	return len;
}

/** @brief Synchronize target_visual_col and target_soft_col with the current cursor position. */
void editor_sync_target_col(Editor *ed)
{
	if (!ed) return;
	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
	if (ed->wrap_mode == WRAP_MODE_SOFT && ed->view_mode != VIEW_PREVIEW) {
		int content_w = editor_get_content_width(ed);
		editor_soft_wrap_locate(ed, ed->cursor_row, ed->cursor_col, content_w, NULL, &ed->target_soft_col);
	} else {
		ed->target_soft_col = ed->target_visual_col;
	}
}

/** @brief Compute the maximum normal scroll_row that keeps the bottom of the buffer in view. */
static size_t editor_calc_normal_max_scroll(const Editor *ed, int view_rows)
{
	if (!ed || view_rows <= 0) return 0;
	size_t total_lines = buffer_line_count(&ed->buffer);
	if (total_lines == 0) return 0;

	if (ed->wrap_mode == WRAP_MODE_SOFT && ed->view_mode != VIEW_PREVIEW) {
		int content_w = editor_get_content_width(ed);
		int used = 0;
		size_t r = total_lines;
		while (r > 0) {
			int vr = editor_line_visual_rows(ed, r - 1, content_w);
			if (used + vr > view_rows) break;
			used += vr;
			r--;
		}
		return (r >= total_lines) ? (total_lines - 1) : r;
	}

	return total_lines > (size_t)view_rows ? (total_lines - (size_t)view_rows) : 0;
}

/** @brief Find the last RenderedDoc line index corresponding to buffer_row. */
static size_t rendered_doc_find_line_end(const RenderedDoc *doc, size_t buffer_row)
{
	if (!doc || doc->count == 0) return 0;
	size_t idx = rendered_doc_find_line(doc, buffer_row);
	while (idx + 1 < doc->count && doc->lines[idx + 1].source_row == buffer_row) {
		idx++;
	}
	return idx;
}

/** @brief Move cursor up one row while preserving preferred visual column. */
void editor_move_up(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	size_t total = buffer_line_count(&ed->buffer);
	int vrows = ed->view_rows > 0 ? ed->view_rows : (ed->screen_rows > 3 ? (ed->screen_rows - 3) : 20);
	size_t normal_max = editor_calc_normal_max_scroll(ed, vrows);

	if (ed->view_mode == VIEW_PREVIEW && ed->rendered_doc.count > (size_t)vrows &&
		ed->cursor_row + 1 >= total) {
		size_t rend_idx = rendered_doc_find_line(&ed->rendered_doc, ed->cursor_row);
		if (ed->preview_scroll_row > rend_idx) {
			ed->preview_scroll_row--;
			return;
		}
	}

	if (ed->wrap_mode == WRAP_MODE_SOFT && ed->view_mode != VIEW_PREVIEW) {
		int content_w = editor_get_content_width(ed);
		int cur_subline = 0, cur_sub_col = 0;
		editor_soft_wrap_locate(ed, ed->cursor_row, ed->cursor_col, content_w, &cur_subline, &cur_sub_col);
		int desired_col = (ed->target_soft_col > 0 || ed->cursor_col == 0) ? ed->target_soft_col : cur_sub_col;
		if (cur_subline > 0) {
			ed->cursor_col = editor_soft_wrap_col_to_byte(ed, ed->cursor_row,
														  cur_subline - 1, desired_col, content_w);
			return;
		}
	}

	if (ed->view_mode == VIEW_SPLIT && ed->scroll_row > normal_max && ed->cursor_row + 1 >= total) {
		ed->scroll_row--;
	} else if (ed->cursor_row > 0) {
		ed->cursor_row--;
		const char *line = buffer_line(&ed->buffer, ed->cursor_row);
		if (ed->wrap_mode == WRAP_MODE_SOFT && ed->view_mode != VIEW_PREVIEW) {
			int content_w = editor_get_content_width(ed);
			int prev_rows = editor_line_visual_rows(ed, ed->cursor_row, content_w);
			int desired_col = ed->target_soft_col;
			ed->cursor_col = editor_soft_wrap_col_to_byte(ed, ed->cursor_row,
														  prev_rows - 1, desired_col, content_w);
			return;
		}
		ed->cursor_col = utf8_col_to_byte_tabs(line, ed->target_visual_col, ed->tab_size);
	}
}

/** @brief Move cursor down one row while preserving preferred visual column. */
void editor_move_down(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	size_t total = buffer_line_count(&ed->buffer);
	if (total == 0) return;

	if (ed->wrap_mode == WRAP_MODE_SOFT && ed->view_mode != VIEW_PREVIEW) {
		int content_w = editor_get_content_width(ed);
		int cur_rows = editor_line_visual_rows(ed, ed->cursor_row, content_w);
		int cur_subline = 0, cur_sub_col = 0;
		editor_soft_wrap_locate(ed, ed->cursor_row, ed->cursor_col, content_w, &cur_subline, &cur_sub_col);
		int desired_col = (ed->target_soft_col > 0 || ed->cursor_col == 0) ? ed->target_soft_col : cur_sub_col;
		if (cur_subline + 1 < cur_rows) {
			ed->cursor_col = editor_soft_wrap_col_to_byte(ed, ed->cursor_row,
														  cur_subline + 1, desired_col, content_w);
			return;
		}
	}

	if (ed->cursor_row + 1 < total) {
		ed->cursor_row++;
		const char *line = buffer_line(&ed->buffer, ed->cursor_row);
		if (ed->wrap_mode == WRAP_MODE_SOFT && ed->view_mode != VIEW_PREVIEW) {
			int content_w = editor_get_content_width(ed);
			int desired_col = ed->target_soft_col;
			ed->cursor_col = editor_soft_wrap_col_to_byte(ed, ed->cursor_row,
														  0, desired_col, content_w);
			return;
		}
		ed->cursor_col = utf8_col_to_byte_tabs(line, ed->target_visual_col, ed->tab_size);
	} else if (ed->view_mode == VIEW_SPLIT && ed->rendered_doc.count > 0) {
		int vrows = ed->view_rows > 0 ? ed->view_rows : (ed->screen_rows > 3 ? (ed->screen_rows - 3) : 20);
		if (ed->rendered_doc.count > (size_t)vrows &&
			ed->preview_scroll_row + (size_t)vrows < ed->rendered_doc.count) {
			ed->scroll_row++;
		}
	} else if (ed->view_mode == VIEW_PREVIEW && ed->rendered_doc.count > 0) {
		int vrows = ed->view_rows > 0 ? ed->view_rows : (ed->screen_rows > 3 ? (ed->screen_rows - 3) : 20);
		if (ed->rendered_doc.count > (size_t)vrows &&
			ed->preview_scroll_row + (size_t)vrows < ed->rendered_doc.count) {
			ed->preview_scroll_row++;
		}
	}
}

/** @brief Move cursor to column 0 of the active line. */
void editor_move_home(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	ed->cursor_col = 0;
	ed->target_visual_col = 0;
	ed->target_soft_col = 0;
}

/** @brief Move cursor to the end of the active line. */
void editor_move_end(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
	editor_sync_target_col(ed);
}

/** @brief Move cursor up by one viewport page. */
void editor_move_page_up(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	int view_rows = ed->view_rows > 0 ? ed->view_rows : (ed->screen_rows > 3 ? (ed->screen_rows - 3) : 20);
	size_t step = view_rows > 1 ? (size_t)view_rows : 1;
	size_t total = buffer_line_count(&ed->buffer);
	size_t normal_max = editor_calc_normal_max_scroll(ed, view_rows);

	if (ed->view_mode == VIEW_PREVIEW && ed->rendered_doc.count > (size_t)view_rows &&
		ed->cursor_row + 1 >= total) {
		size_t rend_idx = rendered_doc_find_line(&ed->rendered_doc, ed->cursor_row);
		if (ed->preview_scroll_row > rend_idx) {
			if (ed->preview_scroll_row > rend_idx + step) {
				ed->preview_scroll_row -= step;
			} else {
				ed->preview_scroll_row = rend_idx;
			}
			return;
		}
	}

	if (ed->view_mode == VIEW_SPLIT && ed->scroll_row > normal_max) {
		if (ed->scroll_row > normal_max + step) {
			ed->scroll_row -= step;
		} else {
			ed->scroll_row = normal_max;
		}
	} else {
		if (ed->cursor_row > step) ed->cursor_row -= step;
		else ed->cursor_row = 0;
	}
	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	ed->cursor_col = utf8_col_to_byte_tabs(line, ed->target_visual_col, ed->tab_size);
}

/** @brief Move cursor down by one viewport page. */
void editor_move_page_down(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	int view_rows = ed->view_rows > 0 ? ed->view_rows : (ed->screen_rows > 3 ? (ed->screen_rows - 3) : 20);
	size_t step = view_rows > 1 ? (size_t)view_rows : 1;
	size_t total = buffer_line_count(&ed->buffer);
	size_t max_row = total > 0 ? total - 1 : 0;
	if (ed->cursor_row + step <= max_row) {
		ed->cursor_row += step;
	} else if (ed->cursor_row < max_row) {
		ed->cursor_row = max_row;
	} else if (ed->view_mode == VIEW_SPLIT && ed->rendered_doc.count > 0) {
		if (ed->rendered_doc.count > (size_t)view_rows) {
			size_t max_p_scroll = ed->rendered_doc.count - (size_t)view_rows;
			if (ed->preview_scroll_row < max_p_scroll) {
				ed->scroll_row += step;
			}
		}
	} else if (ed->view_mode == VIEW_PREVIEW && ed->rendered_doc.count > 0) {
		if (ed->rendered_doc.count > (size_t)view_rows) {
			size_t max_p_scroll = ed->rendered_doc.count - (size_t)view_rows;
			if (ed->preview_scroll_row < max_p_scroll) {
				ed->preview_scroll_row = (ed->preview_scroll_row + step < max_p_scroll)
					? (ed->preview_scroll_row + step) : max_p_scroll;
			}
		}
	}
	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	ed->cursor_col = utf8_col_to_byte_tabs(line, ed->target_visual_col, ed->tab_size);
}

/** @brief Jump cursor to the beginning of the document (row 0, col 0). */
void editor_move_doc_start(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	ed->cursor_row = 0;
	ed->cursor_col = 0;
	ed->target_visual_col = 0;
	ed->target_soft_col = 0;
}

/** @brief Jump cursor to the end of the final line in the document. */
void editor_move_doc_end(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);
	size_t total = buffer_line_count(&ed->buffer);
	ed->cursor_row = total > 0 ? total - 1 : 0;
	ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
	editor_sync_target_col(ed);
}

/** @brief Jump cursor to a 1-indexed line and optional 1-indexed visual column. */
void editor_goto_line(Editor *ed, size_t line_1based, size_t col_1based)
{
	if (!ed) return;
	editor_touch_key(ed);
	editor_break_undo_group(ed);

	size_t total = buffer_line_count(&ed->buffer);
	if (total == 0) return;

	size_t target_row = (line_1based > 0) ? (line_1based - 1) : 0;
	if (target_row >= total) target_row = total - 1;
	ed->cursor_row = target_row;

	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	int target_vcol = (col_1based > 0) ? (int)(col_1based - 1) : 0;
	ed->cursor_col = utf8_col_to_byte_tabs(line, target_vcol, ed->tab_size);
	editor_sync_target_col(ed);

	editor_set_status(ed, "Line %zu, Col %d", ed->cursor_row + 1, ed->target_visual_col + 1);
}

/** @brief Display current line, percentage, column, word, and char counts in status bar. */
void editor_report_position(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);

	size_t total_lines = buffer_line_count(&ed->buffer);
	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	size_t line_len = buffer_line_len(&ed->buffer, ed->cursor_row);
	int cur_vcol = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size) + 1;
	int max_vcol = utf8_visual_width_tabs(line, line_len, ed->tab_size) + 1;
	int pct = total_lines > 0 ? (int)(((ed->cursor_row + 1) * 100) / total_lines) : 100;

	editor_set_status(ed, "Ln %zu/%zu (%d%%), Col %d/%d | %zu words, %zu chars",
					  ed->cursor_row + 1, total_lines, pct,
					  cur_vcol, max_vcol,
					  buffer_word_count(&ed->buffer),
					  buffer_char_count(&ed->buffer));
}

/**
 * @brief Jump cursor between matching pairs of brackets () [] {} <> or Markdown delimiters.
 */
/** @brief Return true if target_row is a code fence line or inside a fenced code block. */
static bool editor_row_in_code_fence(const Buffer *buf, size_t target_row)
{
	if (!buf) return false;
	size_t total = buffer_line_count(buf);
	if (target_row >= total) return false;
	MdFenceState fs;
	memset(&fs, 0, sizeof(fs));
	bool result = false;
	for (size_t r = 0; r <= target_row; ++r) {
		MdParsedLine pl;
		md_parse_line_state(buffer_line(buf, r), buffer_line_len(buf, r), &fs, &pl);
		if (r == target_row) result = pl.is_code_block;
		md_parsed_line_free(&pl);
	}
	return result;
}

/** @brief Jump between matching brackets, code fences, or Markdown delimiters. */
bool editor_jump_matching_pair(Editor *ed)
{
	if (!ed) return false;
	editor_touch_key(ed);
	editor_break_undo_group(ed);

	size_t total_lines = buffer_line_count(&ed->buffer);
	if (total_lines == 0 || ed->cursor_row >= total_lines) return false;

	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	size_t line_len = buffer_line_len(&ed->buffer, ed->cursor_row);
	size_t col = ed->cursor_col;

	/* If cursor is past line end or on non-delimiter, scan forward on current line for nearest delimiter */
	if (col >= line_len || (!strchr("()[]{}`*~<>_", line[col]))) {
		size_t scan = col;
		while (scan < line_len && !strchr("()[]{}`*~<>_", line[scan])) {
			scan++;
		}
		if (scan < line_len) {
			col = scan;
		} else {
			editor_set_status(ed, "No matching bracket or delimiter found");
			return false;
		}
	}

	char c = line[col];

	/* Normalize cursor on 2nd/3rd char of repeated '**', '~~', '```', '~~~' runs */
	if (c == '*' || c == '~' || c == '`') {
		while (col > 0 && line[col - 1] == c) {
			col--;
		}
	}

	/* 1. Markdown code block fence ``` or ~~~ (3+ chars) */
	if ((c == '`' || c == '~') && col + 2 < line_len && line[col + 1] == c && line[col + 2] == c) {
		size_t run_end = col;
		while (run_end < line_len && line[run_end] == c) run_end++;
		size_t min_len = run_end - col;

		/* Search forward for matching fence */
		for (size_t r = ed->cursor_row + 1; r < total_lines; ++r) {
			const char *fl = buffer_line(&ed->buffer, r);
			size_t fl_len = buffer_line_len(&ed->buffer, r);
			size_t k = 0;
			while (k < fl_len && isspace((unsigned char)fl[k])) k++;
			size_t fe = k;
			while (fe < fl_len && fl[fe] == c) fe++;
			if (fe - k >= min_len) {
				ed->cursor_row = r;
				ed->cursor_col = k;
				ed->target_visual_col = utf8_byte_to_col_tabs(fl, k, ed->tab_size);
				editor_set_status(ed, "Jumped to closing code fence (line %zu)", r + 1);
				return true;
			}
		}
		/* Search backward for opening fence */
		if (ed->cursor_row > 0) {
			for (size_t r = ed->cursor_row - 1; ; --r) {
				const char *fl = buffer_line(&ed->buffer, r);
				size_t fl_len = buffer_line_len(&ed->buffer, r);
				size_t k = 0;
				while (k < fl_len && isspace((unsigned char)fl[k])) k++;
				size_t fe = k;
				while (fe < fl_len && fl[fe] == c) fe++;
				if (fe - k >= 3) {
					ed->cursor_row = r;
					ed->cursor_col = k;
					ed->target_visual_col = utf8_byte_to_col_tabs(fl, k, ed->tab_size);
					editor_set_status(ed, "Jumped to opening code fence (line %zu)", r + 1);
					return true;
				}
				if (r == 0) break;
			}
		}
	}

	/* 2. Markdown bold '**' */
	if (c == '*' && col + 1 < line_len && line[col + 1] == '*') {
		size_t fwd = col + 2;
		while (fwd + 1 < line_len && !(line[fwd] == '*' && line[fwd + 1] == '*')) {
			fwd++;
		}
		if (fwd + 1 < line_len) {
			ed->cursor_col = fwd;
			ed->target_visual_col = utf8_byte_to_col_tabs(line, fwd, ed->tab_size);
			editor_set_status(ed, "Jumped to matching '**'");
			return true;
		}
		if (col >= 2) {
			size_t bwd = col - 2;
			while (1) {
				if (line[bwd] == '*' && line[bwd + 1] == '*') {
					ed->cursor_col = bwd;
					ed->target_visual_col = utf8_byte_to_col_tabs(line, bwd, ed->tab_size);
					editor_set_status(ed, "Jumped to matching '**'");
					return true;
				}
				if (bwd == 0) break;
				bwd--;
			}
		}
	}

	/* 3. Markdown strikethrough '~~' */
	if (c == '~' && col + 1 < line_len && line[col + 1] == '~') {
		size_t fwd = col + 2;
		while (fwd + 1 < line_len && !(line[fwd] == '~' && line[fwd + 1] == '~')) {
			fwd++;
		}
		if (fwd + 1 < line_len) {
			ed->cursor_col = fwd;
			ed->target_visual_col = utf8_byte_to_col_tabs(line, fwd, ed->tab_size);
			editor_set_status(ed, "Jumped to matching '~~'");
			return true;
		}
		if (col >= 2) {
			size_t bwd = col - 2;
			while (1) {
				if (line[bwd] == '~' && line[bwd + 1] == '~') {
					ed->cursor_col = bwd;
					ed->target_visual_col = utf8_byte_to_col_tabs(line, bwd, ed->tab_size);
					editor_set_status(ed, "Jumped to matching '~~'");
					return true;
				}
				if (bwd == 0) break;
				bwd--;
			}
		}
	}

	/* 4. Markdown inline code '`' */
	if (c == '`') {
		size_t fwd = col + 1;
		while (fwd < line_len && line[fwd] != '`') fwd++;
		if (fwd < line_len) {
			ed->cursor_col = fwd;
			ed->target_visual_col = utf8_byte_to_col_tabs(line, fwd, ed->tab_size);
			editor_set_status(ed, "Jumped to matching '`'");
			return true;
		}
		if (col > 0) {
			size_t bwd = col - 1;
			while (bwd > 0 && line[bwd] != '`') bwd--;
			if (line[bwd] == '`') {
				ed->cursor_col = bwd;
				ed->target_visual_col = utf8_byte_to_col_tabs(line, bwd, ed->tab_size);
				editor_set_status(ed, "Jumped to matching '`'");
				return true;
			}
		}
	}

	/* 5. Standard brackets () [] {} <> with nesting across lines (skipping blockquote '>' & inline code) */
	const char *open_brackets = "([{<";
	const char *close_brackets = ")]}>";
	const char *open_pos = strchr(open_brackets, c);
	const char *close_pos = strchr(close_brackets, c);

	if (open_pos) {
		char target_char = close_brackets[open_pos - open_brackets];
		char open_char = c;
		int depth = 1;

		for (size_t r = ed->cursor_row; r < total_lines; ++r) {
			const char *l = buffer_line(&ed->buffer, r);
			size_t len = buffer_line_len(&ed->buffer, r);
			size_t bq_end = 0;
			while (bq_end < len && (l[bq_end] == ' ' || l[bq_end] == '\t')) bq_end++;
			if (bq_end < len && l[bq_end] == '>') {
				while (bq_end < len && (l[bq_end] == '>' || l[bq_end] == ' ')) bq_end++;
			} else {
				bq_end = 0;
			}
			size_t start_b = (r == ed->cursor_row) ? (col + 1) : bq_end;
			bool in_code = false;
			if (r == ed->cursor_row) {
				for (size_t k = bq_end; k < col; ++k) {
					if (l[k] == '`') in_code = !in_code;
				}
			}

			for (size_t b = start_b; b < len; ++b) {
				if (l[b] == '`') { in_code = !in_code; continue; }
				if (in_code) continue;
				if (l[b] == open_char) {
					depth++;
				} else if (l[b] == target_char) {
					depth--;
					if (depth == 0) {
						ed->cursor_row = r;
						ed->cursor_col = b;
						ed->target_visual_col = utf8_byte_to_col_tabs(l, b, ed->tab_size);
						editor_set_status(ed, "Jumped to matching '%c'", target_char);
						return true;
					}
				}
			}
		}
		editor_set_status(ed, "No matching '%c' found", target_char);
		return false;
	}

	if (close_pos) {
		char target_char = open_brackets[close_pos - close_brackets];
		char close_char = c;
		int depth = 1;

		for (size_t r = ed->cursor_row; ; --r) {
			const char *l = buffer_line(&ed->buffer, r);
			size_t len = buffer_line_len(&ed->buffer, r);
			size_t bq_end = 0;
			while (bq_end < len && (l[bq_end] == ' ' || l[bq_end] == '\t')) bq_end++;
			if (bq_end < len && l[bq_end] == '>') {
				while (bq_end < len && (l[bq_end] == '>' || l[bq_end] == ' ')) bq_end++;
			} else {
				bq_end = 0;
			}
			if (len > bq_end) {
				size_t start_b = (r == ed->cursor_row) ? (col > 0 ? col - 1 : 0) : (len - 1);
				if ((r < ed->cursor_row || col > bq_end) && start_b >= bq_end) {
					bool in_code = false;
					for (size_t k = bq_end; k <= start_b && k < len; ++k) {
						if (l[k] == '`') in_code = !in_code;
					}
					for (size_t b = start_b; ; --b) {
						if (l[b] == '`') {
							in_code = !in_code;
						} else if (!in_code) {
							if (l[b] == close_char) {
								depth++;
							} else if (l[b] == target_char) {
								depth--;
								if (depth == 0) {
									ed->cursor_row = r;
									ed->cursor_col = b;
									ed->target_visual_col = utf8_byte_to_col_tabs(l, b, ed->tab_size);
									editor_set_status(ed, "Jumped to matching '%c'", target_char);
									return true;
								}
							}
						}
						if (b == bq_end) break;
					}
				}
			}
			if (r == 0) break;
		}
		editor_set_status(ed, "No matching '%c' found", target_char);
		return false;
	}

	/* 6. Markdown single '*' or '_' (italic) */
	if (c == '*' || c == '_') {
		size_t fwd = col + 1;
		while (fwd < line_len && line[fwd] != c) fwd++;
		if (fwd < line_len) {
			ed->cursor_col = fwd;
			ed->target_visual_col = utf8_byte_to_col_tabs(line, fwd, ed->tab_size);
			editor_set_status(ed, "Jumped to matching '%c'", c);
			return true;
		}
		if (col > 0) {
			size_t bwd = col - 1;
			while (bwd > 0 && line[bwd] != c) bwd--;
			if (line[bwd] == c) {
				ed->cursor_col = bwd;
				ed->target_visual_col = utf8_byte_to_col_tabs(line, bwd, ed->tab_size);
				editor_set_status(ed, "Jumped to matching '%c'", c);
				return true;
			}
		}
	}

	editor_set_status(ed, "No matching delimiter found");
	return false;
}

/** @brief Set the selection mark anchor at the current cursor position. */
void editor_set_mark(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	ed->mark_active = true;
	ed->mark_row = ed->cursor_row;
	ed->mark_col = ed->cursor_col;
	editor_set_status(ed, "Mark Set");
}

/** @brief Clear the active selection mark. */
void editor_clear_mark(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	ed->mark_active = false;
	editor_set_status(ed, "Mark Unset");
}

/** @brief Toggle the selection mark ON at the cursor, or OFF if already active. */
void editor_toggle_mark(Editor *ed)
{
	if (!ed) return;
	if (ed->mark_active) {
		editor_clear_mark(ed);
	} else {
		editor_set_mark(ed);
	}
}

/** @brief Return true when a non-empty text selection spans mark..cursor. */
bool editor_has_selection(const Editor *ed)
{
	if (!ed || !ed->mark_active) return false;
	return (ed->mark_row != ed->cursor_row || ed->mark_col != ed->cursor_col);
}

/** @brief Return ordered (start <= end) selection coordinates if a selection is active. */
bool editor_get_selection(const Editor *ed, size_t *start_row, size_t *start_col,
						  size_t *end_row, size_t *end_col)
{
	if (!ed || !ed->mark_active) return false;
	if (ed->mark_row == ed->cursor_row && ed->mark_col == ed->cursor_col) return false;

	if (ed->mark_row < ed->cursor_row ||
		(ed->mark_row == ed->cursor_row && ed->mark_col < ed->cursor_col)) {
		if (start_row) *start_row = ed->mark_row;
		if (start_col) *start_col = ed->mark_col;
		if (end_row) *end_row = ed->cursor_row;
		if (end_col) *end_col = ed->cursor_col;
	} else {
		if (start_row) *start_row = ed->cursor_row;
		if (start_col) *start_col = ed->cursor_col;
		if (end_row) *end_row = ed->mark_row;
		if (end_col) *end_col = ed->mark_col;
	}
	return true;
}

/** @brief Extract the active selection into a newly allocated null-terminated string. */
char *editor_get_selected_text(const Editor *ed, size_t *out_len)
{
	size_t s_row, s_col, e_row, e_col;
	if (!editor_get_selection(ed, &s_row, &s_col, &e_row, &e_col)) {
		if (out_len) *out_len = 0;
		return NULL;
	}

	size_t s_line_len = buffer_line_len(&ed->buffer, s_row);
	if (s_col > s_line_len) s_col = s_line_len;
	size_t e_line_len = buffer_line_len(&ed->buffer, e_row);
	if (e_col > e_line_len) e_col = e_line_len;

	size_t total_len = 0;
	if (s_row == e_row) {
		total_len = (e_col > s_col) ? (e_col - s_col) : 0;
	} else {
		total_len += (s_line_len > s_col ? s_line_len - s_col : 0) + 1; /* +1 for '\n' */
		for (size_t r = s_row + 1; r < e_row; ++r) {
			total_len += buffer_line_len(&ed->buffer, r) + 1; /* +1 for '\n' */
		}
		total_len += e_col;
	}

	char *buf = (char *)malloc(total_len + 1);
	if (!buf) {
		if (out_len) *out_len = 0;
		return NULL;
	}

	size_t offset = 0;
	if (s_row == e_row) {
		const char *l = buffer_line(&ed->buffer, s_row);
		if (e_col > s_col) {
			memcpy(buf + offset, l + s_col, e_col - s_col);
			offset += (e_col - s_col);
		}
	} else {
		const char *l0 = buffer_line(&ed->buffer, s_row);
		if (s_line_len > s_col) {
			memcpy(buf + offset, l0 + s_col, s_line_len - s_col);
			offset += (s_line_len - s_col);
		}
		buf[offset++] = '\n';

		for (size_t r = s_row + 1; r < e_row; ++r) {
			const char *lr = buffer_line(&ed->buffer, r);
			size_t lr_len = buffer_line_len(&ed->buffer, r);
			if (lr_len > 0) {
				memcpy(buf + offset, lr, lr_len);
				offset += lr_len;
			}
			buf[offset++] = '\n';
		}

		const char *le = buffer_line(&ed->buffer, e_row);
		if (e_col > 0) {
			memcpy(buf + offset, le, e_col);
			offset += e_col;
		}
	}

	buf[offset] = '\0';
	if (out_len) *out_len = offset;
	return buf;
}

/** @brief Delete the active selection from the buffer under a single undo group. */
bool editor_delete_selection(Editor *ed, uint64_t group)
{
	size_t s_row, s_col, e_row, e_col;
	if (!editor_get_selection(ed, &s_row, &s_col, &e_row, &e_col)) {
		return false;
	}

	if (group == 0) {
		group = editor_begin_undo_group(ed);
	} else {
		editor_break_undo_group(ed);
	}

	size_t s_line_len = buffer_line_len(&ed->buffer, s_row);
	if (s_col > s_line_len) s_col = s_line_len;
	size_t e_line_len = buffer_line_len(&ed->buffer, e_row);
	if (e_col > e_line_len) e_col = e_line_len;

	if (s_row == e_row) {
		if (e_col > s_col) {
			buffer_delete_range(&ed->buffer, s_row, s_col, e_col - s_col, group);
		}
	} else {
		/* Step 1: On e_row, delete range [0, e_col) */
		if (e_col > 0) {
			buffer_delete_range(&ed->buffer, e_row, 0, e_col, group);
		}
		/* Step 2: On intermediate lines from e_row - 1 down to s_row + 1: */
		/* delete entire line content, then join with line below */
		for (size_t r = e_row - 1; r > s_row; --r) {
			size_t r_len = buffer_line_len(&ed->buffer, r);
			if (r_len > 0) {
				buffer_delete_range(&ed->buffer, r, 0, r_len, group);
			}
			buffer_join_lines(&ed->buffer, r, group);
		}
		/* Step 3: On s_row, delete from s_col to end of line */
		size_t cur_s_len = buffer_line_len(&ed->buffer, s_row);
		if (cur_s_len > s_col) {
			buffer_delete_range(&ed->buffer, s_row, s_col, cur_s_len - s_col, group);
		}
		/* Step 4: Join s_row with next line (which is now what remains of e_row) */
		buffer_join_lines(&ed->buffer, s_row, group);
	}

	ed->cursor_row = s_row;
	ed->cursor_col = s_col;
	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
	ed->mark_active = false;
	ed->rendered_dirty = true;
	return true;
}

/** @brief Store text in internal clipboard and sync to host terminal via ANSI OSC 52. */
static void set_clipboard(Editor *ed, const char *text, size_t len)
{
	if (!ed) return;
	free(ed->clipboard);
	ed->clipboard = NULL;
	ed->clipboard_len = 0;

	if (text && len > 0) {
		ed->clipboard = (char *)malloc(len + 1);
		if (ed->clipboard) {
			memcpy(ed->clipboard, text, len);
			ed->clipboard[len] = '\0';
			ed->clipboard_len = len;
		}

		/* Emit OSC 52 escape sequence so host terminal / OS clipboard receives the text */
		static const char b64_table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		size_t b64_len = 4 * ((len + 2) / 3);
		char *b64 = (char *)malloc(b64_len + 1);
		if (b64) {
			size_t j = 0;
			for (size_t i = 0; i < len; i += 3) {
				uint32_t octet_a = (unsigned char)text[i];
				uint32_t octet_b = (i + 1 < len) ? (unsigned char)text[i + 1] : 0;
				uint32_t octet_c = (i + 2 < len) ? (unsigned char)text[i + 2] : 0;
				uint32_t triple = (octet_a << 16) | (octet_b << 8) | octet_c;

				b64[j++] = b64_table[(triple >> 18) & 0x3F];
				b64[j++] = b64_table[(triple >> 12) & 0x3F];
				b64[j++] = (i + 1 < len) ? b64_table[(triple >> 6) & 0x3F] : '=';
				b64[j++] = (i + 2 < len) ? b64_table[triple & 0x3F] : '=';
			}
			b64[j] = '\0';
			fprintf(stdout, "\033]52;c;%s\007", b64);
			fflush(stdout);
			free(b64);
		}
	}
}

/** @brief Copy the active selection to the clipboard and clear the mark. */
bool editor_copy(Editor *ed)
{
	if (!ed) return false;
	editor_touch_key(ed);

	size_t len = 0;
	char *text = editor_get_selected_text(ed, &len);
	if (!text || len == 0) {
		free(text);
		editor_set_status(ed, "No selection to copy");
		return false;
	}

	set_clipboard(ed, text, len);
	free(text);
	ed->mark_active = false;
	editor_set_status(ed, "Copied %zu character%s", len, len == 1 ? "" : "s");
	return true;
}

/** @brief Copy the entire current line (with newline if not last line) to the clipboard. */
bool editor_copy_line(Editor *ed)
{
	if (!ed) return false;
	editor_touch_key(ed);

	size_t row = ed->cursor_row;
	size_t total = buffer_line_count(&ed->buffer);
	if (row >= total) return false;

	const char *line = buffer_line(&ed->buffer, row);
	size_t len = buffer_line_len(&ed->buffer, row);
	bool has_next = (row + 1 < total);

	size_t clip_len = len + (has_next ? 1 : 0);
	if (clip_len == 0) {
		editor_set_status(ed, "Empty line");
		return false;
	}

	char *clip = (char *)malloc(clip_len + 1);
	if (!clip) return false;
	if (len > 0) memcpy(clip, line, len);
	if (has_next) clip[len] = '\n';
	clip[clip_len] = '\0';
	set_clipboard(ed, clip, clip_len);
	free(clip);

	ed->mark_active = false;
	editor_set_status(ed, "Copied line");
	return true;
}

/** @brief Cut the active selection to the clipboard as an atomic undo group. */
bool editor_cut(Editor *ed)
{
	if (!ed) return false;
	editor_touch_key(ed);

	size_t len = 0;
	char *text = editor_get_selected_text(ed, &len);
	if (!text || len == 0) {
		free(text);
		editor_set_status(ed, "No selection to cut");
		return false;
	}

	set_clipboard(ed, text, len);
	free(text);

	uint64_t group = editor_begin_undo_group(ed);
	editor_delete_selection(ed, group);
	editor_set_status(ed, "Cut %zu character%s", len, len == 1 ? "" : "s");
	return true;
}

/** @brief Cut the entire current line (with newline if not last line) to the clipboard. */
bool editor_cut_line(Editor *ed)
{
	if (!ed) return false;
	editor_touch_key(ed);

	size_t row = ed->cursor_row;
	size_t total = buffer_line_count(&ed->buffer);
	if (row >= total) return false;

	const char *line = buffer_line(&ed->buffer, row);
	size_t len = buffer_line_len(&ed->buffer, row);
	bool has_next = (row + 1 < total);

	if (len == 0 && !has_next) {
		editor_set_status(ed, "Empty line");
		return false;
	}

	size_t clip_len = len + (has_next ? 1 : 0);
	char *clip = (char *)malloc(clip_len + 1);
	if (clip) {
		if (len > 0) memcpy(clip, line, len);
		if (has_next) clip[len] = '\n';
		clip[clip_len] = '\0';
		set_clipboard(ed, clip, clip_len);
		free(clip);
	}

	uint64_t group = editor_begin_undo_group(ed);
	if (len > 0) {
		buffer_delete_range(&ed->buffer, row, 0, len, group);
	}
	if (has_next) {
		buffer_join_lines(&ed->buffer, row, group);
	}

	ed->cursor_col = 0;
	ed->target_visual_col = 0;
	ed->mark_active = false;
	ed->rendered_dirty = true;
	editor_set_status(ed, "Cut line");
	return true;
}

/** @brief Insert arbitrary (possibly multi-line) UTF-8 text at the cursor as one undo group. */
bool editor_paste_text(Editor *ed, const char *text, size_t len)
{
	if (!ed || !text || len == 0) return false;
	editor_touch_key(ed);

	uint64_t group = editor_begin_undo_group(ed);

	if (editor_get_selection(ed, NULL, NULL, NULL, NULL)) {
		editor_delete_selection(ed, group);
	}

	size_t pos = 0;
	while (pos < len) {
		const char *nl = (const char *)memchr(text + pos, '\n', len - pos);
		if (nl) {
			size_t seg_len = (size_t)(nl - (text + pos));
			if (seg_len > 0) {
				buffer_insert_string(&ed->buffer, ed->cursor_row, ed->cursor_col,
									 text + pos, seg_len, group);
				ed->cursor_col += seg_len;
			}
			buffer_split_line(&ed->buffer, ed->cursor_row, ed->cursor_col, group);
			ed->cursor_row++;
			ed->cursor_col = 0;
			pos += seg_len + 1; /* +1 to skip '\n' */
		} else {
			size_t seg_len = len - pos;
			if (seg_len > 0) {
				buffer_insert_string(&ed->buffer, ed->cursor_row, ed->cursor_col,
									 text + pos, seg_len, group);
				ed->cursor_col += seg_len;
			}
			pos += seg_len;
		}
	}

	const char *cur_l = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(cur_l, ed->cursor_col, ed->tab_size);
	ed->rendered_dirty = true;
	return true;
}

/** @brief Paste the internal clipboard contents at the current cursor position. */
bool editor_paste(Editor *ed)
{
	if (!ed) return false;
	editor_touch_key(ed);

	if (!ed->clipboard || ed->clipboard_len == 0) {
		editor_set_status(ed, "Clipboard is empty");
		return false;
	}

	size_t len = ed->clipboard_len;
	editor_paste_text(ed, ed->clipboard, len);
	editor_set_status(ed, "Pasted %zu character%s", len, len == 1 ? "" : "s");
	return true;
}

/** @brief Kill text from cursor to end of line, or join with next line if already at EOL. */
void editor_kill_to_end_of_line(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);

	size_t line_len = buffer_line_len(&ed->buffer, ed->cursor_row);

	if (ed->cursor_col < line_len) {
		size_t kill_len = line_len - ed->cursor_col;
		const char *line = buffer_line(&ed->buffer, ed->cursor_row);
		set_clipboard(ed, line + ed->cursor_col, kill_len);

		uint64_t group = editor_begin_undo_group(ed);
		buffer_delete_range(&ed->buffer, ed->cursor_row, ed->cursor_col, kill_len, group);
		ed->rendered_dirty = true;
		ed->mark_active = false;
		editor_set_status(ed, "Killed %zu character%s", kill_len, kill_len == 1 ? "" : "s");
	} else if (ed->cursor_row + 1 < buffer_line_count(&ed->buffer)) {
		set_clipboard(ed, "\n", 1);
		uint64_t group = editor_begin_undo_group(ed);
		buffer_join_lines(&ed->buffer, ed->cursor_row, group);
		ed->rendered_dirty = true;
		ed->mark_active = false;
		editor_set_status(ed, "Killed newline");
	}
}

/** @brief Kill the word immediately preceding the cursor into the clipboard. */
void editor_kill_prev_word(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);

	if (ed->cursor_col == 0) {
		if (ed->cursor_row > 0) {
			ed->cursor_row--;
			ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
			uint64_t group = editor_begin_undo_group(ed);
			buffer_join_lines(&ed->buffer, ed->cursor_row, group);
			set_clipboard(ed, "\n", 1);
			const char *l = buffer_line(&ed->buffer, ed->cursor_row);
			ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
			ed->rendered_dirty = true;
			ed->mark_active = false;
			editor_set_status(ed, "Killed newline");
		}
		return;
	}

	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	size_t pos = ed->cursor_col;

	/* 1. Skip whitespace backwards */
	while (pos > 0 && isspace((unsigned char)line[pos - 1])) {
		pos--;
	}

	/* 2. Skip word characters backwards */
	if (pos > 0) {
		if (isalnum((unsigned char)line[pos - 1]) || line[pos - 1] == '_') {
			while (pos > 0 && (isalnum((unsigned char)line[pos - 1]) || line[pos - 1] == '_')) {
				pos--;
			}
		} else {
			while (pos > 0 && !isalnum((unsigned char)line[pos - 1]) && !isspace((unsigned char)line[pos - 1]) && line[pos - 1] != '_') {
				pos--;
			}
		}
	}

	if (pos < ed->cursor_col) {
		size_t kill_len = ed->cursor_col - pos;
		set_clipboard(ed, line + pos, kill_len);

		uint64_t group = editor_begin_undo_group(ed);
		buffer_delete_range(&ed->buffer, ed->cursor_row, pos, kill_len, group);
		ed->cursor_col = pos;
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
		ed->mark_active = false;
		editor_set_status(ed, "Killed %zu character%s", kill_len, kill_len == 1 ? "" : "s");
	}
}

/**
 * @brief Automatically break the current line if its visual width exceeds ed->wrap_col.
 *
 * Prefers breaking at the last whitespace boundary at or before ed->wrap_col,
 * removing the break whitespace and preserving leading indentation or blockquote
 * prefixes on the wrapped continuation line. Falls back to a hard break at
 * ed->wrap_col on UTF-8 boundaries when no whitespace break point exists.
 */
static void editor_auto_wrap_line(Editor *ed, uint64_t group)
{
	if (!ed || ed->wrap_mode != WRAP_MODE_HARD || ed->wrap_col <= 0) return;

	if (editor_row_in_code_fence(&ed->buffer, ed->cursor_row)) return;

	for (int iter = 0; iter < 64; ++iter) {
		size_t row = ed->cursor_row;
		const char *line = buffer_line(&ed->buffer, row);
		size_t len = buffer_line_len(&ed->buffer, row);

		if (utf8_visual_width_tabs(line, len, ed->tab_size) <= ed->wrap_col) {
			break;
		}

		/* Determine leading indentation, pipe table, blockquote, or list hanging indent */
		size_t indent = 0;
		while (indent < len && (line[indent] == ' ' || line[indent] == '\t')) {
			indent++;
		}
		/* Do not auto-wrap Markdown pipe table rows */
		if (indent < len && line[indent] == '|') {
			break;
		}

		char cont_prefix[128];
		size_t cont_prefix_len = 0;
		size_t min_break_byte = indent;
		size_t list_pref = 0;
		size_t colon_pref = 0;
		if (indent < len && line[indent] == '>') {
			size_t bq = indent;
			while (bq < len && (line[bq] == '>' || line[bq] == ' ')) {
				bq++;
			}
			int prefix_vcol = utf8_visual_width_range_tabs(line, 0, bq, 0, ed->tab_size);
			if (bq > 0 && bq < sizeof(cont_prefix) && prefix_vcol < ed->wrap_col - 2) {
				memcpy(cont_prefix, line, bq);
				cont_prefix[bq] = '\0';
				cont_prefix_len = bq;
				min_break_byte = bq;
			}
		} else if (md_detect_colon_indent(line, len, &colon_pref, NULL, NULL, 0) && colon_pref > indent) {
			int hang_w = utf8_visual_width_range_tabs(line, 0, colon_pref, 0, ed->tab_size);
			if (hang_w > 0 && (size_t)hang_w < sizeof(cont_prefix) && hang_w < ed->wrap_col - 2) {
				memset(cont_prefix, ' ', (size_t)hang_w);
				cont_prefix[hang_w] = '\0';
				cont_prefix_len = (size_t)hang_w;
				min_break_byte = colon_pref;
			}
		} else if (md_detect_list(line, len, &list_pref, NULL, 0, NULL, NULL) && list_pref > indent) {
			int hang_w = utf8_visual_width_range_tabs(line, 0, list_pref, 0, ed->tab_size);
			if (hang_w > 0 && (size_t)hang_w < sizeof(cont_prefix) && hang_w < ed->wrap_col - 2) {
				memset(cont_prefix, ' ', (size_t)hang_w);
				cont_prefix[hang_w] = '\0';
				cont_prefix_len = (size_t)hang_w;
				min_break_byte = list_pref;
			}
		} else {
			int prefix_vcol = utf8_visual_width_range_tabs(line, 0, indent, 0, ed->tab_size);
			if (indent > 0 && indent < sizeof(cont_prefix) && prefix_vcol < ed->wrap_col - 2) {
				memcpy(cont_prefix, line, indent);
				cont_prefix[indent] = '\0';
				cont_prefix_len = indent;
				min_break_byte = indent;
			}
		}
		if (cont_prefix_len == 0) {
			cont_prefix[0] = '\0';
			min_break_byte = 0;
		}

		/* Scan UTF-8 characters to find the best break position at or before wrap_col */
		size_t pos = 0;
		int vcol = 0;
		bool found_ws = false;
		size_t last_ws_byte = 0;
		size_t hard_break_byte = 0;

		while (pos < len) {
			size_t ch_len = utf8_char_len((unsigned char)line[pos]);
			if (pos + ch_len > len) ch_len = len - pos;
			int ch_w = utf8_visual_width_range_tabs(line, pos, pos + ch_len, vcol, ed->tab_size);

			if (pos >= min_break_byte && vcol <= ed->wrap_col &&
				(line[pos] == ' ' || line[pos] == '\t')) {
				found_ws = true;
				last_ws_byte = pos;
			}

			if (vcol + ch_w <= ed->wrap_col) {
				hard_break_byte = pos + ch_len;
			}

			if (vcol > ed->wrap_col) {
				break;
			}

			vcol += ch_w;
			pos += ch_len;
		}

		if (found_ws) {
			/* Expand to contiguous whitespace run at the break point */
			size_t ws_start = last_ws_byte;
			while (ws_start > min_break_byte &&
				   (line[ws_start - 1] == ' ' || line[ws_start - 1] == '\t')) {
				ws_start--;
			}
			size_t ws_end = last_ws_byte + 1;
			while (ws_end < len &&
				   (line[ws_end] == ' ' || line[ws_end] == '\t')) {
				ws_end++;
			}

			size_t old_cursor_col = ed->cursor_col;

			buffer_delete_range(&ed->buffer, row, ws_start, ws_end - ws_start, group);
			buffer_split_line(&ed->buffer, row, ws_start, group);
			if (cont_prefix_len > 0) {
				buffer_insert_string(&ed->buffer, row + 1, 0, cont_prefix, cont_prefix_len, group);
			}

			if (old_cursor_col >= ws_start) {
				ed->cursor_row = row + 1;
				if (old_cursor_col > ws_end) {
					ed->cursor_col = cont_prefix_len + (old_cursor_col - ws_end);
				} else {
					ed->cursor_col = cont_prefix_len;
				}
			}
		} else {
			/* Do not hard-split an unbreakable URL token */
			if (strstr(line + min_break_byte, "http://") != NULL ||
				strstr(line + min_break_byte, "https://") != NULL) {
				break;
			}
			/* No whitespace break point: hard break at wrap_col boundary */
			if (hard_break_byte == 0) {
				hard_break_byte = utf8_next_char(line, 0, len);
			}
			if (hard_break_byte >= len) {
				break;
			}

			size_t old_cursor_col = ed->cursor_col;

			buffer_split_line(&ed->buffer, row, hard_break_byte, group);
			if (cont_prefix_len > 0) {
				buffer_insert_string(&ed->buffer, row + 1, 0, cont_prefix, cont_prefix_len, group);
			}

			if (old_cursor_col >= hard_break_byte) {
				ed->cursor_row = row + 1;
				ed->cursor_col = cont_prefix_len + (old_cursor_col - hard_break_byte);
			}
		}

		/* If cursor stayed on the original row, that row is now <= wrap_col */
		if (ed->cursor_row == row) {
			break;
		}
	}
}

/** @brief Insert or overwrite a UTF-8 character sequence, applying auto line wrap. */
void editor_insert_char(Editor *ed, const char *utf8_seq, size_t len)
{
	if (!ed || !utf8_seq || len == 0) return;
	editor_touch_key(ed);
	if (ed->scroll_row > ed->cursor_row) ed->scroll_row = ed->cursor_row;

	if (editor_get_selection(ed, NULL, NULL, NULL, NULL)) {
		uint64_t group = editor_begin_undo_group(ed);
		editor_delete_selection(ed, group);
		buffer_insert_string(&ed->buffer, ed->cursor_row, ed->cursor_col, utf8_seq, len, group);
		ed->cursor_col += len;
		editor_auto_wrap_line(ed, group);
		const char *line = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
		return;
	}

	size_t line_len = buffer_line_len(&ed->buffer, ed->cursor_row);
	uint64_t group;

	if (ed->insert_mode || ed->cursor_col >= line_len) {
		/* Insert mode (or at line end in overwrite mode): insert character */
		group = acquire_typing_undo_group(ed, 1);
		if (buffer_insert_string(&ed->buffer, ed->cursor_row, ed->cursor_col, utf8_seq, len, group)) {
			ed->cursor_col += len;
			editor_auto_wrap_line(ed, group);
			record_typing_undo_group(ed, 1);
		}
	} else {
		/* Overwrite mode: replace existing character at cursor */
		const char *cur_line = buffer_line(&ed->buffer, ed->cursor_row);
		size_t old_char_len = utf8_char_len((unsigned char)cur_line[ed->cursor_col]);
		group = editor_begin_undo_group(ed);
		if (buffer_delete_range(&ed->buffer, ed->cursor_row, ed->cursor_col, old_char_len, group) &&
			buffer_insert_string(&ed->buffer, ed->cursor_row, ed->cursor_col, utf8_seq, len, group)) {
			ed->cursor_col += len;
			editor_auto_wrap_line(ed, group);
		}
	}

	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
	ed->rendered_dirty = true;
}

/** @brief Delete the active selection or the UTF-8 character preceding the cursor. */
void editor_backspace(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	if (ed->scroll_row > ed->cursor_row) ed->scroll_row = ed->cursor_row;
	if (editor_get_selection(ed, NULL, NULL, NULL, NULL)) {
		uint64_t group = editor_begin_undo_group(ed);
		editor_delete_selection(ed, group);
		return;
	}
	uint64_t group = acquire_typing_undo_group(ed, 2);
	if (buffer_backspace(&ed->buffer, &ed->cursor_row, &ed->cursor_col, group)) {
		const char *line = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
		record_typing_undo_group(ed, 2);
	}
}

/** @brief Delete the active selection or the UTF-8 character at the cursor. */
void editor_delete(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	if (ed->scroll_row > ed->cursor_row) ed->scroll_row = ed->cursor_row;
	if (editor_get_selection(ed, NULL, NULL, NULL, NULL)) {
		uint64_t group = editor_begin_undo_group(ed);
		editor_delete_selection(ed, group);
		return;
	}
	uint64_t group = acquire_typing_undo_group(ed, 3);
	if (buffer_delete(&ed->buffer, ed->cursor_row, ed->cursor_col, group)) {
		const char *line = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
		record_typing_undo_group(ed, 3);
	}
}

/** @brief Insert a newline with smart list/task continuation and indentation matching. */
void editor_smart_enter(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	if (ed->scroll_row > ed->cursor_row) ed->scroll_row = ed->cursor_row;
	uint64_t group = editor_begin_undo_group(ed);

	if (editor_get_selection(ed, NULL, NULL, NULL, NULL)) {
		editor_delete_selection(ed, group);
	}

	const char *cur_line = buffer_line(&ed->buffer, ed->cursor_row);
	size_t cur_len = buffer_line_len(&ed->buffer, ed->cursor_row);

	size_t prefix_len = 0;
	char bullet[16] = {0};
	bool is_task = false;
	bool task_checked = false;

	bool in_fence = editor_row_in_code_fence(&ed->buffer, ed->cursor_row);
	bool is_list = (!in_fence) &&
		md_detect_list(cur_line, cur_len, &prefix_len, bullet, sizeof(bullet),
					   &is_task, &task_checked);
	size_t colon_pref_len = 0;
	char colon_marker[64] = {0};
	bool is_colon = (!in_fence && !is_list) &&
		md_detect_colon_indent(cur_line, cur_len, &colon_pref_len, NULL,
							   colon_marker, sizeof(colon_marker));

	if (is_list && ed->cursor_col >= prefix_len) {
		/* Test if the current list item is completely empty after the bullet */
		size_t after_prefix = prefix_len;
		while (after_prefix < cur_len && isspace((unsigned char)cur_line[after_prefix])) after_prefix++;

		if (after_prefix >= cur_len) {
			/* Empty list item: clear the line and exit list mode */
			buffer_replace_line(&ed->buffer, ed->cursor_row, "", 0, group);
			ed->cursor_col = 0;
			ed->target_visual_col = 0;
			ed->rendered_dirty = true;
			return;
		}

		/* Copy leading indentation BEFORE splitting the line so arbitrary indent lengths work */
		size_t indent = 0;
		while (indent < cur_len && (cur_line[indent] == ' ' || cur_line[indent] == '\t')) indent++;
		if (ed->cursor_col < indent) indent = ed->cursor_col;

		char next_prefix_stack[128];
		size_t np_cap = indent + 32;
		char *next_prefix = (np_cap <= sizeof(next_prefix_stack))
			? next_prefix_stack : (char *)malloc(np_cap);
		if (!next_prefix) {
			next_prefix = next_prefix_stack;
			np_cap = sizeof(next_prefix_stack);
			if (indent > np_cap - 24) indent = np_cap - 24;
		}
		if (indent > 0) {
			memcpy(next_prefix, cur_line, indent);
		}
		next_prefix[indent] = '\0';

		if (is_task) {
			char bchar = (bullet[0] == '-' || bullet[0] == '*' || bullet[0] == '+') ? bullet[0] : '-';
			snprintf(next_prefix + indent, np_cap - indent, "%c [ ] ", bchar);
		} else if (isdigit((unsigned char)bullet[0])) {
			int num = atoi(bullet);
			char delim = '.';
			for (size_t k = 0; bullet[k]; ++k) {
				if (bullet[k] == '.' || bullet[k] == ')') {
					delim = bullet[k];
					break;
				}
			}
			snprintf(next_prefix + indent, np_cap - indent, "%d%c ", num + 1, delim);
		} else {
			snprintf(next_prefix + indent, np_cap - indent, "%s", bullet);
		}

		/* Split current line at cursor position */
		buffer_split_line(&ed->buffer, ed->cursor_row, ed->cursor_col, group);
		ed->cursor_row++;
		ed->cursor_col = 0;

		size_t nplen = strlen(next_prefix);
		buffer_insert_string(&ed->buffer, ed->cursor_row, 0, next_prefix, nplen, group);
		ed->cursor_col = nplen;
		if (next_prefix != next_prefix_stack) free(next_prefix);
	} else if (is_colon && ed->cursor_col >= colon_pref_len) {
		size_t after_prefix = colon_pref_len;
		while (after_prefix < cur_len && isspace((unsigned char)cur_line[after_prefix])) after_prefix++;

		if (after_prefix >= cur_len) {
			/* Empty ':' indent line: clear the line and exit indent mode */
			buffer_replace_line(&ed->buffer, ed->cursor_row, "", 0, group);
			ed->cursor_col = 0;
			ed->target_visual_col = 0;
			ed->rendered_dirty = true;
			return;
		}

		size_t indent = 0;
		while (indent < cur_len && (cur_line[indent] == ' ' || cur_line[indent] == '\t')) indent++;
		if (ed->cursor_col < indent) indent = ed->cursor_col;

		size_t mlen = strlen(colon_marker);
		char next_prefix_stack[128];
		size_t np_cap = indent + mlen + 4;
		char *next_prefix = (np_cap <= sizeof(next_prefix_stack))
			? next_prefix_stack : (char *)malloc(np_cap);
		if (!next_prefix) {
			next_prefix = next_prefix_stack;
			np_cap = sizeof(next_prefix_stack);
			if (indent + mlen >= np_cap) indent = 0;
		}
		if (indent > 0) memcpy(next_prefix, cur_line, indent);
		snprintf(next_prefix + indent, np_cap - indent, "%s", colon_marker);

		buffer_split_line(&ed->buffer, ed->cursor_row, ed->cursor_col, group);
		ed->cursor_row++;
		ed->cursor_col = 0;

		size_t nplen = strlen(next_prefix);
		buffer_insert_string(&ed->buffer, ed->cursor_row, 0, next_prefix, nplen, group);
		ed->cursor_col = nplen;
		if (next_prefix != next_prefix_stack) free(next_prefix);
	} else {
		/* Standard auto-indent matching leading whitespace (copied before split) */
		size_t indent = 0;
		while (indent < cur_len && (cur_line[indent] == ' ' || cur_line[indent] == '\t')) indent++;
		if (ed->cursor_col < indent) indent = ed->cursor_col;

		char indent_stack[128];
		char *indent_buf = indent_stack;
		if (indent > sizeof(indent_stack)) {
			indent_buf = (char *)malloc(indent);
			if (!indent_buf) indent = 0;
		}
		if (indent > 0) memcpy(indent_buf, cur_line, indent);

		buffer_split_line(&ed->buffer, ed->cursor_row, ed->cursor_col, group);
		ed->cursor_row++;
		ed->cursor_col = 0;

		if (indent > 0) {
			buffer_insert_string(&ed->buffer, ed->cursor_row, 0, indent_buf, indent, group);
			ed->cursor_col = indent;
		}
		if (indent_buf != indent_stack) free(indent_buf);
	}

	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
	ed->rendered_dirty = true;
}

/** @brief Indent the current line by two leading spaces. */
/** @brief Indent the current line or all lines in an active selection by ed->tab_size spaces. */
void editor_indent(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);

	size_t nspaces = (ed->tab_size >= MDE_TAB_SIZE_MIN && ed->tab_size <= MDE_TAB_SIZE_MAX)
		? (size_t)ed->tab_size : MDE_TAB_SIZE_DEFAULT;
	char sp[MDE_TAB_SIZE_MAX + 1];
	memset(sp, ' ', nspaces);
	sp[nspaces] = '\0';

	uint64_t group = editor_begin_undo_group(ed);
	size_t s_row = 0, s_col = 0, e_row = 0, e_col = 0;
	if (editor_get_selection(ed, &s_row, &s_col, &e_row, &e_col)) {
		if (e_col == 0 && e_row > s_row)
			e_row--;
		for (size_t r = s_row; r <= e_row; ++r) {
			buffer_insert_string(&ed->buffer, r, 0, sp, nspaces, group);
		}
		if (ed->mark_row >= s_row && ed->mark_row <= e_row)
			ed->mark_col += nspaces;
		if (ed->cursor_row >= s_row && ed->cursor_row <= e_row)
			ed->cursor_col += nspaces;
	} else {
		buffer_insert_string(&ed->buffer, ed->cursor_row, 0, sp, nspaces, group);
		ed->cursor_col += nspaces;
	}

	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
	ed->rendered_dirty = true;
}

/** @brief Remove up to ed->tab_size leading spaces from the current line or active selection. */
void editor_unindent(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);

	size_t max_sp = (ed->tab_size >= MDE_TAB_SIZE_MIN && ed->tab_size <= MDE_TAB_SIZE_MAX)
		? (size_t)ed->tab_size : MDE_TAB_SIZE_DEFAULT;

	size_t s_row = 0, s_col = 0, e_row = 0, e_col = 0;
	if (editor_get_selection(ed, &s_row, &s_col, &e_row, &e_col)) {
		if (e_col == 0 && e_row > s_row)
			e_row--;
		uint64_t group = 0;
		bool changed = false;
		for (size_t r = s_row; r <= e_row; ++r) {
			const char *l = buffer_line(&ed->buffer, r);
			size_t remove_len = 0;
			if (l[0] == '\t') {
				remove_len = 1;
			} else {
				while (remove_len < max_sp && l[remove_len] == ' ')
					remove_len++;
			}
			if (remove_len > 0) {
				if (group == 0)
					group = editor_begin_undo_group(ed);
				buffer_delete_range(&ed->buffer, r, 0, remove_len, group);
				if (r == ed->mark_row)
					ed->mark_col = (ed->mark_col >= remove_len) ? (ed->mark_col - remove_len) : 0;
				if (r == ed->cursor_row)
					ed->cursor_col = (ed->cursor_col >= remove_len) ? (ed->cursor_col - remove_len) : 0;
				changed = true;
			}
		}
		if (changed) {
			const char *l = buffer_line(&ed->buffer, ed->cursor_row);
			ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
			ed->rendered_dirty = true;
		}
		return;
	}

	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	size_t remove_len = 0;
	if (line[0] == '\t') {
		remove_len = 1;
	} else {
		while (remove_len < max_sp && line[remove_len] == ' ') remove_len++;
	}
	if (remove_len > 0) {
		uint64_t group = editor_begin_undo_group(ed);
		buffer_delete_range(&ed->buffer, ed->cursor_row, 0, remove_len, group);
		if (ed->cursor_col >= remove_len) ed->cursor_col -= remove_len;
		else ed->cursor_col = 0;
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
	}
}

/** @brief Set, toggle, or cycle ATX Markdown heading level (1-6, or 0 to cycle 0..6). */
void editor_cycle_heading(Editor *ed, int target_level)
{
	if (!ed || target_level < 0 || target_level > 6)
		return;
	editor_touch_key(ed);

	size_t row = ed->cursor_row;
	const char *line = buffer_line(&ed->buffer, row);
	size_t len = buffer_line_len(&ed->buffer, row);

	size_t indent = 0;
	while (indent < len && (line[indent] == ' ' || line[indent] == '\t'))
		indent++;

	int cur_level = 0;
	size_t old_prefix_len = 0;
	if (indent < len && line[indent] == '#') {
		size_t h = indent;
		while (h < len && line[h] == '#')
			h++;
		int lvl = (int)(h - indent);
		if (lvl >= 1 && lvl <= 6 && (h == len || line[h] == ' ' || line[h] == '\t')) {
			cur_level = lvl;
			size_t after = h;
			while (after < len && (line[after] == ' ' || line[after] == '\t'))
				after++;
			old_prefix_len = after - indent;
		}
	}

	int new_level = (target_level == 0)
		? ((cur_level + 1) % 7)
		: ((cur_level == target_level) ? 0 : target_level);

	char new_prefix[16] = {0};
	size_t new_prefix_len = 0;
	if (new_level > 0) {
		memset(new_prefix, '#', (size_t)new_level);
		new_prefix[new_level] = ' ';
		new_prefix_len = (size_t)new_level + 1;
	}

	uint64_t group = editor_begin_undo_group(ed);
	if (old_prefix_len > 0)
		buffer_delete_range(&ed->buffer, row, indent, old_prefix_len, group);
	if (new_prefix_len > 0)
		buffer_insert_string(&ed->buffer, row, indent, new_prefix, new_prefix_len, group);

	if (ed->cursor_col >= indent + old_prefix_len) {
		ed->cursor_col = ed->cursor_col - old_prefix_len + new_prefix_len;
	} else if (ed->cursor_col > indent) {
		ed->cursor_col = indent + new_prefix_len;
	}

	const char *l = buffer_line(&ed->buffer, row);
	ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
	ed->rendered_dirty = true;
	if (new_level > 0)
		editor_set_status(ed, "Heading: H%d", new_level);
	else
		editor_set_status(ed, "Heading cleared");
}

/** @brief Jump to the next/previous cell in a Markdown pipe table row (adding a row at end on forward Tab). */
bool editor_table_jump_cell(Editor *ed, bool forward)
{
	if (!ed)
		return false;
	size_t row = ed->cursor_row;
	if (editor_row_in_code_fence(&ed->buffer, row))
		return false;
	const char *line = buffer_line(&ed->buffer, row);
	size_t len = buffer_line_len(&ed->buffer, row);

	size_t indent = 0;
	while (indent < len && (line[indent] == ' ' || line[indent] == '\t'))
		indent++;
	if (indent >= len || line[indent] != '|')
		return false;

	/* Collect unescaped pipe byte offsets on this row (ignoring pipes inside inline code) */
	size_t pipes[64];
	size_t npipes = 0;
	bool in_code_span = false;
	for (size_t i = indent; i < len && npipes < 64; ++i) {
		if (line[i] == '`') {
			size_t bs = 0;
			size_t p = i;
			while (p > 0 && line[p - 1] == '\\') { bs++; p--; }
			if ((bs % 2) == 0) in_code_span = !in_code_span;
			continue;
		}
		if (in_code_span) continue;
		if (line[i] == '|') {
			size_t bs = 0;
			size_t p = i;
			while (p > 0 && line[p - 1] == '\\') {
				bs++;
				p--;
			}
			if ((bs % 2) == 0)
				pipes[npipes++] = i;
		}
	}
	if (npipes < 2)
		return false;

	/* If cursor sits in leading indentation before the first '|', Tab enters cell 0 */
	if (forward && ed->cursor_col < pipes[0]) {
		size_t target = pipes[0] + 1;
		if (target < len && line[target] == ' ') target++;
		ed->cursor_col = target;
		ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
		return true;
	}

	/* Locate which cell index [0 .. npipes - 2] the cursor is in */
	size_t ncells = npipes - 1;
	size_t cur_cell = 0;
	for (size_t c = 0; c < ncells; ++c) {
		if (ed->cursor_col >= pipes[c] && ed->cursor_col <= pipes[c + 1]) {
			cur_cell = c;
			break;
		}
		if (ed->cursor_col > pipes[c + 1])
			cur_cell = c;
	}

	if (forward) {
		if (cur_cell + 1 < ncells) {
			size_t target = pipes[cur_cell + 1] + 1;
			if (target < len && line[target] == ' ')
				target++;
			ed->cursor_col = target;
			ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
			return true;
		}

		/* At last cell of row: jump to first cell of next table row, or append a new table row */
		size_t total = buffer_line_count(&ed->buffer);
		if (row + 1 < total) {
			const char *nl = buffer_line(&ed->buffer, row + 1);
			size_t nlen = buffer_line_len(&ed->buffer, row + 1);
			size_t ni = 0;
			while (ni < nlen && (nl[ni] == ' ' || nl[ni] == '\t'))
				ni++;
			if (ni < nlen && nl[ni] == '|') {
				size_t target = ni + 1;
				if (target < nlen && nl[target] == ' ')
					target++;
				ed->cursor_row = row + 1;
				ed->cursor_col = target;
				ed->target_visual_col = utf8_byte_to_col_tabs(nl, ed->cursor_col, ed->tab_size);
				return true;
			}
		}

		/* Append a new empty pipe row with the same indentation and column count */
		size_t need = indent + 1 + ncells * 4 + 1;
		char *new_row = (char *)malloc(need);
		if (!new_row)
			return true;
		size_t pos = 0;
		if (indent > 0) {
			memcpy(new_row, line, indent);
			pos += indent;
		}
		new_row[pos++] = '|';
		for (size_t c = 0; c < ncells; ++c) {
			memcpy(new_row + pos, "   |", 4);
			pos += 4;
		}
		new_row[pos] = '\0';

		uint64_t group = editor_begin_undo_group(ed);
		buffer_split_line(&ed->buffer, row, len, group);
		buffer_insert_string(&ed->buffer, row + 1, 0, new_row, pos, group);
		free(new_row);

		ed->cursor_row = row + 1;
		ed->cursor_col = indent + 2;
		const char *cl = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(cl, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
		return true;
	}

	/* Backward cell navigation */
	if (cur_cell > 0) {
		size_t target = pipes[cur_cell - 1] + 1;
		if (target < len && line[target] == ' ')
			target++;
		ed->cursor_col = target;
		ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
		return true;
	}

	if (row > 0) {
		const char *pl = buffer_line(&ed->buffer, row - 1);
		size_t plen = buffer_line_len(&ed->buffer, row - 1);
		size_t pi = 0;
		while (pi < plen && (pl[pi] == ' ' || pl[pi] == '\t'))
			pi++;
		if (pi < plen && pl[pi] == '|') {
			/* Find second-to-last unescaped pipe on previous row (ignoring inline code) */
			size_t pp[64];
			size_t npp = 0;
			bool prev_code = false;
			for (size_t i = pi; i < plen && npp < 64; ++i) {
				if (pl[i] == '`') {
					size_t bs = 0;
					size_t p = i;
					while (p > 0 && pl[p - 1] == '\\') { bs++; p--; }
					if ((bs % 2) == 0) prev_code = !prev_code;
					continue;
				}
				if (prev_code) continue;
				if (pl[i] == '|') {
					size_t bs = 0;
					size_t p = i;
					while (p > 0 && pl[p - 1] == '\\') {
						bs++;
						p--;
					}
					if ((bs % 2) == 0)
						pp[npp++] = i;
				}
			}
			if (npp >= 2) {
				size_t target = pp[npp - 2] + 1;
				if (target < plen && pl[target] == ' ')
					target++;
				ed->cursor_row = row - 1;
				ed->cursor_col = target;
				ed->target_visual_col = utf8_byte_to_col_tabs(pl, ed->cursor_col, ed->tab_size);
				return true;
			}
		}
	}

	return true;
}

/** @brief Toggle between Insert mode (steady block) and Overwrite mode (steady underline). */
void editor_toggle_insert_mode(Editor *ed)
{
	if (!ed) return;
	ed->insert_mode = !ed->insert_mode;
	editor_touch_key(ed);
	if (ed->insert_mode) {
		editor_set_status(ed, "INSERT Mode (Block cursor)");
	} else {
		editor_set_status(ed, "OVERWRITE Mode (Underscore cursor)");
	}
}

/** @brief Shift/cycle between line wrap modes: Soft -> Hard -> Off -> Soft. */
void editor_cycle_wrap_mode(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	switch (ed->wrap_mode) {
	case WRAP_MODE_SOFT:
		ed->wrap_mode = WRAP_MODE_HARD;
		ed->scroll_subline = 0;
		if (ed->wrap_col <= 0) ed->wrap_col = MDE_WRAP_COL_DEFAULT;
		editor_set_status(ed, "Line wrap: Hard (%d cols)", ed->wrap_col);
		break;
	case WRAP_MODE_HARD:
		ed->wrap_mode = WRAP_MODE_OFF;
		ed->scroll_subline = 0;
		editor_set_status(ed, "Line wrap: Off (no wrap)");
		break;
	case WRAP_MODE_OFF:
	default:
		ed->wrap_mode = WRAP_MODE_SOFT;
		ed->scroll_col = 0;
		ed->scroll_subline = 0;
		editor_set_status(ed, "Line wrap: Soft (visual)");
		break;
	}
	editor_sync_target_col(ed);
	ed->rendered_dirty = true;
}

/** @brief Set the editor line wrap mode. */
void editor_set_wrap_mode(Editor *ed, WrapMode mode)
{
	if (!ed) return;
	ed->wrap_mode = mode;
	ed->scroll_subline = 0;
	if (mode == WRAP_MODE_SOFT) ed->scroll_col = 0;
	editor_sync_target_col(ed);
	ed->rendered_dirty = true;
}

/** @brief Return the current editor line wrap mode. */
WrapMode editor_get_wrap_mode(const Editor *ed)
{
	return ed ? ed->wrap_mode : WRAP_MODE_SOFT;
}

/** @brief Parse a wrap specification ("soft", "hard", "off", "none", "0", or "20"-"255"). */
bool editor_parse_wrap_spec(const char *str, WrapMode *out_mode, int *out_cols)
{
	if (!str) return false;
	while (*str && isspace((unsigned char)*str)) str++;
	if (*str == '\0') return false;

	const char *end = str + strlen(str);
	while (end > str && isspace((unsigned char)*(end - 1))) end--;
	size_t len = (size_t)(end - str);

	if (len == 4 && strncasecmp(str, "soft", 4) == 0) {
		if (out_mode) *out_mode = WRAP_MODE_SOFT;
		return true;
	}
	if (len == 4 && strncasecmp(str, "hard", 4) == 0) {
		if (out_mode) *out_mode = WRAP_MODE_HARD;
		if (out_cols) *out_cols = MDE_WRAP_COL_DEFAULT;
		return true;
	}
	if ((len == 3 && strncasecmp(str, "off", 3) == 0) ||
		(len == 4 && strncasecmp(str, "none", 4) == 0) ||
		(len == 1 && str[0] == '0')) {
		if (out_mode) *out_mode = WRAP_MODE_OFF;
		if (out_cols) *out_cols = MDE_WRAP_COL_OFF;
		return true;
	}

	int cols = 0;
	if (editor_parse_wrap_col(str, &cols)) {
		if (cols == MDE_WRAP_COL_OFF) {
			if (out_mode) *out_mode = WRAP_MODE_OFF;
			if (out_cols) *out_cols = MDE_WRAP_COL_OFF;
		} else {
			if (out_mode) *out_mode = WRAP_MODE_HARD;
			if (out_cols) *out_cols = cols;
		}
		return true;
	}
	return false;
}

/** @brief Validate and update the automatic line break column width (20-255 or 0=off). */
bool editor_set_wrap_col(Editor *ed, int cols)
{
	if (!ed) return false;
	if (cols != MDE_WRAP_COL_OFF && (cols < MDE_WRAP_COL_MIN || cols > MDE_WRAP_COL_MAX)) {
		return false;
	}
	ed->wrap_col = cols;
	if (cols == MDE_WRAP_COL_OFF) {
		ed->wrap_mode = WRAP_MODE_OFF;
	} else {
		ed->wrap_mode = WRAP_MODE_HARD;
	}
	editor_touch_key(ed);
	if (cols == MDE_WRAP_COL_OFF) {
		editor_set_status(ed, "Line wrap: Off");
	} else {
		editor_set_status(ed, "Line wrap: Hard (%d columns)", cols);
	}
	ed->rendered_dirty = true;
	return true;
}

/** @brief Parse a wrap width string ("20"-"255", "0", "off", "none") into out_cols. */
bool editor_parse_wrap_col(const char *str, int *out_cols)
{
	if (!str || !out_cols) return false;

	while (*str && isspace((unsigned char)*str)) str++;
	if (*str == '\0') return false;

	/* Extract trimmed token */
	const char *end = str + strlen(str);
	while (end > str && isspace((unsigned char)*(end - 1))) end--;
	size_t tok_len = (size_t)(end - str);

	if ((tok_len == 3 && (tolower((unsigned char)str[0]) == 'o' &&
						  tolower((unsigned char)str[1]) == 'f' &&
						  tolower((unsigned char)str[2]) == 'f')) ||
		(tok_len == 4 && (tolower((unsigned char)str[0]) == 'n' &&
						  tolower((unsigned char)str[1]) == 'o' &&
						  tolower((unsigned char)str[2]) == 'n' &&
						  tolower((unsigned char)str[3]) == 'e'))) {
		*out_cols = MDE_WRAP_COL_OFF;
		return true;
	}

	/* Must be purely digits (no sign or trailing junk) */
	for (size_t i = 0; i < tok_len; ++i) {
		if (!isdigit((unsigned char)str[i])) return false;
	}

	char *parse_end = NULL;
	long val = strtol(str, &parse_end, 10);
	if (parse_end != end) return false;

	if (val == 0) {
		*out_cols = MDE_WRAP_COL_OFF;
		return true;
	}
	if (val >= MDE_WRAP_COL_MIN && val <= MDE_WRAP_COL_MAX) {
		*out_cols = (int)val;
		return true;
	}

	return false;
}

/** @brief Toggle a Markdown task checkbox (`- [ ]` <-> `- [x]`) or turn line into a task. */
void editor_toggle_checkbox(Editor *ed)
{
	if (!ed) return;
	editor_touch_key(ed);
	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	size_t len = buffer_line_len(&ed->buffer, ed->cursor_row);

	bool in_code = false;
	char lang[32] = {0};
	MdParsedLine pl;
	md_parse_line(line, len, &in_code, lang, sizeof(lang), &pl);

	uint64_t group = editor_begin_undo_group(ed);

	if (pl.is_task) {
		/* Toggle [ ] <-> [x] */
		size_t b_start = pl.task_bracket_start;
		if (b_start + 2 < len) {
			char replace_char = pl.task_checked ? ' ' : 'x';
			char new_box[4];
			snprintf(new_box, sizeof(new_box), "[%c]", replace_char);
			buffer_delete_range(&ed->buffer, ed->cursor_row, b_start, 3, group);
			buffer_insert_string(&ed->buffer, ed->cursor_row, b_start, new_box, 3, group);
			editor_set_status(ed, "Toggled checkbox: %s", pl.task_checked ? "Unchecked" : "Checked");
		}
	} else if (pl.is_list_item) {
		/* Convert list item into a task item */
		size_t prefix_len = 0;
		char bullet[16] = {0};
		bool is_t = false, t_chk = false;
		if (md_detect_list(line, len, &prefix_len, bullet, sizeof(bullet), &is_t, &t_chk)) {
			buffer_insert_string(&ed->buffer, ed->cursor_row, prefix_len, "[ ] ", 4, group);
			if (ed->cursor_col >= prefix_len) ed->cursor_col += 4;
			editor_set_status(ed, "Converted to Task Checkbox: [ ]");
		}
	} else {
		/* Add "- [ ] " at current indentation */
		size_t indent = 0;
		while (indent < len && (line[indent] == ' ' || line[indent] == '\t')) indent++;
		buffer_insert_string(&ed->buffer, ed->cursor_row, indent, "- [ ] ", 6, group);
		ed->cursor_col += 6;
		editor_set_status(ed, "Created new Task: - [ ]");
	}

	md_parsed_line_free(&pl);
	const char *l = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
	ed->rendered_dirty = true;
}

/** @brief Wrap the active single-line selection with marker, or insert paired markers. */
void editor_wrap_format(Editor *ed, const char *marker)
{
	if (!ed || !marker) return;
	editor_touch_key(ed);
	uint64_t group = editor_begin_undo_group(ed);
	size_t mlen = strlen(marker);

	size_t s_row, s_col, e_row, e_col;
	if (editor_get_selection(ed, &s_row, &s_col, &e_row, &e_col)) {
		if (s_row == e_row) {
			/* Wrap existing single-line selection */
			buffer_insert_string(&ed->buffer, s_row, s_col, marker, mlen, group);
			buffer_insert_string(&ed->buffer, s_row, e_col + mlen, marker, mlen, group);
			ed->cursor_row = s_row;
			ed->cursor_col = e_col + 2 * mlen;
		} else {
			/* Wrap multi-line selection across start and end positions */
			buffer_insert_string(&ed->buffer, s_row, s_col, marker, mlen, group);
			buffer_insert_string(&ed->buffer, e_row, e_col, marker, mlen, group);
			ed->cursor_row = e_row;
			ed->cursor_col = e_col + mlen;
		}
		ed->mark_active = false;
	} else if (mlen > 0) {
		/* Insert marker twice (opening and closing), leaving cursor in the middle */
		char both_stack[64];
		char *both = both_stack;
		size_t both_len = mlen * 2;
		if (both_len + 1 > sizeof(both_stack)) {
			both = (char *)malloc(both_len + 1);
			if (!both) return;
		}
		memcpy(both, marker, mlen);
		memcpy(both + mlen, marker, mlen);
		both[both_len] = '\0';
		buffer_insert_string(&ed->buffer, ed->cursor_row, ed->cursor_col, both, both_len, group);
		if (both != both_stack) free(both);
		ed->cursor_col += mlen;
	}

	const char *l = buffer_line(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
	ed->rendered_dirty = true;
}

typedef enum {
	RFL_NON_REFLOWABLE = 0,
	RFL_PARAGRAPH,
	RFL_LIST_ITEM,
	RFL_COLON_INDENT,
	RFL_FOOTNOTE_DEF,
	RFL_TABLE_ROW
} ReflowLineKind;

typedef struct {
	ReflowLineKind kind;
	size_t bq_depth;        /**< Number of leading '>' blockquote markers */
	size_t bq_lead_len;     /**< Leading whitespace bytes before first '>' */
	size_t bq_end;          /**< Byte offset immediately after blockquote prefix */
	size_t content_start;   /**< Byte offset where reflowable content begins */
	char bq_prefix[128];    /**< Normalized blockquote prefix (e.g. "> ", "> > ") */
	char first_prefix[128]; /**< Prefix for the first line of the reflowed block */
	char cont_prefix[128];  /**< Prefix for wrapped continuation lines */
} ReflowLineInfo;

/** @brief Return true if c is horizontal whitespace or stray CR treated as breakable space. */
static bool is_reflow_ws(char c)
{
	return (c == ' ' || c == '\t' || c == '\r');
}

/** @brief Detect YAML front matter at the top of the document (lines 0..*out_end_row). */
static bool find_front_matter_end(const Buffer *buf, size_t *out_end_row)
{
	if (!buf || buffer_line_count(buf) < 2) return false;
	const char *l0 = buffer_line(buf, 0);
	size_t len0 = buffer_line_len(buf, 0);
	size_t s0 = 0;
	while (s0 < len0 && is_reflow_ws(l0[s0])) s0++;
	size_t e0 = len0;
	while (e0 > s0 && is_reflow_ws(l0[e0 - 1])) e0--;
	if (e0 - s0 != 3 || memcmp(l0 + s0, "---", 3) != 0) return false;

	size_t total = buffer_line_count(buf);
	for (size_t r = 1; r < total; ++r) {
		const char *l = buffer_line(buf, r);
		size_t len = buffer_line_len(buf, r);
		size_t s = 0;
		while (s < len && is_reflow_ws(l[s])) s++;
		size_t e = len;
		while (e > s && is_reflow_ws(l[e - 1])) e--;
		if (e - s == 3 &&
			(memcmp(l + s, "---", 3) == 0 || memcmp(l + s, "...", 3) == 0)) {
			if (out_end_row) *out_end_row = r;
			return true;
		}
	}
	return false;
}

/** @brief Return true if a trimmed line slice is a Setext H1 underline (three or more '='). */
static bool is_setext_underline(const char *s, size_t len)
{
	size_t count = 0;
	for (size_t i = 0; i < len; ++i) {
		if (s[i] == '=') {
			count++;
		} else if (!is_reflow_ws(s[i])) {
			return false;
		}
	}
	return count >= 3;
}

/** @brief Return true if rest begins with a Markdown footnote definition (`[^label]:`). */
static bool parse_footnote_def_prefix(const char *rest, size_t rest_len, size_t *out_prefix_len)
{
	if (rest_len < 4 || rest[0] != '[' || rest[1] != '^') return false;
	size_t cb = 2;
	while (cb < rest_len && rest[cb] != ']' && rest[cb] != '\r') cb++;
	if (cb <= 2 || cb + 1 >= rest_len || rest[cb] != ']' || rest[cb + 1] != ':') return false;

	size_t def_end = cb + 2;
	while (def_end < rest_len && (rest[def_end] == ' ' || rest[def_end] == '\t')) def_end++;
	if (out_prefix_len) *out_prefix_len = def_end;
	return true;
}

/** @brief Return true if rest is a Markdown link reference definition (`[ref]: url`). */
static bool is_link_ref_def(const char *rest, size_t rest_len)
{
	if (rest_len < 4 || rest[0] != '[' || rest[1] == '^') return false;
	size_t cb = 1;
	while (cb < rest_len && rest[cb] != ']' && rest[cb] != '[' && rest[cb] != '\r') cb++;
	return (cb > 1 && cb + 1 < rest_len && rest[cb] == ']' && rest[cb + 1] == ':');
}

/** @brief Safely append bytes into a fixed-size prefix buffer. */
static void prefix_append(char *dst, size_t cap, size_t *io_len, const char *src, size_t n)
{
	if (!dst || !io_len || cap == 0 || *io_len + 1 >= cap) return;
	size_t avail = cap - 1 - *io_len;
	size_t copy = n < avail ? n : avail;
	if (copy > 0) {
		memcpy(dst + *io_len, src, copy);
		*io_len += copy;
	}
	dst[*io_len] = '\0';
}

/** @brief Safely append count spaces into a fixed-size prefix buffer. */
static void prefix_append_spaces(char *dst, size_t cap, size_t *io_len, size_t count)
{
	if (!dst || !io_len || cap == 0 || *io_len + 1 >= cap) return;
	size_t avail = cap - 1 - *io_len;
	size_t n = count < avail ? count : avail;
	if (n > 0) {
		memset(dst + *io_len, ' ', n);
		*io_len += n;
	}
	dst[*io_len] = '\0';
}

/** @brief Return true if two classified lines share the same blockquote nesting context. */
static bool same_bq_context(const ReflowLineInfo *a, const ReflowLineInfo *b)
{
	if (a->bq_depth != b->bq_depth) return false;
	if (a->bq_depth == 0) return true;
	return (a->bq_lead_len == b->bq_lead_len &&
			memcmp(a->bq_prefix, b->bq_prefix, a->bq_lead_len) == 0);
}

/**
 * @brief Classify a Markdown line for reflow and extract its blockquote, first-line,
 *        and continuation prefixes.
 */
static void classify_reflow_line(const char *line, size_t len, bool in_code_block,
								 bool in_front_matter, ReflowLineInfo *info)
{
	memset(info, 0, sizeof(*info));
	info->kind = RFL_NON_REFLOWABLE;
	if (in_code_block || in_front_matter || !line || len == 0) return;

	/* Ignore trailing CR characters when classifying structure */
	size_t eff_len = len;
	while (eff_len > 0 && line[eff_len - 1] == '\r') eff_len--;
	if (eff_len == 0) return;

	size_t lead = 0;
	while (lead < eff_len && is_reflow_ws(line[lead])) lead++;
	if (lead >= eff_len) return; /* Whitespace-only line */

	/* Peel optional Markdown blockquote prefix (each '>' consumes at most one following space) */
	size_t bq_end = 0;
	size_t bq_depth = 0;
	if (line[lead] == '>') {
		size_t p = lead;
		while (p < eff_len) {
			size_t sp = p;
			while (sp < eff_len && line[sp] == ' ') sp++;
			if (sp < eff_len && line[sp] == '>') {
				bq_depth++;
				p = sp + 1;
				if (p < eff_len && line[p] == ' ') p++;
			} else {
				break;
			}
		}
		bq_end = p;
		info->bq_depth = bq_depth;
		info->bq_lead_len = lead;
		info->bq_end = bq_end;

		size_t bplen = 0;
		prefix_append(info->bq_prefix, sizeof(info->bq_prefix), &bplen, line, bq_end);
		if (bplen > 0 && info->bq_prefix[bplen - 1] != ' ') {
			prefix_append_spaces(info->bq_prefix, sizeof(info->bq_prefix), &bplen, 1);
		}
	}

	const char *inner = line + bq_end;
	size_t inner_len = eff_len - bq_end;

	size_t inner_indent = 0;
	while (inner_indent < inner_len && is_reflow_ws(inner[inner_indent])) inner_indent++;
	if (inner_indent >= inner_len) return; /* Empty or empty blockquote line */

	const char *rest = inner + inner_indent;
	size_t rest_len = inner_len - inner_indent;

	/* ATX headings (# through ######) */
	if (rest[0] == '#') {
		size_t h = 0;
		while (h < rest_len && rest[h] == '#') h++;
		if (h >= 1 && h <= 6 && (h == rest_len || is_reflow_ws(rest[h]))) {
			return;
		}
	}

	/* Fenced code delimiters (``` or ~~~) */
	if (rest_len >= 3 &&
		((rest[0] == '`' && rest[1] == '`' && rest[2] == '`') ||
		 (rest[0] == '~' && rest[1] == '~' && rest[2] == '~'))) {
		return;
	}

	/* Horizontal rules (---, ***, ___) and Setext underlines (===) */
	if (md_is_hrule(inner, inner_len) || is_setext_underline(rest, rest_len)) {
		return;
	}

	size_t bq_pref_len = strlen(info->bq_prefix);

	/* Markdown pipe table row */
	if (rest[0] == '|') {
		info->kind = RFL_TABLE_ROW;
		info->content_start = bq_end + inner_indent;
		size_t fl = 0, cl = 0;
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, info->bq_prefix, bq_pref_len);
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, inner, inner_indent);
		prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, info->first_prefix, fl);
		return;
	}

	/* Footnote definition ([^label]: ...) */
	size_t fn_pref_len = 0;
	if (parse_footnote_def_prefix(rest, rest_len, &fn_pref_len)) {
		info->kind = RFL_FOOTNOTE_DEF;
		info->content_start = bq_end + inner_indent + fn_pref_len;

		size_t fl = 0;
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, info->bq_prefix, bq_pref_len);
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, inner, inner_indent);
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, rest, fn_pref_len);
		if (fl > 0 && info->first_prefix[fl - 1] != ' ' && info->first_prefix[fl - 1] != '\t') {
			prefix_append_spaces(info->first_prefix, sizeof(info->first_prefix), &fl, 1);
		}

		size_t cl = 0;
		prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, info->bq_prefix, bq_pref_len);
		prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, inner, inner_indent);
		prefix_append_spaces(info->cont_prefix, sizeof(info->cont_prefix), &cl, 4);
		return;
	}

	/* Link reference definitions ([ref]: url) must not merge with paragraphs */
	if (is_link_ref_def(rest, rest_len)) {
		return;
	}

	/* Colon indentation / definition (: ..., :: ..., : : ...) */
	size_t colon_pref_len = 0;
	if (md_detect_colon_indent(inner, inner_len, &colon_pref_len, NULL, NULL, 0)) {
		info->kind = RFL_COLON_INDENT;
		info->content_start = bq_end + colon_pref_len;

		size_t fl = 0;
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, info->bq_prefix, bq_pref_len);
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, inner, colon_pref_len);
		bool added_space = false;
		if (fl > 0 && info->first_prefix[fl - 1] != ' ' && info->first_prefix[fl - 1] != '\t') {
			prefix_append_spaces(info->first_prefix, sizeof(info->first_prefix), &fl, 1);
			added_space = true;
		}

		int marker_vcol = utf8_visual_width(inner + inner_indent, colon_pref_len - inner_indent);
		if (marker_vcol < 0) marker_vcol = 0;
		if (added_space) marker_vcol += 1;

		size_t cl = 0;
		prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, info->bq_prefix, bq_pref_len);
		prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, inner, inner_indent);
		prefix_append_spaces(info->cont_prefix, sizeof(info->cont_prefix), &cl, (size_t)marker_vcol);
		return;
	}

	/* Unordered, ordered, or task list item */
	size_t list_pref_len = 0;
	if (md_detect_list(inner, inner_len, &list_pref_len, NULL, 0, NULL, NULL)) {
		info->kind = RFL_LIST_ITEM;
		info->content_start = bq_end + list_pref_len;

		size_t fl = 0;
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, info->bq_prefix, bq_pref_len);
		prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, inner, list_pref_len);
		bool added_space = false;
		if (fl > 0 && info->first_prefix[fl - 1] != ' ' && info->first_prefix[fl - 1] != '\t') {
			prefix_append_spaces(info->first_prefix, sizeof(info->first_prefix), &fl, 1);
			added_space = true;
		}

		int marker_vcol = utf8_visual_width(inner + inner_indent, list_pref_len - inner_indent);
		if (marker_vcol < 0) marker_vcol = 0;
		if (added_space) marker_vcol += 1;

		size_t cl = 0;
		prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, info->bq_prefix, bq_pref_len);
		prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, inner, inner_indent);
		prefix_append_spaces(info->cont_prefix, sizeof(info->cont_prefix), &cl, (size_t)marker_vcol);
		return;
	}

	/* Regular or blockquote paragraph line */
	info->kind = RFL_PARAGRAPH;
	info->content_start = bq_end + inner_indent;
	size_t fl = 0, cl = 0;
	prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, info->bq_prefix, bq_pref_len);
	prefix_append(info->first_prefix, sizeof(info->first_prefix), &fl, inner, inner_indent);
	prefix_append(info->cont_prefix, sizeof(info->cont_prefix), &cl, info->first_prefix, fl);
}

/** @brief Replace buffer rows [start_row..end_row] with out_lines if anything changed. */
static void apply_reflow_lines(Editor *ed, size_t start_row, size_t end_row,
							   char **out_lines, size_t out_count,
							   uint64_t *io_group, bool *out_changed)
{
	size_t old_count = end_row - start_row + 1;
	bool identical = (out_count == old_count);
	if (identical) {
		for (size_t i = 0; i < out_count; ++i) {
			const char *existing = buffer_line(&ed->buffer, start_row + i);
			size_t elen = buffer_line_len(&ed->buffer, start_row + i);
			size_t nlen = strlen(out_lines[i]);
			if (elen != nlen || (elen > 0 && memcmp(existing, out_lines[i], elen) != 0)) {
				identical = false;
				break;
			}
		}
	}

	if (identical) {
		if (out_changed) *out_changed = false;
		return;
	}

	if (*io_group == 0) {
		*io_group = editor_begin_undo_group(ed);
	}
	uint64_t group = *io_group;

	for (size_t r = end_row; r > start_row; --r) {
		size_t rlen = buffer_line_len(&ed->buffer, r);
		if (rlen > 0) buffer_delete_range(&ed->buffer, r, 0, rlen, group);
		buffer_join_lines(&ed->buffer, r - 1, group);
	}

	buffer_replace_line(&ed->buffer, start_row, out_lines[0], strlen(out_lines[0]), group);
	for (size_t i = 1; i < out_count; ++i) {
		size_t prev_row = start_row + i - 1;
		buffer_split_line(&ed->buffer, prev_row, buffer_line_len(&ed->buffer, prev_row), group);
		buffer_insert_string(&ed->buffer, start_row + i, 0, out_lines[i], strlen(out_lines[i]), group);
	}

	if (out_changed) *out_changed = true;
}

/** @brief Check whether a pipe at s[pos] is preceded by an odd number of backslashes. */
static bool is_escaped_char(const char *s, size_t pos)
{
	size_t bs = 0;
	while (pos > 0 && s[pos - 1] == '\\') {
		bs++;
		pos--;
	}
	return (bs % 2) == 1;
}

/** @brief Check whether a trimmed table cell is a valid Markdown alignment separator (`---`, `:---:`, etc.). */
static bool is_table_sep_cell(const char *cell, bool *out_left_colon, bool *out_right_colon)
{
	size_t len = strlen(cell);
	if (len == 0) return false;
	size_t i = 0;
	bool lc = false, rc = false;
	if (cell[i] == ':') { lc = true; i++; }
	size_t end = len;
	if (end > i && cell[end - 1] == ':') { rc = true; end--; }
	if (end <= i) return false;
	for (size_t k = i; k < end; ++k) {
		if (cell[k] != '-') return false;
	}
	if (out_left_colon) *out_left_colon = lc;
	if (out_right_colon) *out_right_colon = rc;
	return true;
}

/** @brief Parse a single Markdown pipe table row into trimmed, CR-free cell strings. */
static bool parse_table_cells(const char *line, size_t len, size_t content_start,
							  char ***out_cells, size_t *out_count)
{
	*out_cells = NULL;
	*out_count = 0;
	if (content_start >= len) return false;

	size_t s = content_start;
	size_t e = len;
	while (e > s && is_reflow_ws(line[e - 1])) e--;
	if (s < e && line[s] == '|') s++;
	if (e > s && line[e - 1] == '|' && !is_escaped_char(line, e - 1)) e--;

	size_t cap = 8, count = 0;
	char **cells = (char **)malloc(cap * sizeof(char *));
	if (!cells) return false;

	size_t pos = s;
	while (pos <= e) {
		size_t cstart = pos;
		while (pos < e && !(line[pos] == '|' && !is_escaped_char(line, pos))) pos++;
		size_t cend = pos;

		while (cstart < cend && is_reflow_ws(line[cstart])) cstart++;
		while (cend > cstart && is_reflow_ws(line[cend - 1])) cend--;

		/* Copy cell while removing any embedded '\r' */
		size_t raw_clen = cend - cstart;
		char *cell = (char *)malloc(raw_clen + 1);
		if (!cell) {
			for (size_t i = 0; i < count; ++i) free(cells[i]);
			free(cells);
			return false;
		}
		size_t w = 0;
		for (size_t k = cstart; k < cend; ++k) {
			if (line[k] != '\r') cell[w++] = line[k];
		}
		cell[w] = '\0';

		if (count >= cap) {
			cap *= 2;
			char **nc = (char **)realloc(cells, cap * sizeof(char *));
			if (!nc) {
				free(cell);
				for (size_t i = 0; i < count; ++i) free(cells[i]);
				free(cells);
				return false;
			}
			cells = nc;
		}
		cells[count++] = cell;

		if (pos == e) break;
		pos++; /* Skip '|' */
		if (pos == e) {
			/* Trailing empty cell after final '|' */
			char *empty = (char *)calloc(1, 1);
			if (!empty) {
				for (size_t i = 0; i < count; ++i) free(cells[i]);
				free(cells);
				return false;
			}
			if (count >= cap) {
				cap *= 2;
				char **nc = (char **)realloc(cells, cap * sizeof(char *));
				if (!nc) {
					free(empty);
					for (size_t i = 0; i < count; ++i) free(cells[i]);
					free(cells);
					return false;
				}
				cells = nc;
			}
			cells[count++] = empty;
			break;
		}
	}

	*out_cells = cells;
	*out_count = count;
	return count > 0;
}

/** @brief Reflow (realign columns and separators of) a Markdown pipe table in [start_row..end_row]. */
static bool reflow_table_range(Editor *ed, size_t start_row, size_t end_row,
							   const char *prefix, uint64_t *io_group,
							   size_t *out_new_lines, size_t *out_cols, bool *out_changed)
{
	size_t nrows = end_row - start_row + 1;
	char ***grid = (char ***)calloc(nrows, sizeof(char **));
	size_t *row_cols = (size_t *)calloc(nrows, sizeof(size_t));
	bool *is_sep = (bool *)calloc(nrows, sizeof(bool));
	if (!grid || !row_cols || !is_sep) {
		free(grid);
		free(row_cols);
		free(is_sep);
		return false;
	}

	size_t max_cols = 0;
	bool parse_ok = true;
	for (size_t i = 0; i < nrows; ++i) {
		const char *l = buffer_line(&ed->buffer, start_row + i);
		size_t llen = buffer_line_len(&ed->buffer, start_row + i);
		ReflowLineInfo li;
		classify_reflow_line(l, llen, false, false, &li);
		if (!parse_table_cells(l, llen, li.content_start, &grid[i], &row_cols[i])) {
			parse_ok = false;
			break;
		}
		if (row_cols[i] > max_cols) max_cols = row_cols[i];

		bool sep = (row_cols[i] > 0);
		for (size_t c = 0; c < row_cols[i]; ++c) {
			if (!is_table_sep_cell(grid[i][c], NULL, NULL)) {
				sep = false;
				break;
			}
		}
		is_sep[i] = sep;
	}

	if (!parse_ok || max_cols == 0) {
		for (size_t i = 0; i < nrows; ++i) {
			for (size_t c = 0; c < row_cols[i]; ++c) free(grid[i][c]);
			free(grid[i]);
		}
		free(grid);
		free(row_cols);
		free(is_sep);
		return false;
	}

	size_t *col_w = (size_t *)calloc(max_cols, sizeof(size_t));
	bool *col_lc = (bool *)calloc(max_cols, sizeof(bool));
	bool *col_rc = (bool *)calloc(max_cols, sizeof(bool));
	char **out_lines = (char **)calloc(nrows, sizeof(char *));
	if (!col_w || !col_lc || !col_rc || !out_lines) {
		free(col_w); free(col_lc); free(col_rc); free(out_lines);
		for (size_t i = 0; i < nrows; ++i) {
			for (size_t c = 0; c < row_cols[i]; ++c) free(grid[i][c]);
			free(grid[i]);
		}
		free(grid); free(row_cols); free(is_sep);
		return false;
	}

	for (size_t c = 0; c < max_cols; ++c) col_w[c] = 3;

	bool found_sep = false;
	for (size_t i = 0; i < nrows; ++i) {
		if (is_sep[i]) {
			if (!found_sep) {
				found_sep = true;
				for (size_t c = 0; c < row_cols[i]; ++c) {
					is_table_sep_cell(grid[i][c], &col_lc[c], &col_rc[c]);
				}
			}
		} else {
			for (size_t c = 0; c < row_cols[i]; ++c) {
				int vw = utf8_visual_width_tabs(grid[i][c], strlen(grid[i][c]), ed->tab_size);
				if (vw > 0 && (size_t)vw > col_w[c]) col_w[c] = (size_t)vw;
			}
		}
	}

	size_t prefix_len = strlen(prefix);
	bool build_ok = true;
	for (size_t i = 0; i < nrows; ++i) {
		/* Compute exact byte capacity needed for this formatted row */
		size_t need = prefix_len + 2; /* prefix + "|" + NUL */
		for (size_t c = 0; c < max_cols; ++c) {
			size_t clen = (c < row_cols[i]) ? strlen(grid[i][c]) : 0;
			need += 1 + (clen > col_w[c] ? clen : col_w[c]) + col_w[c] + 2;
		}
		char *row_buf = (char *)malloc(need);
		if (!row_buf) { build_ok = false; break; }

		size_t p = 0;
		if (prefix_len > 0) {
			memcpy(row_buf, prefix, prefix_len);
			p += prefix_len;
		}
		row_buf[p++] = '|';

		for (size_t c = 0; c < max_cols; ++c) {
			row_buf[p++] = ' ';
			if (is_sep[i]) {
				bool lc = col_lc[c];
				bool rc = col_rc[c];
				size_t dashes = col_w[c] - (lc ? 1 : 0) - (rc ? 1 : 0);
				if (lc) row_buf[p++] = ':';
				if (dashes > 0) {
					memset(row_buf + p, '-', dashes);
					p += dashes;
				}
				if (rc) row_buf[p++] = ':';
			} else {
				const char *cell = (c < row_cols[i]) ? grid[i][c] : "";
				size_t clen = strlen(cell);
				int cvw = utf8_visual_width_tabs(cell, clen, ed->tab_size);
				size_t vw = cvw > 0 ? (size_t)cvw : 0;
				size_t pad = (col_w[c] > vw) ? (col_w[c] - vw) : 0;
				size_t lpad = 0, rpad = pad;
				if (col_lc[c] && col_rc[c]) {
					lpad = pad / 2;
					rpad = pad - lpad;
				} else if (col_rc[c]) {
					lpad = pad;
					rpad = 0;
				}
				if (lpad > 0) { memset(row_buf + p, ' ', lpad); p += lpad; }
				if (clen > 0) { memcpy(row_buf + p, cell, clen); p += clen; }
				if (rpad > 0) { memset(row_buf + p, ' ', rpad); p += rpad; }
			}
			row_buf[p++] = ' ';
			row_buf[p++] = '|';
		}
		row_buf[p] = '\0';
		out_lines[i] = row_buf;
	}

	if (build_ok) {
		apply_reflow_lines(ed, start_row, end_row, out_lines, nrows, io_group, out_changed);
		if (out_new_lines) *out_new_lines = nrows;
		if (out_cols) *out_cols = max_cols;
	}

	for (size_t i = 0; i < nrows; ++i) {
		free(out_lines[i]);
		for (size_t c = 0; c < row_cols[i]; ++c) free(grid[i][c]);
		free(grid[i]);
	}
	free(out_lines);
	free(col_w);
	free(col_lc);
	free(col_rc);
	free(grid);
	free(row_cols);
	free(is_sep);
	return build_ok;
}

/** @brief Reflow or soft-unflow a text block (paragraph, blockquote, list item, or footnote) in [start_row..end_row]. */
static bool reflow_text_range(Editor *ed, size_t start_row, size_t end_row,
							  const char *first_prefix, const char *cont_prefix,
							  bool do_hard_wrap, int limit, uint64_t *io_group,
							  size_t *out_new_lines, bool *out_changed)
{
	size_t raw_cap = 256;
	size_t raw_len = 0;
	char *joined = (char *)malloc(raw_cap);
	if (!joined) return false;
	joined[0] = '\0';

	for (size_t r = start_row; r <= end_row; ++r) {
		const char *l = buffer_line(&ed->buffer, r);
		size_t llen = buffer_line_len(&ed->buffer, r);
		ReflowLineInfo li;
		classify_reflow_line(l, llen, false, false, &li);
		size_t pos = li.content_start;

		while (pos < llen) {
			while (pos < llen && is_reflow_ws(l[pos])) pos++;
			if (pos >= llen) break;
			size_t wstart = pos;
			while (pos < llen && !is_reflow_ws(l[pos])) pos++;
			size_t wlen = pos - wstart;
			size_t need = raw_len + (raw_len > 0 ? 1 : 0) + wlen + 1;
			if (need > raw_cap) {
				while (raw_cap < need) raw_cap *= 2;
				char *nj = (char *)realloc(joined, raw_cap);
				if (!nj) { free(joined); return false; }
				joined = nj;
			}
			if (raw_len > 0) joined[raw_len++] = ' ';
			memcpy(joined + raw_len, l + wstart, wlen);
			raw_len += wlen;
			joined[raw_len] = '\0';
		}
	}

	if (raw_len == 0) {
		free(joined);
		return false;
	}

	size_t first_pref_len = strlen(first_prefix);
	size_t cont_pref_len = strlen(cont_prefix);

	/* Soft reflow (unflow): join into a single continuous line, stripping unnecessary line breaks and CR */
	if (!do_hard_wrap) {
		size_t unflow_len = first_pref_len + raw_len;
		char *unflow_line = (char *)malloc(unflow_len + 1);
		if (!unflow_line) {
			free(joined);
			return false;
		}
		if (first_pref_len > 0) memcpy(unflow_line, first_prefix, first_pref_len);
		memcpy(unflow_line + first_pref_len, joined, raw_len);
		unflow_line[unflow_len] = '\0';
		free(joined);

		char *single[1] = { unflow_line };
		apply_reflow_lines(ed, start_row, end_row, single, 1, io_group, out_changed);
		free(unflow_line);
		if (out_new_lines) *out_new_lines = 1;
		return true;
	}

	/* Hard wrap to configured column limit, using first_prefix on line 0 and cont_prefix on lines 1+ */
	int first_pref_vcol = utf8_visual_width_tabs(first_prefix, first_pref_len, ed->tab_size);
	int cont_pref_vcol = utf8_visual_width_tabs(cont_prefix, cont_pref_len, ed->tab_size);

	size_t out_cap = 16, out_count = 0;
	char **out_lines = (char **)malloc(out_cap * sizeof(char *));
	if (!out_lines) { free(joined); return false; }

	size_t idx = 0;
	while (idx < raw_len) {
		const char *cur_pref = (out_count == 0) ? first_prefix : cont_prefix;
		size_t cur_pref_len = (out_count == 0) ? first_pref_len : cont_pref_len;
		int cur_w = (out_count == 0) ? first_pref_vcol : cont_pref_vcol;

		size_t line_cap = (size_t)limit * 4 + cur_pref_len + 64;
		char *buf_line = (char *)malloc(line_cap);
		if (!buf_line) break;

		if (cur_pref_len > 0) memcpy(buf_line, cur_pref, cur_pref_len);
		size_t blen = cur_pref_len;
		buf_line[blen] = '\0';
		bool first_word = true;

		while (idx < raw_len) {
			while (idx < raw_len && joined[idx] == ' ') idx++;
			if (idx >= raw_len) break;
			size_t wstart = idx;
			while (idx < raw_len && joined[idx] != ' ') idx++;
			size_t wlen = idx - wstart;
			int ww = utf8_visual_width(joined + wstart, wlen);
			int add_w = (first_word ? 0 : 1) + ww;

			if (!first_word && cur_w + add_w > limit) {
				idx = wstart; /* Put word on next line */
				break;
			}
			size_t need = blen + (first_word ? 0 : 1) + wlen + 1;
			if (need > line_cap) {
				line_cap = need * 2;
				char *nb = (char *)realloc(buf_line, line_cap);
				if (!nb) break;
				buf_line = nb;
			}
			if (!first_word) buf_line[blen++] = ' ';
			memcpy(buf_line + blen, joined + wstart, wlen);
			blen += wlen;
			buf_line[blen] = '\0';
			cur_w += add_w;
			first_word = false;
		}

		if (out_count >= out_cap) {
			out_cap *= 2;
			char **nl = (char **)realloc(out_lines, out_cap * sizeof(char *));
			if (!nl) { free(buf_line); break; }
			out_lines = nl;
		}
		out_lines[out_count++] = buf_line;
	}

	free(joined);
	if (out_count == 0) {
		free(out_lines);
		return false;
	}

	apply_reflow_lines(ed, start_row, end_row, out_lines, out_count, io_group, out_changed);
	for (size_t i = 0; i < out_count; ++i) free(out_lines[i]);
	free(out_lines);
	if (out_new_lines) *out_new_lines = out_count;
	return true;
}

static const char *editor_get_buf_line(const void *ctx, size_t row, size_t *out_len)
{
	const Buffer *b = (const Buffer *)ctx;
	if (out_len) *out_len = buffer_line_len(b, row);
	return buffer_line(b, row);
}

static bool is_reflow_def_term_row(const Buffer *buf, size_t row,
								   bool has_fm, size_t fm_end_row)
{
	if (!buf || (has_fm && row <= fm_end_row)) return false;
	MdFenceState st;
	memset(&st, 0, sizeof(st));
	return md_is_def_term_at(editor_get_buf_line, buf, row, buffer_line_count(buf), &st);
}

/**
 * @brief Locate the enclosing reflowable block around target_row, clamped to [min_row..max_row].
 */
static bool find_reflow_block(const Buffer *buf, size_t target_row,
							  size_t min_row, size_t max_row,
							  bool in_code_at_target, bool has_fm, size_t fm_end_row,
							  size_t *out_start, size_t *out_end, ReflowLineInfo *out_head)
{
	bool in_fm = (has_fm && target_row <= fm_end_row);
	ReflowLineInfo cur;
	classify_reflow_line(buffer_line(buf, target_row), buffer_line_len(buf, target_row),
						 in_code_at_target, in_fm, &cur);
	if (cur.kind == RFL_NON_REFLOWABLE) return false;

	size_t start_row = target_row;
	size_t end_row = target_row;
	ReflowLineInfo head = cur;

	if (cur.kind == RFL_TABLE_ROW) {
		while (start_row > min_row) {
			ReflowLineInfo prev;
			classify_reflow_line(buffer_line(buf, start_row - 1),
								 buffer_line_len(buf, start_row - 1),
								 false, has_fm && (start_row - 1 <= fm_end_row), &prev);
			if (prev.kind != RFL_TABLE_ROW ||
				!same_bq_context(&cur, &prev) ||
				strcmp(prev.first_prefix, cur.first_prefix) != 0) {
				break;
			}
			start_row--;
		}
		while (end_row < max_row) {
			ReflowLineInfo next;
			classify_reflow_line(buffer_line(buf, end_row + 1),
								 buffer_line_len(buf, end_row + 1),
								 false, has_fm && (end_row + 1 <= fm_end_row), &next);
			if (next.kind != RFL_TABLE_ROW ||
				!same_bq_context(&cur, &next) ||
				strcmp(next.first_prefix, cur.first_prefix) != 0) {
				break;
			}
			end_row++;
		}
	} else if (cur.kind == RFL_LIST_ITEM || cur.kind == RFL_COLON_INDENT || cur.kind == RFL_FOOTNOTE_DEF) {
		/* List item / colon indent / footnote def absorbs same-blockquote continuation lines (stopping at def terms) */
		while (end_row < max_row) {
			if (is_reflow_def_term_row(buf, end_row + 1, has_fm, fm_end_row)) break;
			ReflowLineInfo next;
			classify_reflow_line(buffer_line(buf, end_row + 1),
								 buffer_line_len(buf, end_row + 1),
								 false, has_fm && (end_row + 1 <= fm_end_row), &next);
			if (next.kind != RFL_PARAGRAPH || !same_bq_context(&cur, &next)) {
				break;
			}
			end_row++;
		}
	} else if (is_reflow_def_term_row(buf, target_row, has_fm, fm_end_row)) {
		/* Definition-list term line stays a distinct single-line <dt> entry */
		start_row = target_row;
		end_row = target_row;
	} else {
		/* RFL_PARAGRAPH: check whether this line is a continuation of a list item, colon indent, or footnote def above */
		bool owned_by_item = false;
		size_t probe = target_row;
		while (probe > min_row) {
			if (is_reflow_def_term_row(buf, probe - 1, has_fm, fm_end_row)) break;
			ReflowLineInfo prev;
			classify_reflow_line(buffer_line(buf, probe - 1),
								 buffer_line_len(buf, probe - 1),
								 false, has_fm && (probe - 1 <= fm_end_row), &prev);
			if (!same_bq_context(&cur, &prev)) break;
			if (prev.kind == RFL_LIST_ITEM || prev.kind == RFL_COLON_INDENT || prev.kind == RFL_FOOTNOTE_DEF) {
				start_row = probe - 1;
				head = prev;
				owned_by_item = true;
				break;
			}
			if (prev.kind != RFL_PARAGRAPH) break;
			probe--;
		}

		if (owned_by_item) {
			while (end_row < max_row) {
				if (is_reflow_def_term_row(buf, end_row + 1, has_fm, fm_end_row)) break;
				ReflowLineInfo next;
				classify_reflow_line(buffer_line(buf, end_row + 1),
									 buffer_line_len(buf, end_row + 1),
									 false, has_fm && (end_row + 1 <= fm_end_row), &next);
				if (next.kind != RFL_PARAGRAPH || !same_bq_context(&head, &next)) {
					break;
				}
				end_row++;
			}
		} else {
			/* Standalone paragraph (or blockquote paragraph): match exact prefix, stopping at def terms */
			while (start_row > min_row) {
				if (is_reflow_def_term_row(buf, start_row - 1, has_fm, fm_end_row)) break;
				ReflowLineInfo prev;
				classify_reflow_line(buffer_line(buf, start_row - 1),
									 buffer_line_len(buf, start_row - 1),
									 false, has_fm && (start_row - 1 <= fm_end_row), &prev);
				if (prev.kind != RFL_PARAGRAPH ||
					strcmp(prev.first_prefix, cur.first_prefix) != 0) {
					break;
				}
				start_row--;
			}
			while (end_row < max_row) {
				if (is_reflow_def_term_row(buf, end_row + 1, has_fm, fm_end_row)) break;
				ReflowLineInfo next;
				classify_reflow_line(buffer_line(buf, end_row + 1),
									 buffer_line_len(buf, end_row + 1),
									 false, has_fm && (end_row + 1 <= fm_end_row), &next);
				if (next.kind != RFL_PARAGRAPH ||
					strcmp(next.first_prefix, cur.first_prefix) != 0) {
					break;
				}
				end_row++;
			}
		}
	}

	*out_start = start_row;
	*out_end = end_row;
	*out_head = head;
	return true;
}

/** @brief Return human-readable block kind label for status messages. */
static const char *reflow_kind_label(ReflowLineKind kind)
{
	switch (kind) {
	case RFL_LIST_ITEM:    return "list item";
	case RFL_COLON_INDENT: return "indented block";
	case RFL_FOOTNOTE_DEF: return "footnote";
	case RFL_TABLE_ROW:    return "table";
	case RFL_PARAGRAPH:
	case RFL_NON_REFLOWABLE:
	default:               return "paragraph";
	}
}

/** @brief Reflow the Markdown block or active selection around cursor_row. */
bool editor_reflow_paragraph(Editor *ed)
{
	if (!ed) return false;
	editor_touch_key(ed);

	size_t total = buffer_line_count(&ed->buffer);
	if (total == 0 || ed->cursor_row >= total) return false;

	bool do_hard_wrap = (ed->wrap_mode == WRAP_MODE_HARD && ed->wrap_col > 0);
	int limit = ed->wrap_col;

	size_t fm_end_row = 0;
	bool has_fm = find_front_matter_end(&ed->buffer, &fm_end_row);

	/* If an active selection spans rows, reflow every reflowable block within the selection */
	size_t sel_s_row = 0, sel_s_col = 0, sel_e_row = 0, sel_e_col = 0;
	if (editor_get_selection(ed, &sel_s_row, &sel_s_col, &sel_e_row, &sel_e_col)) {
		(void)sel_s_col;
		if (sel_e_col == 0 && sel_e_row > sel_s_row) {
			sel_e_row--;
		}
		if (sel_e_row >= total) sel_e_row = total - 1;

		bool in_code = false;
		char lang[32] = {0};
		for (size_t r = 0; r < sel_s_row; ++r) {
			MdParsedLine tmp;
			md_parse_line(buffer_line(&ed->buffer, r), buffer_line_len(&ed->buffer, r),
						  &in_code, lang, sizeof(lang), &tmp);
			md_parsed_line_free(&tmp);
		}

		uint64_t group = 0;
		size_t blocks_done = 0;
		bool any_changed = false;
		size_t r = sel_s_row;
		size_t limit_row = sel_e_row;
		size_t last_end_row = sel_s_row;

		while (r <= limit_row && r < buffer_line_count(&ed->buffer)) {
			size_t blk_start = 0, blk_end = 0;
			ReflowLineInfo head;
			if (!find_reflow_block(&ed->buffer, r, r, limit_row, in_code,
								   has_fm, fm_end_row, &blk_start, &blk_end, &head)) {
				MdParsedLine tmp;
				md_parse_line(buffer_line(&ed->buffer, r), buffer_line_len(&ed->buffer, r),
							  &in_code, lang, sizeof(lang), &tmp);
				md_parsed_line_free(&tmp);
				r++;
				continue;
			}

			size_t old_lines = blk_end - blk_start + 1;
			size_t new_lines = old_lines;
			bool changed = false;
			bool ok = false;

			if (head.kind == RFL_TABLE_ROW) {
				size_t cols = 0;
				ok = reflow_table_range(ed, blk_start, blk_end, head.first_prefix,
										&group, &new_lines, &cols, &changed);
			} else {
				ok = reflow_text_range(ed, blk_start, blk_end, head.first_prefix,
									   head.cont_prefix, do_hard_wrap, limit,
									   &group, &new_lines, &changed);
			}

			if (ok) {
				blocks_done++;
				if (changed) any_changed = true;
				if (new_lines >= old_lines) {
					limit_row += (new_lines - old_lines);
				} else {
					size_t diff = old_lines - new_lines;
					limit_row = (limit_row >= diff) ? (limit_row - diff) : 0;
				}
				last_end_row = blk_start + new_lines - 1;
				r = blk_start + new_lines;
			} else {
				r = blk_end + 1;
			}
		}

		if (blocks_done == 0) {
			editor_set_status(ed, "Cannot reflow selected block");
			return false;
		}

		size_t cur_total = buffer_line_count(&ed->buffer);
		if (last_end_row >= cur_total) last_end_row = cur_total - 1;
		ed->cursor_row = last_end_row;
		ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(buffer_line(&ed->buffer, ed->cursor_row), ed->cursor_col, ed->tab_size);
		ed->mark_active = false;
		if (any_changed) ed->rendered_dirty = true;
		editor_set_status(ed, "%s %zu block%s",
						  do_hard_wrap ? "Reflowed" : "Unflowed",
						  blocks_done, blocks_done == 1 ? "" : "s");
		return true;
	}

	/* Single block around cursor_row: determine fenced code-block state up to cursor_row */
	bool in_code = false;
	char lang[32] = {0};
	for (size_t r = 0; r < ed->cursor_row; ++r) {
		MdParsedLine tmp;
		md_parse_line(buffer_line(&ed->buffer, r), buffer_line_len(&ed->buffer, r),
					  &in_code, lang, sizeof(lang), &tmp);
		md_parsed_line_free(&tmp);
	}

	size_t start_row = 0, end_row = 0;
	ReflowLineInfo head;
	if (!find_reflow_block(&ed->buffer, ed->cursor_row, 0, total - 1, in_code,
						   has_fm, fm_end_row, &start_row, &end_row, &head)) {
		editor_set_status(ed, "Cannot reflow this block");
		return false;
	}

	size_t old_count = end_row - start_row + 1;
	size_t new_count = old_count;
	uint64_t group = 0;
	bool changed = false;

	if (head.kind == RFL_TABLE_ROW) {
		size_t cols = 0;
		if (!reflow_table_range(ed, start_row, end_row, head.first_prefix,
								&group, &new_count, &cols, &changed)) {
			editor_set_status(ed, "Cannot reflow this table");
			return false;
		}
		ed->cursor_row = start_row + new_count - 1;
		ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(buffer_line(&ed->buffer, ed->cursor_row), ed->cursor_col, ed->tab_size);
		ed->mark_active = false;
		if (changed) ed->rendered_dirty = true;
		editor_set_status(ed, "Reflowed table (%zu row%s, %zu col%s)",
						  new_count, new_count == 1 ? "" : "s",
						  cols, cols == 1 ? "" : "s");
		return true;
	}

	if (!reflow_text_range(ed, start_row, end_row, head.first_prefix, head.cont_prefix,
						   do_hard_wrap, limit, &group, &new_count, &changed)) {
		return false;
	}

	ed->cursor_row = start_row + new_count - 1;
	ed->cursor_col = buffer_line_len(&ed->buffer, ed->cursor_row);
	ed->target_visual_col = utf8_byte_to_col_tabs(buffer_line(&ed->buffer, ed->cursor_row), ed->cursor_col, ed->tab_size);
	ed->mark_active = false;
	if (changed) ed->rendered_dirty = true;

	const char *label = reflow_kind_label(head.kind);
	if (!do_hard_wrap) {
		editor_set_status(ed, "Unflowed %s (%zu -> 1 line)", label, old_count);
	} else {
		editor_set_status(ed, "Reflowed %s (%zu -> %zu line%s)",
						  label, old_count, new_count, new_count == 1 ? "" : "s");
	}
	return true;
}

/** @brief Undo the most recent atomic editing group and update cursor/scroll state. */
void editor_undo(Editor *ed)
{
	if (!ed) return;
	editor_break_undo_group(ed);
	if (buffer_undo(&ed->buffer, &ed->cursor_row, &ed->cursor_col)) {
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
		editor_set_status(ed, "Undo performed");
	} else {
		editor_set_status(ed, "Already at oldest change");
	}
}

/** @brief Redo the most recently undone atomic editing group and update cursor/scroll state. */
void editor_redo(Editor *ed)
{
	if (!ed) return;
	editor_break_undo_group(ed);
	if (buffer_redo(&ed->buffer, &ed->cursor_row, &ed->cursor_col)) {
		const char *l = buffer_line(&ed->buffer, ed->cursor_row);
		ed->target_visual_col = utf8_byte_to_col_tabs(l, ed->cursor_col, ed->tab_size);
		ed->rendered_dirty = true;
		editor_set_status(ed, "Redo performed");
	} else {
		editor_set_status(ed, "Already at newest change");
	}
}

/** @brief Return true if the current editor buffer has unsaved changes. */
bool editor_has_unsaved_changes(const Editor *ed)
{
	return (ed && ed->buffer.is_dirty);
}

/** @brief Save the current buffer to opt_path (or existing file_path when NULL). */
bool editor_save(Editor *ed, const char *opt_path)
{
	if (!ed) return false;
	const char *save_target = opt_path ? opt_path : ed->buffer.file_path;
	if (ed->make_backup && save_target && save_target[0] && !ed->backup_made) {
		backup_create_tilde(save_target);
		ed->backup_made = true;
	}
	if (buffer_save(&ed->buffer, opt_path)) {
		if (ed->buffer.file_path) {
			backup_remove_autosave(ed->buffer.file_path);
		}
		ed->last_autosave_time = 0;
		editor_set_status(ed, "Saved %zu lines to %s", buffer_line_count(&ed->buffer), ed->buffer.file_path);
		return true;
	} else {
		editor_set_status(ed, "Error saving file!");
		return false;
	}
}

/** @brief Recover an Emacs-style autosave (#file#) into the buffer for file_path. */
bool editor_recover_autosave(Editor *ed, const char *file_path)
{
	if (!ed || !file_path || !file_path[0]) return false;
	char as_path[PATH_MAX];
	if (!backup_has_autosave(file_path, as_path, sizeof(as_path)))
		return false;

	if (!buffer_load(&ed->buffer, as_path))
		return false;

	editor_break_undo_group(ed);

	free(ed->buffer.file_path);
	ed->buffer.file_path = strdup(file_path);
	buffer_refresh_disk_stat(&ed->buffer);
	ed->buffer.is_dirty = true;
	ed->buffer.saved_depth_valid = false;
	ed->cursor_row = 0;
	ed->cursor_col = 0;
	ed->target_visual_col = 0;
	ed->target_soft_col = 0;
	ed->scroll_row = 0;
	ed->scroll_subline = 0;
	ed->scroll_col = 0;
	ed->mark_active = false;
	ed->search_active = false;
	ed->rendered_dirty = true;
	ed->backup_made = false;
	ed->last_autosave_time = editor_get_time_ms();
	editor_set_status(ed, "Recovered autosave for %s", file_path);
	return true;
}

/** @brief Persist current editor preferences to user configuration file. */
bool editor_save_config(const Editor *ed)
{
	if (!ed) return false;
	MdeConfig cfg;
	config_init_defaults(&cfg);
	config_load(&cfg);
	cfg.wrap_mode = ed->wrap_mode;
	cfg.wrap_col = ed->wrap_col;
	cfg.tab_size = ed->tab_size;
	cfg.make_backup = ed->make_backup;
	cfg.view_mode = (int)ed->view_mode;
	cfg.show_keybindings = ed->show_keybindings;
	cfg.hint_bar_mode = ed->hint_bar_mode;
	cfg.theme_id = ed->theme_id;
	return config_save(&cfg);
}

/** @brief Load path from disk into the editor buffer and reset cursor, mark, and scroll state. */
bool editor_open(Editor *ed, const char *path)
{
	if (!ed || !path) return false;
	if (buffer_load(&ed->buffer, path)) {
		editor_break_undo_group(ed);
		ed->cursor_row = 0;
		ed->cursor_col = 0;
		ed->target_visual_col = 0;
		ed->scroll_row = 0;
		ed->scroll_col = 0;
		ed->mark_active = false;
		ed->search_active = false;
		ed->rendered_dirty = true;
		ed->backup_made = false;
		editor_touch_key(ed);
		editor_set_status(ed, "Opened %s", path);
		return true;
	} else {
		editor_set_status(ed, "Cannot open %s", path);
		return false;
	}
}

/** @brief Reload the open file from disk while preserving cursor and viewport position. */
bool editor_reload(Editor *ed, bool silent)
{
	if (!ed || !ed->buffer.file_path || !ed->buffer.file_path[0]) return false;

	char *path_copy = strdup(ed->buffer.file_path);
	if (!path_copy) return false;

	size_t old_row = ed->cursor_row;
	size_t old_col = ed->cursor_col;
	size_t old_count = buffer_line_count(&ed->buffer);
	const char *old_line_ptr = buffer_line(&ed->buffer, old_row);
	int old_vcol = utf8_byte_to_col_tabs(old_line_ptr, old_col, ed->tab_size);

	char *old_line = strdup(old_line_ptr);
	char *old_prev = (old_row > 0) ? strdup(buffer_line(&ed->buffer, old_row - 1)) : NULL;
	char *old_next = (old_row + 1 < old_count) ? strdup(buffer_line(&ed->buffer, old_row + 1)) : NULL;

	size_t old_scroll_row = ed->scroll_row;
	int old_scroll_subline = ed->scroll_subline;
	size_t old_scroll_col = ed->scroll_col;
	size_t old_preview_scroll = ed->preview_scroll_row;

	if (!buffer_load(&ed->buffer, path_copy)) {
		if (!silent) {
			editor_set_status(ed, "Cannot reload %s", path_copy);
		}
		free(old_line);
		free(old_prev);
		free(old_next);
		free(path_copy);
		return false;
	}

	backup_remove_autosave(path_copy);
	ed->last_autosave_time = 0;
	editor_break_undo_group(ed);

	size_t new_count = buffer_line_count(&ed->buffer);
	size_t new_row = (old_row < new_count) ? old_row : (new_count > 0 ? new_count - 1 : 0);
	bool exact_line_match = false;

	if (old_line && new_count > 0) {
		if (old_row < new_count && strcmp(buffer_line(&ed->buffer, old_row), old_line) == 0) {
			new_row = old_row;
			exact_line_match = true;
		} else {
			/* Check if surrounding lines stayed at old_row (meaning old_row was edited in place) */
			bool edited_in_place = false;
			if (old_row < new_count && (old_prev || old_next)) {
				bool prev_ok = (!old_prev) ||
					(old_row > 0 && strcmp(buffer_line(&ed->buffer, old_row - 1), old_prev) == 0);
				bool next_ok = (!old_next) ||
					(old_row + 1 < new_count && strcmp(buffer_line(&ed->buffer, old_row + 1), old_next) == 0);
				if (prev_ok && next_ok) {
					edited_in_place = true;
				}
			}

			bool has_content = false;
			for (const char *p = old_line; *p; ++p) {
				if (*p != ' ' && *p != '\t') {
					has_content = true;
					break;
				}
			}

			if (!edited_in_place && has_content) {
				size_t best_row = new_row;
				int best_score = -1;
				size_t best_dist = SIZE_MAX;

				for (size_t r = 0; r < new_count; ++r) {
					if (strcmp(buffer_line(&ed->buffer, r), old_line) != 0) continue;
					int score = 0;
					if (old_prev && r > 0 &&
					    strcmp(buffer_line(&ed->buffer, r - 1), old_prev) == 0) {
						score++;
					}
					if (old_next && r + 1 < new_count &&
					    strcmp(buffer_line(&ed->buffer, r + 1), old_next) == 0) {
						score++;
					}
					size_t dist = (r >= old_row) ? (r - old_row) : (old_row - r);
					if (score > best_score || (score == best_score && dist < best_dist)) {
						best_score = score;
						best_dist = dist;
						best_row = r;
					}
				}

				if (best_score >= 0) {
					new_row = best_row;
					exact_line_match = true;
				}
			}
		}
	}

	ed->cursor_row = new_row;
	const char *new_line = buffer_line(&ed->buffer, new_row);
	size_t new_line_len = buffer_line_len(&ed->buffer, new_row);
	if (exact_line_match && old_col <= new_line_len) {
		ed->cursor_col = old_col;
	} else {
		ed->cursor_col = utf8_col_to_byte_tabs(new_line, old_vcol, ed->tab_size);
		if (ed->cursor_col > new_line_len) {
			ed->cursor_col = new_line_len;
		}
	}
	editor_sync_target_col(ed);

	if (new_row >= old_row) {
		size_t delta = new_row - old_row;
		ed->scroll_row = old_scroll_row + delta;
	} else {
		size_t delta = old_row - new_row;
		ed->scroll_row = (old_scroll_row > delta) ? (old_scroll_row - delta) : 0;
	}
	if (new_count > 0 && ed->scroll_row >= new_count) {
		ed->scroll_row = new_count - 1;
	}
	ed->scroll_subline = exact_line_match ? old_scroll_subline : 0;
	ed->scroll_col = old_scroll_col;
	ed->preview_scroll_row = old_preview_scroll;
	ed->mark_active = false;
	ed->search_active = false;
	ed->rendered_dirty = true;
	ed->backup_made = false;

	editor_refresh_rendered(ed);
	if (ed->view_mode == VIEW_PREVIEW && ed->rendered_doc.count > 0) {
		size_t vr = (ed->view_rows > 0) ? (size_t)ed->view_rows : 24;
		size_t max_p = (ed->rendered_doc.count > vr) ? (ed->rendered_doc.count - vr) : 0;
		if (ed->preview_scroll_row > max_p) {
			ed->preview_scroll_row = max_p;
		}
	}
	editor_update_scroll(ed, ed->view_rows > 0 ? ed->view_rows : 24);

	if (!silent) {
		const char *slash = strrchr(path_copy, '/');
		const char *base = (slash && slash[1]) ? (slash + 1) : path_copy;
		editor_set_status(ed, "Reloaded %s from disk", base);
	}

	free(old_line);
	free(old_prev);
	free(old_next);
	free(path_copy);
	return true;
}

/** @brief Return the current monotonic clock time in milliseconds. */
uint64_t editor_get_time_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)(ts.tv_nsec / 1000000);
}

/** @brief Update ed->last_key_time to the current monotonic timestamp. */
void editor_touch_key(Editor *ed)
{
	if (!ed) return;
	uint64_t now = editor_get_time_ms();
	ed->last_key_time = now;
	if (ed->buffer.file_path && ed->buffer.is_dirty) {
		if (ed->last_autosave_time == 0 ||
		    (now >= ed->last_autosave_time &&
		     now - ed->last_autosave_time >= MDE_AUTOSAVE_INTERVAL_MS)) {
			backup_create_autosave(ed->buffer.file_path, &ed->buffer);
			ed->last_autosave_time = now;
		}
	}
}

/** @brief Return true when the cursor should be shown (always true for steady cursor). */
bool editor_cursor_is_visible(const Editor *ed)
{
	(void)ed;
	return true; /* Steady, non-flashing cursor */
}

/** @brief Clamp and synchronize editor vertical/horizontal scroll and preview scroll offsets. */
void editor_update_scroll(Editor *ed, int view_rows)
{
	if (!ed || view_rows <= 0) return;
	ed->view_rows = view_rows;

	size_t total_lines = buffer_line_count(&ed->buffer);
	size_t normal_max = editor_calc_normal_max_scroll(ed, view_rows);
	size_t max_scroll = normal_max;

	if (ed->view_mode == VIEW_SPLIT && ed->rendered_doc.count > (size_t)view_rows) {
		size_t max_p_scroll = ed->rendered_doc.count - (size_t)view_rows;
		size_t rend_at_normal_max = rendered_doc_find_line(&ed->rendered_doc, normal_max);
		if (max_p_scroll > rend_at_normal_max) {
			max_scroll = normal_max + (max_p_scroll - rend_at_normal_max);
		}
	}

	int editor_w = editor_get_content_width(ed);
	const char *line = buffer_line(&ed->buffer, ed->cursor_row);
	int cursor_vcol = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);

	if (ed->wrap_mode == WRAP_MODE_SOFT && ed->view_mode != VIEW_PREVIEW) {
		ed->scroll_col = 0;
		if (total_lines == 0) {
			ed->scroll_row = 0;
			ed->scroll_subline = 0;
		} else if (ed->view_mode == VIEW_SPLIT && ed->cursor_row + 1 >= total_lines &&
			   ed->scroll_row > normal_max) {
			if (ed->scroll_row > max_scroll) {
				ed->scroll_row = max_scroll;
			}
			ed->scroll_subline = 0;
		} else {
			if (ed->scroll_row >= total_lines) {
				ed->scroll_row = total_lines - 1;
				ed->scroll_subline = 0;
			}
			int sr_vrows = editor_line_visual_rows(ed, ed->scroll_row, editor_w);
			if (ed->scroll_subline < 0) ed->scroll_subline = 0;
			if (ed->scroll_subline >= sr_vrows) ed->scroll_subline = sr_vrows - 1;

			/* Pull viewport up when terminal grows taller so content fills the viewport */
			if (ed->view_mode != VIEW_SPLIT || ed->rendered_doc.count <= (size_t)view_rows) {
				int vis = sr_vrows - ed->scroll_subline;
				for (size_t r = ed->scroll_row + 1; r < total_lines && vis < view_rows; ++r) {
					vis += editor_line_visual_rows(ed, r, editor_w);
				}
				while (vis < view_rows && (ed->scroll_row > 0 || ed->scroll_subline > 0)) {
					if (ed->scroll_subline > 0) {
						ed->scroll_subline--;
						vis++;
					} else {
						ed->scroll_row--;
						int rv = editor_line_visual_rows(ed, ed->scroll_row, editor_w);
						if (vis + rv <= view_rows) {
							ed->scroll_subline = 0;
							vis += rv;
						} else {
							ed->scroll_subline = rv - (view_rows - vis);
							vis = view_rows;
						}
					}
				}
			}

			int cur_subline = 0;
			editor_soft_wrap_locate(ed, ed->cursor_row, ed->cursor_col, editor_w, &cur_subline, NULL);

			if (ed->cursor_row < ed->scroll_row ||
				(ed->cursor_row == ed->scroll_row && cur_subline < ed->scroll_subline)) {
				ed->scroll_row = ed->cursor_row;
				ed->scroll_subline = cur_subline;
			}

			size_t min_row = ed->cursor_row;
			int min_sub = cur_subline;
			int rem = view_rows - 1;
			if (min_sub >= rem) {
				min_sub -= rem;
			} else {
				rem -= min_sub;
				min_sub = 0;
				while (rem > 0 && min_row > 0) {
					min_row--;
					int rv = editor_line_visual_rows(ed, min_row, editor_w);
					if (rem <= rv) {
						min_sub = rv - rem;
						rem = 0;
					} else {
						rem -= rv;
					}
				}
			}

			if (ed->scroll_row < min_row ||
				(ed->scroll_row == min_row && ed->scroll_subline < min_sub)) {
				ed->scroll_row = min_row;
				ed->scroll_subline = min_sub;
			}
		}
	} else {
		ed->scroll_subline = 0;
		/* Clamp scroll_row when terminal grows taller so content fills the viewport */
		if (total_lines <= (size_t)view_rows && ed->view_mode != VIEW_SPLIT) {
			ed->scroll_row = 0;
		} else if (ed->scroll_row > max_scroll) {
			ed->scroll_row = max_scroll;
		}

		if (ed->cursor_row < ed->scroll_row) {
			if (ed->view_mode != VIEW_SPLIT || ed->cursor_row + 1 < total_lines) {
				ed->scroll_row = ed->cursor_row;
			}
		}
		if (ed->cursor_row >= ed->scroll_row + (size_t)view_rows) {
			ed->scroll_row = ed->cursor_row - (size_t)view_rows + 1;
		}

		if (ed->wrap_mode == WRAP_MODE_SOFT) {
			ed->scroll_col = 0;
		} else {
			/* If terminal widened enough for cursor to fit without horizontal scroll, reset scroll_col */
			if (cursor_vcol < editor_w && ed->scroll_col > 0) {
				ed->scroll_col = 0;
			}
			if (cursor_vcol < (int)ed->scroll_col) {
				ed->scroll_col = cursor_vcol > 0 ? (size_t)cursor_vcol : 0;
			}
			if (cursor_vcol >= (int)ed->scroll_col + editor_w) {
				ed->scroll_col = (size_t)(cursor_vcol - editor_w + 1);
			}
		}
	}

	/* Synchronize preview scroll with editor cursor row / viewport */
	if (ed->view_mode == VIEW_PREVIEW && ed->rendered_doc.count > 0) {
		if (ed->rendered_doc.count <= (size_t)view_rows) {
			ed->preview_scroll_row = 0;
		} else {
			size_t max_p_scroll = ed->rendered_doc.count - (size_t)view_rows;
			if (ed->preview_scroll_row > max_p_scroll) {
				ed->preview_scroll_row = max_p_scroll;
			}
			size_t rend_idx = rendered_doc_find_line(&ed->rendered_doc, ed->cursor_row);
			size_t rend_end = (ed->cursor_row + 1 >= total_lines)
							  ? (ed->rendered_doc.count - 1)
							  : rendered_doc_find_line_end(&ed->rendered_doc, ed->cursor_row);
			bool at_eof_overscroll = (ed->cursor_row + 1 >= total_lines &&
									  ed->preview_scroll_row > rend_idx);

			if (!at_eof_overscroll && rend_idx < ed->preview_scroll_row) {
				ed->preview_scroll_row = rend_idx;
			}
			if (rend_end >= ed->preview_scroll_row + (size_t)view_rows) {
				size_t target = rend_end - (size_t)view_rows + 1;
				if (target > rend_idx) target = rend_idx;
				if (target > ed->preview_scroll_row) {
					ed->preview_scroll_row = target;
				}
			}
			if (ed->preview_scroll_row > max_p_scroll) {
				ed->preview_scroll_row = max_p_scroll;
			}
		}
	} else if (ed->view_mode == VIEW_SPLIT && ed->rendered_doc.count > 0) {
		if (ed->rendered_doc.count <= (size_t)view_rows) {
			ed->preview_scroll_row = 0;
		} else {
			size_t max_p_scroll = ed->rendered_doc.count - (size_t)view_rows;
			size_t base_row = ed->scroll_row > normal_max ? normal_max : ed->scroll_row;
			size_t rend_idx = rendered_doc_find_line(&ed->rendered_doc, base_row);

			if (ed->scroll_row > normal_max) {
				size_t overscroll = ed->scroll_row - normal_max;
				rend_idx += overscroll;
			}

			if (rend_idx > max_p_scroll) {
				rend_idx = max_p_scroll;
			}
			ed->preview_scroll_row = rend_idx;

			size_t cur_rend = rendered_doc_find_line(&ed->rendered_doc, ed->cursor_row);
			size_t cur_rend_end = (ed->cursor_row + 1 >= total_lines)
								  ? (ed->rendered_doc.count - 1)
								  : rendered_doc_find_line_end(&ed->rendered_doc, ed->cursor_row);
			bool at_eof_overscroll = (ed->cursor_row + 1 >= total_lines &&
									  ed->scroll_row > normal_max);

			if (!at_eof_overscroll && cur_rend < ed->preview_scroll_row) {
				ed->preview_scroll_row = cur_rend;
			}
			if (cur_rend_end >= ed->preview_scroll_row + (size_t)view_rows) {
				size_t target = cur_rend_end - (size_t)view_rows + 1;
				if (target > cur_rend && !at_eof_overscroll) target = cur_rend;
				if (target > ed->preview_scroll_row) {
					ed->preview_scroll_row = target;
				}
			}
			if (ed->preview_scroll_row > max_p_scroll) {
				ed->preview_scroll_row = max_p_scroll;
			}
		}
	}

	if (total_lines > 1000) {
		size_t check_row = (ed->view_mode == VIEW_PREVIEW) ? ed->cursor_row : ed->scroll_row;
		if ((ed->rendered_view_start > 0 && check_row < ed->rendered_view_start + 25) ||
			(ed->rendered_view_end < total_lines && check_row + 25 >= ed->rendered_view_end)) {
			ed->rendered_dirty = true;
		}
	}
}

/** @brief Escape a string for safe inclusion inside YAML double quotes. */
static void yaml_escape_quoted(const char *src, char *dst, size_t cap)
{
	if (!dst || cap == 0) return;
	size_t o = 0;
	if (src) {
		for (size_t i = 0; src[i] && o + 2 < cap; ++i) {
			unsigned char c = (unsigned char)src[i];
			if (c == '\\' || c == '"') {
				dst[o++] = '\\';
				dst[o++] = (char)c;
			} else if (c == '\n') {
				dst[o++] = '\\';
				dst[o++] = 'n';
			} else if (c == '\r') {
				dst[o++] = '\\';
				dst[o++] = 'r';
			} else if (c == '\t') {
				dst[o++] = '\\';
				dst[o++] = 't';
			} else {
				dst[o++] = (char)c;
			}
		}
	}
	dst[o] = '\0';
}

/**
 * @brief Update or insert YAML front-matter metadata at the top of the document.
 */
bool editor_update_front_matter(Editor *ed, const EpubMetadata *meta)
{
	if (!ed || !meta) return false;

	size_t body_start = 0;
	EpubMetadata old_meta;
	memset(&old_meta, 0, sizeof(old_meta));
	bool has_fm = epub_parse_front_matter(&ed->buffer, &old_meta, &body_start);

	/* Build the new YAML front-matter lines */
	char *lines[16];
	size_t nlines = 0;

	lines[nlines++] = strdup("---");
	if (meta->title[0]) {
		char esc[512], buf[544];
		yaml_escape_quoted(meta->title, esc, sizeof(esc));
		snprintf(buf, sizeof(buf), "title: \"%s\"", esc);
		lines[nlines++] = strdup(buf);
	}
	if (meta->author[0]) {
		char esc[512], buf[544];
		yaml_escape_quoted(meta->author, esc, sizeof(esc));
		snprintf(buf, sizeof(buf), "author: \"%s\"", esc);
		lines[nlines++] = strdup(buf);
	}
	if (meta->language[0]) {
		char buf[128];
		snprintf(buf, sizeof(buf), "language: %s", meta->language);
		lines[nlines++] = strdup(buf);
	}
	if (meta->date[0]) {
		char buf[128];
		snprintf(buf, sizeof(buf), "date: %s", meta->date);
		lines[nlines++] = strdup(buf);
	}
	if (meta->publisher[0]) {
		char esc[512], buf[544];
		yaml_escape_quoted(meta->publisher, esc, sizeof(esc));
		snprintf(buf, sizeof(buf), "publisher: \"%s\"", esc);
		lines[nlines++] = strdup(buf);
	}
	if (meta->identifier[0]) {
		char buf[256];
		snprintf(buf, sizeof(buf), "identifier: %s", meta->identifier);
		lines[nlines++] = strdup(buf);
	}
	if (meta->rights[0]) {
		char esc[512], buf[544];
		yaml_escape_quoted(meta->rights, esc, sizeof(esc));
		snprintf(buf, sizeof(buf), "rights: \"%s\"", esc);
		lines[nlines++] = strdup(buf);
	}
	if (meta->description[0]) {
		char esc[1024], buf[1056];
		yaml_escape_quoted(meta->description, esc, sizeof(esc));
		snprintf(buf, sizeof(buf), "description: \"%s\"", esc);
		lines[nlines++] = strdup(buf);
	}
	if (meta->cover_path[0]) {
		char esc[PATH_MAX], buf[PATH_MAX + 32];
		yaml_escape_quoted(meta->cover_path, esc, sizeof(esc));
		snprintf(buf, sizeof(buf), "cover: \"%s\"", esc);
		lines[nlines++] = strdup(buf);
	}
	if (meta->css_path[0]) {
		char esc[PATH_MAX], buf[PATH_MAX + 32];
		yaml_escape_quoted(meta->css_path, esc, sizeof(esc));
		snprintf(buf, sizeof(buf), "css: \"%s\"", esc);
		lines[nlines++] = strdup(buf);
	}
	lines[nlines++] = strdup("---");

	for (size_t i = 0; i < nlines; ++i) {
		if (!lines[i]) {
			for (size_t j = 0; j < nlines; ++j) free(lines[j]);
			return false;
		}
	}

	uint64_t group = editor_begin_undo_group(ed);

	if (has_fm && body_start > 0) {
		size_t end_row = body_start - 1;
		for (size_t r = end_row; r > 0; --r) {
			size_t rlen = buffer_line_len(&ed->buffer, r);
			if (rlen > 0) buffer_delete_range(&ed->buffer, r, 0, rlen, group);
			buffer_join_lines(&ed->buffer, r - 1, group);
		}
		buffer_replace_line(&ed->buffer, 0, lines[0], strlen(lines[0]), group);
		for (size_t i = 1; i < nlines; ++i) {
			size_t prev_row = i - 1;
			buffer_split_line(&ed->buffer, prev_row, buffer_line_len(&ed->buffer, prev_row), group);
			buffer_insert_string(&ed->buffer, i, 0, lines[i], strlen(lines[i]), group);
		}
	} else {
		/* Document has no existing front matter */
		size_t orig_lines = buffer_line_count(&ed->buffer);
		if (orig_lines == 1 && buffer_line_len(&ed->buffer, 0) == 0) {
			buffer_replace_line(&ed->buffer, 0, lines[0], strlen(lines[0]), group);
			for (size_t i = 1; i < nlines; ++i) {
				buffer_split_line(&ed->buffer, i - 1, buffer_line_len(&ed->buffer, i - 1), group);
				buffer_insert_string(&ed->buffer, i, 0, lines[i], strlen(lines[i]), group);
			}
		} else {
			buffer_split_line(&ed->buffer, 0, 0, group);
			buffer_replace_line(&ed->buffer, 0, lines[0], strlen(lines[0]), group);
			for (size_t i = 1; i < nlines; ++i) {
				buffer_split_line(&ed->buffer, i - 1, buffer_line_len(&ed->buffer, i - 1), group);
				buffer_insert_string(&ed->buffer, i, 0, lines[i], strlen(lines[i]), group);
			}
		}
	}

	for (size_t i = 0; i < nlines; ++i) free(lines[i]);

	ed->buffer.is_dirty = true;
	ed->rendered_dirty = true;
	return true;
}
