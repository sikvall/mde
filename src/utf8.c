/**
 * @file utf8.c
 * @brief Implementation of UTF-8 decoding, width calculations, and boundary conversions.
 */

#define _XOPEN_SOURCE 700
#define _POSIX_C_SOURCE 200809L
#include "utf8.h"
#include <wchar.h>
#include <wctype.h>
#include <string.h>
#include <stdlib.h>

/**
 * @brief Determine the byte length of a UTF-8 sequence from its leading byte.
 */
size_t utf8_char_len(unsigned char c)
{
	if ((c & 0x80) == 0) return 1;       /* 0xxxxxxx: 1-byte ASCII */
	if ((c & 0xE0) == 0xC0) return 2;   /* 110xxxxx: 2-byte sequence */
	if ((c & 0xF0) == 0xE0) return 3;   /* 1110xxxx: 3-byte sequence */
	if ((c & 0xF8) == 0xF0) return 4;   /* 11110xxx: 4-byte sequence */
	return 1; /* Fallback for invalid or continuation byte */
}

static int clamp_tab_size(int tab_size)
{
	return (tab_size >= 1 && tab_size <= 8) ? tab_size : 4;
}

/**
 * @brief Compute display width of [byte_start, byte_end) starting at visual column start_col with tab_size.
 */
int utf8_visual_width_range_tabs(const char *str, size_t byte_start, size_t byte_end,
								 int start_col, int tab_size)
{
	if (!str || byte_start >= byte_end) return 0;

	int eff_tab = clamp_tab_size(tab_size);
	int col = start_col >= 0 ? start_col : 0;
	int base_col = col;
	size_t i = byte_start;
	mbstate_t state;
	memset(&state, 0, sizeof(state));

	while (i < byte_end) {
		wchar_t wc = 0;
		size_t len = mbrtowc(&wc, str + i, byte_end - i, &state);
		if (len == (size_t)-1 || len == (size_t)-2) {
			/* Unparseable byte: treat as 1 column cell */
			col += 1;
			i += 1;
			memset(&state, 0, sizeof(state));
		} else if (len == 0) {
			/* Embedded NUL character */
			i += 1;
		} else {
			if (wc == L'\t') {
				col += eff_tab - (col % eff_tab);
			} else {
				int w = wcwidth(wc);
				col += (w >= 0 ? w : 1);
			}
			i += len;
		}
	}
	return col - base_col;
}

/**
 * @brief Compute the terminal display width of a byte slice [byte_start, byte_end).
 */
int utf8_visual_width_range(const char *str, size_t byte_start, size_t byte_end)
{
	if (!str || byte_start >= byte_end) return 0;
	int start_col = (byte_start > 0) ? utf8_visual_width_range_tabs(str, 0, byte_start, 0, 4) : 0;
	return utf8_visual_width_range_tabs(str, byte_start, byte_end, start_col, 4);
}

/**
 * @brief Compute display width using configurable tab_size (aligned to col 0).
 */
int utf8_visual_width_tabs(const char *str, size_t byte_len, int tab_size)
{
	return utf8_visual_width_range_tabs(str, 0, byte_len, 0, tab_size);
}

/**
 * @brief Compute the terminal display width of a UTF-8 string of byte_len bytes.
 */
int utf8_visual_width(const char *str, size_t byte_len)
{
	return utf8_visual_width_range_tabs(str, 0, byte_len, 0, 4);
}

/**
 * @brief Convert a byte offset within str to its 0-indexed visual screen column with tab_size.
 */
int utf8_byte_to_col_tabs(const char *str, size_t byte_offset, int tab_size)
{
	return utf8_visual_width_range_tabs(str, 0, byte_offset, 0, tab_size);
}

/**
 * @brief Convert a byte offset within str to its 0-indexed visual screen column.
 */
int utf8_byte_to_col(const char *str, size_t byte_offset)
{
	return utf8_byte_to_col_tabs(str, byte_offset, 4);
}

/**
 * @brief Convert a 0-indexed visual screen column to the closest UTF-8 byte offset with tab_size.
 */
size_t utf8_col_to_byte_tabs(const char *str, int target_col, int tab_size)
{
	if (!str || target_col <= 0) return 0;

	int eff_tab = clamp_tab_size(tab_size);
	size_t str_len = strlen(str);
	int current_col = 0;
	size_t i = 0;
	mbstate_t state;
	memset(&state, 0, sizeof(state));

	while (i < str_len) {
		wchar_t wc = 0;
		size_t len = mbrtowc(&wc, str + i, str_len - i, &state);
		if (len == (size_t)-1 || len == (size_t)-2) {
			int char_w = 1;
			if (current_col + char_w > target_col) return i;
			current_col += char_w;
			i += 1;
			memset(&state, 0, sizeof(state));
		} else if (len == 0) {
			i += 1;
		} else {
			int char_w = 1;
			if (wc == L'\t') {
				char_w = eff_tab - (current_col % eff_tab);
			} else {
				int w = wcwidth(wc);
				char_w = (w >= 0 ? w : 1);
			}

			if (current_col + char_w > target_col) {
				/* Target column is inside a wide/tab character; snap to character boundary */
				return i;
			}
			current_col += char_w;
			i += len;
			if (current_col == target_col) return i;
		}
	}
	return str_len;
}

/**
 * @brief Convert a 0-indexed visual screen column to the closest UTF-8 byte offset.
 */
size_t utf8_col_to_byte(const char *str, int target_col)
{
	return utf8_col_to_byte_tabs(str, target_col, 4);
}

/**
 * @brief Step backward from byte_offset to the previous UTF-8 character boundary.
 */
size_t utf8_prev_char(const char *str, size_t byte_offset)
{
	if (!str || byte_offset == 0) return 0;
	size_t i = byte_offset - 1;
	/* Walk back over UTF-8 continuation bytes (10xxxxxx) */
	while (i > 0 && (((unsigned char)str[i]) & 0xC0) == 0x80) {
		i--;
	}
	return i;
}

/**
 * @brief Step forward from byte_offset to the next UTF-8 character boundary.
 */
size_t utf8_next_char(const char *str, size_t byte_offset, size_t max_len)
{
	if (!str || byte_offset >= max_len) return max_len;
	size_t len = utf8_char_len((unsigned char)str[byte_offset]);
	size_t next = byte_offset + len;
	return (next > max_len) ? max_len : next;
}

/**
 * @brief Count the number of Unicode codepoints encoded in str[0..byte_len).
 */
size_t utf8_codepoint_count(const char *str, size_t byte_len)
{
	if (!str) return 0;
	size_t count = 0;
	size_t i = 0;
	while (i < byte_len) {
		i += utf8_char_len((unsigned char)str[i]);
		count++;
	}
	return count;
}

/**
 * @brief Return true if byte_offset lies on a valid UTF-8 codepoint boundary.
 */
bool utf8_is_boundary(const char *str, size_t byte_offset, size_t max_len)
{
	if (!str || byte_offset > max_len) return false;
	if (byte_offset == 0 || byte_offset == max_len) return true;
	return (((unsigned char)str[byte_offset]) & 0xC0) != 0x80;
}
