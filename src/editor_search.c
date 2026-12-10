/**
 * @file editor_search.c
 * @brief Substring search and replace implementation for the editor.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "editor.h"
#include "utf8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <regex.h>

/** @brief Portable case-insensitive substring search (C11 equivalent of strcasestr). */
static const char *strcasestr_custom(const char *haystack, const char *needle)
{
	if (!haystack || !needle) return NULL;
	if (!*needle) return haystack;
	for (; *haystack; ++haystack) {
		if (tolower((unsigned char)*haystack) == tolower((unsigned char)*needle)) {
			const char *h = haystack;
			const char *n = needle;
			while (*h && *n && tolower((unsigned char)*h) == tolower((unsigned char)*n)) {
				h++;
				n++;
			}
			if (!*n) return haystack;
		}
	}
	return NULL;
}

/** @brief Search for the first match in line starting at byte offset start_off. */
static bool find_in_line(const char *line, size_t start_off,
			 const char *query, size_t qlen,
			 bool case_sensitive, const regex_t *compiled_re,
			 size_t *out_col, size_t *out_len)
{
	if (compiled_re) {
		size_t line_len = strlen(line);
		size_t off = start_off;
		while (off <= line_len) {
			regmatch_t pm;
			int eflags = (off > 0) ? REG_NOTBOL : 0;
			if (regexec(compiled_re, line + off, 1, &pm, eflags) != 0 || pm.rm_so < 0) {
				return false;
			}
			size_t mcol = off + (size_t)pm.rm_so;
			size_t mlen = (size_t)(pm.rm_eo - pm.rm_so);
			if (mlen > 0) {
				*out_col = mcol;
				*out_len = mlen;
				return true;
			}
			if (mcol >= line_len) return false;
			off = utf8_next_char(line, mcol, line_len);
		}
		return false;
	}

	const char *found = case_sensitive
		? strstr(line + start_off, query)
		: strcasestr_custom(line + start_off, query);
	if (found) {
		*out_col = (size_t)(found - line);
		*out_len = qlen;
		return true;
	}
	return false;
}

/** @brief Search forward or backward (respecting case-sensitive/regex settings, wrap-around). */
bool editor_search_find_next(Editor *ed, const char *query, bool forward)
{
	if (!ed || !query || !*query) return false;

	strncpy(ed->search_query, query, sizeof(ed->search_query) - 1);
	ed->search_query[sizeof(ed->search_query) - 1] = '\0';
	ed->search_active = true;
	size_t qlen = strlen(query);
	size_t total_lines = buffer_line_count(&ed->buffer);
	if (total_lines == 0) return false;

	regex_t re;
	const regex_t *re_ptr = NULL;
	if (ed->search_regex) {
		int cflags = REG_EXTENDED | (ed->search_case_sensitive ? 0 : REG_ICASE);
		if (regcomp(&re, query, cflags) != 0) {
			ed->search_active = false;
			editor_set_status(ed, "Invalid regex: '%s'", query);
			return false;
		}
		re_ptr = &re;
	}

	if (forward) {
		size_t start_row = ed->cursor_row;
		size_t start_col = ed->cursor_col;

		for (size_t step = 0; step <= total_lines; ++step) {
			size_t r = (start_row + step) % total_lines;
			const char *line = buffer_line(&ed->buffer, r);
			size_t line_len = strlen(line);
			size_t search_off = 0;
			if (step == 0) {
				if (start_col < line_len) {
					size_t next_off = utf8_next_char(line, start_col, line_len);
					if (next_off < line_len) {
						search_off = next_off;
					} else {
						continue;
					}
				} else {
					continue;
				}
			}
			size_t mcol = 0, mlen = 0;
			if (find_in_line(line, search_off, query, qlen,
					 ed->search_case_sensitive, re_ptr, &mcol, &mlen) &&
			    (step < total_lines || mcol <= start_col)) {
				ed->cursor_row = r;
				ed->cursor_col = mcol;
				ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
				ed->search_match_row = r;
				ed->search_match_col = mcol;
				ed->search_match_len = mlen;
				if (re_ptr) regfree(&re);
				editor_set_status(ed, "Search: match at line %zu col %zu", r + 1, ed->cursor_col + 1);
				return true;
			}
		}
	} else {
		size_t start_row = ed->cursor_row;
		size_t start_col = ed->cursor_col;
		size_t r = start_row;
		for (size_t step = 0; step <= total_lines; ++step) {
			const char *line = buffer_line(&ed->buffer, r);
			size_t line_len = strlen(line);
			if (step == 0 && start_col == 0) {
				r = (r == 0) ? total_lines - 1 : r - 1;
				continue;
			}
			size_t limit = (step == 0) ? start_col : line_len;

			bool found_any = false;
			size_t best_col = 0, best_len = 0;
			size_t curr_off = 0;
			while (curr_off < limit) {
				size_t mcol = 0, mlen = 0;
				if (find_in_line(line, curr_off, query, qlen,
						 ed->search_case_sensitive, re_ptr, &mcol, &mlen) &&
				    mcol < limit) {
					found_any = true;
					best_col = mcol;
					best_len = mlen;
					curr_off = utf8_next_char(line, mcol, line_len);
				} else {
					break;
				}
			}
			if (found_any) {
				ed->cursor_row = r;
				ed->cursor_col = best_col;
				ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
				ed->search_match_row = r;
				ed->search_match_col = best_col;
				ed->search_match_len = best_len;
				if (re_ptr) regfree(&re);
				editor_set_status(ed, "Search: match at line %zu col %zu", r + 1, ed->cursor_col + 1);
				return true;
			}
			r = (r == 0) ? total_lines - 1 : r - 1;
		}
	}

	if (re_ptr) regfree(&re);
	ed->search_active = false;
	ed->search_match_len = 0;
	editor_set_status(ed, "Search: '%s' not found", query);
	return false;
}

/** @brief Search forward starting strictly at (from_row, from_col). */
bool editor_search_find_from(Editor *ed, const char *query,
			     size_t from_row, size_t from_col, bool wrap)
{
	if (!ed || !query || !*query) return false;

	strncpy(ed->search_query, query, sizeof(ed->search_query) - 1);
	ed->search_query[sizeof(ed->search_query) - 1] = '\0';
	size_t qlen = strlen(query);
	size_t total_lines = buffer_line_count(&ed->buffer);
	if (total_lines == 0) return false;
	if (from_row >= total_lines) {
		if (!wrap) return false;
		from_row = 0;
		from_col = 0;
	}

	regex_t re;
	const regex_t *re_ptr = NULL;
	if (ed->search_regex) {
		int cflags = REG_EXTENDED | (ed->search_case_sensitive ? 0 : REG_ICASE);
		if (regcomp(&re, query, cflags) != 0) {
			ed->search_active = false;
			editor_set_status(ed, "Invalid regex: '%s'", query);
			return false;
		}
		re_ptr = &re;
	}

	size_t max_steps = wrap ? (total_lines + 1) : (total_lines - from_row);
	for (size_t step = 0; step < max_steps; ++step) {
		size_t r = (from_row + step) % total_lines;
		const char *line = buffer_line(&ed->buffer, r);
		size_t line_len = strlen(line);
		size_t search_off = 0;
		if (step == 0) {
			if (from_col <= line_len) {
				search_off = from_col;
			} else {
				continue;
			}
		}
		size_t mcol = 0, mlen = 0;
		if (find_in_line(line, search_off, query, qlen,
				 ed->search_case_sensitive, re_ptr, &mcol, &mlen) &&
		    (!wrap || step < total_lines || mcol < from_col)) {
			ed->search_active = true;
			ed->cursor_row = r;
			ed->cursor_col = mcol;
			ed->target_visual_col = utf8_byte_to_col_tabs(line, ed->cursor_col, ed->tab_size);
			ed->search_match_row = r;
			ed->search_match_col = mcol;
			ed->search_match_len = mlen;
			if (re_ptr) regfree(&re);
			return true;
		}
	}

	if (re_ptr) regfree(&re);
	ed->search_active = false;
	return false;
}

/** @brief Replace the currently highlighted search match with replacement text. */
bool editor_replace_current_match(Editor *ed, const char *replacement, uint64_t group)
{
	if (!ed || !replacement || !ed->search_active || ed->search_match_len == 0) return false;
	if (ed->search_match_row >= buffer_line_count(&ed->buffer)) return false;

	size_t row = ed->search_match_row;
	size_t col = ed->search_match_col;
	size_t mlen = ed->search_match_len;
	size_t line_len = buffer_line_len(&ed->buffer, row);
	if (col + mlen > line_len) return false;

	if (group == 0) {
		group = editor_begin_undo_group(ed);
	} else {
		editor_break_undo_group(ed);
	}

	size_t rlen = strlen(replacement);
	buffer_delete_range(&ed->buffer, row, col, mlen, group);
	if (rlen > 0) {
		buffer_insert_string(&ed->buffer, row, col, replacement, rlen, group);
	}

	ed->cursor_row = row;
	ed->cursor_col = col + rlen;
	editor_sync_target_col(ed);
	ed->search_active = false;
	ed->search_match_len = 0;
	ed->mark_active = false;
	ed->rendered_dirty = true;
	return true;
}

/** @brief Replace all case-insensitive occurrences of query with replacement as one undo group. */
size_t editor_replace_all(Editor *ed, const char *query, const char *replacement)
{
	if (!ed || !query || !*query || !replacement) return 0;
	editor_touch_key(ed);

	uint64_t group = editor_begin_undo_group(ed);
	size_t count = 0;
	size_t row = 0;
	size_t col = 0;
	size_t rlen = strlen(replacement);

	while (editor_search_find_from(ed, query, row, col, false)) {
		size_t mrow = ed->search_match_row;
		size_t mcol = ed->search_match_col;
		if (!editor_replace_current_match(ed, replacement, group)) break;
		count++;
		row = mrow;
		col = mcol + rlen;
	}

	ed->search_active = false;
	if (count > 0) {
		editor_set_status(ed, "Replaced %zu occurrence%s", count, count == 1 ? "" : "s");
	} else {
		editor_set_status(ed, "Search: '%s' not found", query);
	}
	return count;
}
