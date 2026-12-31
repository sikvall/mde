/**
 * @file markdown.c
 * @brief Implementation of Markdown syntax lexing and token span extraction.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "markdown.h"
#include "utf8.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

/** @brief Initialize an empty MdParsedLine structure. */
void md_parsed_line_init(MdParsedLine *pl)
{
	if (!pl) return;
	pl->spans = NULL;
	pl->span_count = 0;
	pl->span_cap = 0;
	pl->is_code_block = false;
	pl->is_hrule = false;
	pl->header_level = 0;
	pl->is_list_item = false;
	pl->is_task = false;
	pl->task_checked = false;
	pl->task_bracket_start = 0;
	pl->list_indent = 0;
	pl->is_footnote_def = false;
	pl->is_link_ref_def = false;
	pl->is_blockquote = false;
	pl->is_indent = false;
	pl->indent_level = 0;
	pl->indent_prefix_len = 0;
	pl->is_table_row = false;
	pl->is_math_block = false;
	pl->code_lang[0] = '\0';
}

/** @brief Release heap memory allocated for spans inside an MdParsedLine. */
void md_parsed_line_free(MdParsedLine *pl)
{
	if (!pl) return;
	free(pl->spans);
	pl->spans = NULL;
	pl->span_count = 0;
	pl->span_cap = 0;
}

/** @brief Append a token span covering [start, end) to a parsed line. */
bool md_parsed_line_add_span(MdParsedLine *pl, size_t start, size_t end, MdTokenType type)
{
	if (!pl || start >= end) return false;

	if (pl->span_count >= pl->span_cap) {
		size_t new_cap = pl->span_cap == 0 ? 16 : pl->span_cap * 2;
		MdSpan *new_spans = (MdSpan *)realloc(pl->spans, new_cap * sizeof(MdSpan));
		if (!new_spans) return false;
		pl->spans = new_spans;
		pl->span_cap = new_cap;
	}

	pl->spans[pl->span_count].start = start;
	pl->spans[pl->span_count].end = end;
	pl->spans[pl->span_count].type = type;
	pl->span_count++;
	return true;
}

/** @brief Return true if a line is a Markdown thematic break (---, ***, ___). */
bool md_is_hrule(const char *line, size_t len)
{
	if (!line || len < 3) return false;
	size_t i = 0;
	while (i < len && isspace((unsigned char)line[i])) i++;
	if (i >= len) return false;

	char c = line[i];
	if (c != '-' && c != '*' && c != '_') return false;

	size_t count = 0;
	while (i < len) {
		if (line[i] == c) {
			count++;
		} else if (!isspace((unsigned char)line[i])) {
			return false;
		}
		i++;
	}
	return count >= 3;
}

/** @brief Detect an unordered, ordered, or task list prefix at the start of a line. */
bool md_detect_list(const char *line, size_t len,
					size_t *out_prefix_len,
					char *out_bullet, size_t bullet_cap,
					bool *out_is_task, bool *out_task_checked)
{
	if (!line || len == 0) return false;

	size_t indent = 0;
	while (indent < len && (line[indent] == ' ' || line[indent] == '\t')) indent++;
	if (indent >= len) return false;

	/* Check unordered bullet: '-', '*', '+' */
	if ((line[indent] == '-' || line[indent] == '*' || line[indent] == '+') &&
		(indent + 1 < len && (line[indent + 1] == ' ' || line[indent + 1] == '\t'))) {

		size_t bullet_end = indent + 1;
		while (bullet_end < len && (line[bullet_end] == ' ' || line[bullet_end] == '\t')) bullet_end++;

		/* Check for task checkbox: [ ] or [x] */
		if (bullet_end + 3 <= len && line[bullet_end] == '[' && line[bullet_end + 2] == ']') {
			char check = line[bullet_end + 1];
			if (check == ' ' || check == 'x' || check == 'X') {
				if (out_is_task) *out_is_task = true;
				if (out_task_checked) *out_task_checked = (check == 'x' || check == 'X');

				size_t task_end = bullet_end + 3;
				if (task_end < len && (line[task_end] == ' ' || line[task_end] == '\t')) task_end++;
				if (out_prefix_len) *out_prefix_len = task_end;
				if (out_bullet && bullet_cap > 0) {
					snprintf(out_bullet, bullet_cap, "%c ", line[indent]);
				}
				return true;
			}
		}

		if (out_is_task) *out_is_task = false;
		if (out_task_checked) *out_task_checked = false;
		if (out_prefix_len) *out_prefix_len = bullet_end;
		if (out_bullet && bullet_cap > 0) {
			snprintf(out_bullet, bullet_cap, "%c ", line[indent]);
		}
		return true;
	}

	/* Check ordered bullet: '1. ', '12. ', '1) ' */
	if (isdigit((unsigned char)line[indent])) {
		size_t num_end = indent;
		while (num_end < len && isdigit((unsigned char)line[num_end])) num_end++;
		if (num_end < len && (line[num_end] == '.' || line[num_end] == ')') &&
			num_end + 1 < len && (line[num_end + 1] == ' ' || line[num_end + 1] == '\t')) {

			size_t prefix_end = num_end + 1;
			while (prefix_end < len && (line[prefix_end] == ' ' || line[prefix_end] == '\t')) prefix_end++;

			if (out_is_task) *out_is_task = false;
			if (out_task_checked) *out_task_checked = false;
			if (out_prefix_len) *out_prefix_len = prefix_end;
			if (out_bullet && bullet_cap > 0) {
				snprintf(out_bullet, bullet_cap, "%.*s ", (int)(num_end - indent + 1), line + indent);
			}
			return true;
		}
	}

	return false;
}

/** @brief Detect leading ':' indentation / definition marker(s) followed by space or tab. */
bool md_detect_colon_indent(const char *line, size_t len,
							size_t *out_prefix_len, size_t *out_level,
							char *out_marker, size_t marker_cap)
{
	if (!line || len == 0) return false;

	size_t indent = 0;
	while (indent < len && (line[indent] == ' ' || line[indent] == '\t')) indent++;
	if (indent >= len || line[indent] != ':') return false;

	size_t pos = indent;
	size_t total_level = 0;
	size_t valid_end = 0;
	size_t last_colon = indent;

	while (pos < len && line[pos] == ':') {
		size_t cstart = pos;
		while (pos < len && line[pos] == ':') pos++;
		size_t seg_colons = pos - cstart;

		/* Require horizontal whitespace after each ':' run to reject :emoji: and :::div */
		if (pos >= len || (line[pos] != ' ' && line[pos] != '\t')) {
			break;
		}
		last_colon = pos - 1;
		while (pos < len && (line[pos] == ' ' || line[pos] == '\t')) pos++;

		total_level += seg_colons;
		valid_end = pos;
	}

	if (total_level == 0) return false;

	if (out_prefix_len) *out_prefix_len = valid_end;
	if (out_level) *out_level = total_level;
	if (out_marker && marker_cap > 0) {
		size_t core_len = (last_colon + 1) - indent;
		if (core_len + 2 <= marker_cap) {
			memcpy(out_marker, line + indent, core_len);
			out_marker[core_len] = ' ';
			out_marker[core_len + 1] = '\0';
		} else if (marker_cap >= 2) {
			size_t copy = marker_cap - 2;
			memcpy(out_marker, line + indent, copy);
			out_marker[copy] = ' ';
			out_marker[copy + 1] = '\0';
		} else {
			out_marker[0] = '\0';
		}
	}
	return true;
}

static bool is_setext_h1_line(const char *s, size_t len)
{
	size_t count = 0;
	for (size_t i = 0; i < len; ++i) {
		if (s[i] == '=') count++;
		else if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r') return false;
	}
	return count >= 3;
}

static bool is_plain_unindented_term_line(const char *line, size_t len, MdFenceState *io_fence)
{
	if (!line) return false;
	while (len > 0 && line[len - 1] == '\r') len--;
	if (len == 0 || line[0] == ' ' || line[0] == '\t') return false;
	if (is_setext_h1_line(line, len)) return false;

	MdParsedLine pl;
	md_parse_line_state(line, len, io_fence, &pl);
	bool ok = (!pl.is_code_block && !pl.is_hrule && pl.header_level == 0 &&
			   !pl.is_blockquote && !pl.is_indent && !pl.is_list_item &&
			   !pl.is_table_row && !pl.is_footnote_def && !pl.is_link_ref_def);
	md_parsed_line_free(&pl);
	return ok;
}

/** @brief Return true if row is an unindented definition-list term followed by a level-1 ':' line. */
bool md_is_def_term_at(MdLineFn get_line, const void *ctx,
					   size_t row, size_t total_rows,
					   const MdFenceState *fence_before_row)
{
	if (!get_line || row + 1 >= total_rows) return false;
	if (fence_before_row && fence_before_row->in_code_block) return false;

	MdFenceState st;
	if (fence_before_row) st = *fence_before_row;
	else memset(&st, 0, sizeof(st));

	size_t len0 = 0;
	const char *line0 = get_line(ctx, row, &len0);
	if (!is_plain_unindented_term_line(line0, len0, &st)) return false;

	size_t max_lookahead = (row + 8 < total_rows) ? (row + 8) : (total_rows - 1);
	for (size_t k = row + 1; k <= max_lookahead; ++k) {
		size_t lenk = 0;
		const char *linek = get_line(ctx, k, &lenk);
		if (!linek) return false;
		while (lenk > 0 && linek[lenk - 1] == '\r') lenk--;
		if (lenk == 0) return false;

		MdFenceState probe_st = st;
		MdParsedLine plk;
		md_parse_line_state(linek, lenk, &probe_st, &plk);
		bool is_lvl1_def = (!plk.is_code_block && plk.is_indent && plk.indent_level == 1);
		md_parsed_line_free(&plk);
		if (is_lvl1_def) return true;

		if (!is_plain_unindented_term_line(linek, lenk, &st)) return false;
	}
	return false;
}

static bool md_is_word_char(unsigned char c)
{
	return isalnum(c) != 0;
}

/**
 * @brief If a closed math construct starts at i, return its exclusive end index.
 * @return End index past the closing delimiter, or i when no math span starts here.
 */
static size_t md_math_end(const char *text, size_t text_len, size_t i)
{
	if (!text || i >= text_len) return i;

	if (text[i] == '\\' && i + 1 < text_len && (text[i + 1] == '(' || text[i + 1] == '[')) {
		char close_ch = (text[i + 1] == '(') ? ')' : ']';
		size_t j = i + 2;
		bool found = false;
		while (j + 1 < text_len) {
			if (text[j] == '\\' && text[j + 1] == close_ch) {
				found = true;
				break;
			}
			if (text[j] == '\\' && j + 1 < text_len) {
				j += 2;
				continue;
			}
			j++;
		}
		if (found && j > i + 2) return j + 2;
		return i;
	}

	if (text[i] == '$' && i + 1 < text_len && text[i + 1] == '$') {
		size_t j = i + 2;
		while (j + 1 < text_len && !(text[j] == '$' && text[j + 1] == '$')) j++;
		if (j + 1 < text_len && j > i + 2) return j + 2;
		return i;
	}

	if (text[i] == '$' && (i + 1 >= text_len || text[i + 1] != '$') &&
		i + 1 < text_len && !isspace((unsigned char)text[i + 1])) {
		size_t j = i + 1;
		bool found = false;
		while (j < text_len) {
			if (text[j] == '\\' && j + 1 < text_len) {
				j += 2;
				continue;
			}
			if (text[j] == '$') {
				found = true;
				break;
			}
			j++;
		}
		if (found && j > i + 1 && !isspace((unsigned char)text[j - 1]) &&
			(j + 1 >= text_len || !isdigit((unsigned char)text[j + 1])) &&
			text[j - 1] != '$') {
			return j + 1;
		}
	}

	return i;
}

/** @brief If an inline code span starts at i, return its exclusive end index. */
static size_t md_inline_code_end(const char *text, size_t text_len, size_t i)
{
	if (!text || i >= text_len || text[i] != '`') return i;
	size_t j = i + 1;
	while (j < text_len && text[j] != '`') j++;
	if (j < text_len) return j + 1;
	return i;
}

/**
 * @brief Skip a math or inline-code span so emphasis closers ignore nested '*'.
 * @return Index after the opaque span, or i when nothing opaque starts here.
 */
static size_t md_skip_opaque_inline(const char *text, size_t text_len, size_t i)
{
	size_t math_end = md_math_end(text, text_len, i);
	if (math_end > i) return math_end;
	return md_inline_code_end(text, text_len, i);
}

/**
 * @brief Parse inline formatting (bold, italic, code, links, images) within a text range.
 */
static void parse_inlines(const char *text, size_t text_len, size_t base_offset,
						  MdParsedLine *pl, MdTokenType default_type)
{
	if (!text || text_len == 0) return;

	size_t i = 0;
	size_t plain_start = 0;

	/* Negative-result flags prevent O(N^2) scanning on pathological unclosed delimiters */
	bool no_backtick = false;
	bool no_rbracket = false;
	bool no_star3 = false;
	bool no_star2 = false;
	bool no_under2 = false;
	bool no_tilde2 = false;
	bool no_star1 = false;
	bool no_under1 = false;

	while (i < text_len) {
		/* LaTeX math: \(...\), \[...\], $$...$$, $...$ (before generic escapes) */
		size_t math_end = md_math_end(text, text_len, i);
		if (math_end > i) {
			size_t marker_len = 1;
			MdTokenType math_type = MD_MATH_INLINE;
			if (text[i] == '\\') {
				marker_len = 2;
				math_type = (text[i + 1] == '[') ? MD_MATH_DISPLAY : MD_MATH_INLINE;
			} else if (i + 1 < text_len && text[i + 1] == '$') {
				marker_len = 2;
				math_type = MD_MATH_DISPLAY;
			}
			if (i > plain_start) {
				md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
			}
			md_parsed_line_add_span(pl, base_offset + i, base_offset + i + marker_len, MD_MATH_MARKER);
			if (math_end > i + marker_len * 2) {
				md_parsed_line_add_span(pl, base_offset + i + marker_len,
							base_offset + math_end - marker_len, math_type);
			}
			md_parsed_line_add_span(pl, base_offset + math_end - marker_len,
						base_offset + math_end, MD_MATH_MARKER);
			i = math_end;
			plain_start = i;
			continue;
		}

		/* Escaped character (\* or \UTF-8): advance full UTF-8 character */
		if (text[i] == '\\' && i + 1 < text_len) {
			i = utf8_next_char(text, i + 1, text_len);
			continue;
		}

		/* Inline code: `code` */
		if (text[i] == '`' && !no_backtick) {
			size_t code_start = i;
			size_t j = i + 1;
			while (j < text_len && text[j] != '`') j++;
			if (j < text_len) {
				if (code_start > plain_start) {
					md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + code_start, default_type);
				}
				md_parsed_line_add_span(pl, base_offset + code_start, base_offset + code_start + 1, MD_INLINE_CODE_MARKER);
				if (j > code_start + 1) {
					md_parsed_line_add_span(pl, base_offset + code_start + 1, base_offset + j, MD_INLINE_CODE_TEXT);
				}
				md_parsed_line_add_span(pl, base_offset + j, base_offset + j + 1, MD_INLINE_CODE_MARKER);
				i = j + 1;
				plain_start = i;
				continue;
			}
			no_backtick = true;
		}

		/* Image: ![alt](url) with balanced parentheses in URL */
		if (text[i] == '!' && i + 1 < text_len && text[i + 1] == '[' && !no_rbracket) {
			size_t close_bracket = i + 2;
			while (close_bracket < text_len && text[close_bracket] != ']') close_bracket++;
			if (close_bracket >= text_len) {
				no_rbracket = true;
			} else if (close_bracket + 1 < text_len && text[close_bracket + 1] == '(') {
				size_t close_paren = close_bracket + 2;
				int pdepth = 0;
				while (close_paren < text_len) {
					if (text[close_paren] == '\\' && close_paren + 1 < text_len) {
						close_paren += 2;
						continue;
					}
					if (text[close_paren] == '(') pdepth++;
					else if (text[close_paren] == ')') {
						if (pdepth == 0) break;
						pdepth--;
					}
					close_paren++;
				}
				if (close_paren < text_len) {
					if (i > plain_start) {
						md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
					}
					md_parsed_line_add_span(pl, base_offset + i, base_offset + i + 1, MD_IMAGE_MARKER);
					md_parsed_line_add_span(pl, base_offset + i + 1, base_offset + i + 2, MD_LINK_BRACKET);
					if (close_bracket > i + 2) {
						md_parsed_line_add_span(pl, base_offset + i + 2, base_offset + close_bracket, MD_LINK_TEXT);
					}
					md_parsed_line_add_span(pl, base_offset + close_bracket, base_offset + close_bracket + 1, MD_LINK_BRACKET);
					md_parsed_line_add_span(pl, base_offset + close_bracket + 1, base_offset + close_bracket + 2, MD_LINK_URL_PAREN);
					if (close_paren > close_bracket + 2) {
						md_parsed_line_add_span(pl, base_offset + close_bracket + 2, base_offset + close_paren, MD_LINK_URL);
					}
					md_parsed_line_add_span(pl, base_offset + close_paren, base_offset + close_paren + 1, MD_LINK_URL_PAREN);
					i = close_paren + 1;
					plain_start = i;
					continue;
				}
			}
		}

		/* Footnote reference: [^note] */
		if (text[i] == '[' && i + 1 < text_len && text[i + 1] == '^' && !no_rbracket) {
			size_t cb = i + 2;
			while (cb < text_len && text[cb] != ']') cb++;
			if (cb >= text_len) {
				no_rbracket = true;
			} else if (cb > i + 2) {
				if (i > plain_start) {
					md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
				}
				md_parsed_line_add_span(pl, base_offset + i, base_offset + cb + 1, MD_FOOTNOTE_REF);
				i = cb + 1;
				plain_start = i;
				continue;
			}
		}

		/* Auto-link: http:// or https:// with balanced parentheses */
		if ((i + 7 < text_len && strncmp(text + i, "http://", 7) == 0) ||
			(i + 8 < text_len && strncmp(text + i, "https://", 8) == 0)) {
			size_t ue = i + 7;
			int pdepth = 0;
			while (ue < text_len && !isspace((unsigned char)text[ue]) &&
				   text[ue] != '>' && text[ue] != ']' &&
				   text[ue] != '"' && text[ue] != '\'') {
				if (text[ue] == '(') {
					pdepth++;
				} else if (text[ue] == ')') {
					if (pdepth == 0) break;
					pdepth--;
				}
				ue++;
			}
			if (ue > i + 7) {
				if (i > plain_start) {
					md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
				}
				md_parsed_line_add_span(pl, base_offset + i, base_offset + ue, MD_AUTO_LINK);
				i = ue;
				plain_start = i;
				continue;
			}
		}

		/* Link: [text][ref] or [text](url) */
		if (text[i] == '[' && !no_rbracket) {
			size_t close_bracket = i + 1;
			while (close_bracket < text_len && text[close_bracket] != ']') close_bracket++;
			if (close_bracket >= text_len) {
				no_rbracket = true;
			} else if (close_bracket + 1 < text_len && text[close_bracket + 1] == '[') {
				size_t close_ref = close_bracket + 2;
				while (close_ref < text_len && text[close_ref] != ']') close_ref++;
				if (close_ref < text_len) {
					if (i > plain_start) {
						md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
					}
					md_parsed_line_add_span(pl, base_offset + i, base_offset + i + 1, MD_LINK_BRACKET);
					if (close_bracket > i + 1) {
						md_parsed_line_add_span(pl, base_offset + i + 1, base_offset + close_bracket, MD_LINK_TEXT);
					}
					md_parsed_line_add_span(pl, base_offset + close_bracket, base_offset + close_bracket + 1, MD_LINK_BRACKET);
					md_parsed_line_add_span(pl, base_offset + close_bracket + 1, base_offset + close_bracket + 2, MD_LINK_URL_PAREN);
					if (close_ref > close_bracket + 2) {
						md_parsed_line_add_span(pl, base_offset + close_bracket + 2, base_offset + close_ref, MD_LINK_URL);
					}
					md_parsed_line_add_span(pl, base_offset + close_ref, base_offset + close_ref + 1, MD_LINK_URL_PAREN);
					i = close_ref + 1;
					plain_start = i;
					continue;
				}
			} else if (close_bracket + 1 < text_len && text[close_bracket + 1] == '(') {
				size_t close_paren = close_bracket + 2;
				int pdepth = 0;
				while (close_paren < text_len) {
					if (text[close_paren] == '\\' && close_paren + 1 < text_len) {
						close_paren += 2;
						continue;
					}
					if (text[close_paren] == '(') pdepth++;
					else if (text[close_paren] == ')') {
						if (pdepth == 0) break;
						pdepth--;
					}
					close_paren++;
				}
				if (close_paren < text_len) {
					if (i > plain_start) {
						md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
					}
					md_parsed_line_add_span(pl, base_offset + i, base_offset + i + 1, MD_LINK_BRACKET);
					if (close_bracket > i + 1) {
						md_parsed_line_add_span(pl, base_offset + i + 1, base_offset + close_bracket, MD_LINK_TEXT);
					}
					md_parsed_line_add_span(pl, base_offset + close_bracket, base_offset + close_bracket + 1, MD_LINK_BRACKET);
					md_parsed_line_add_span(pl, base_offset + close_bracket + 1, base_offset + close_bracket + 2, MD_LINK_URL_PAREN);
					if (close_paren > close_bracket + 2) {
						md_parsed_line_add_span(pl, base_offset + close_bracket + 2, base_offset + close_paren, MD_LINK_URL);
					}
					md_parsed_line_add_span(pl, base_offset + close_paren, base_offset + close_paren + 1, MD_LINK_URL_PAREN);
					i = close_paren + 1;
					plain_start = i;
					continue;
				}
			}
		}

		/* Bold + Italic: ***text*** */
		if (i + 2 < text_len && text[i] == '*' && text[i + 1] == '*' && text[i + 2] == '*' && !no_star3) {
			size_t match = i + 3;
			bool found_close = false;
			while (match + 2 < text_len) {
				size_t skip = md_skip_opaque_inline(text, text_len, match);
				if (skip > match) {
					match = skip;
					continue;
				}
				if (text[match] == '*' && text[match + 1] == '*' && text[match + 2] == '*') {
					found_close = true;
					break;
				}
				match++;
			}
			if (found_close) {
				if (i > plain_start) {
					md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
				}
				md_parsed_line_add_span(pl, base_offset + i, base_offset + i + 3, MD_BOLD_ITALIC_MARKER);
				if (match > i + 3) {
					parse_inlines(text + i + 3, match - (i + 3), base_offset + i + 3, pl, MD_BOLD_ITALIC_TEXT);
				}
				md_parsed_line_add_span(pl, base_offset + match, base_offset + match + 3, MD_BOLD_ITALIC_MARKER);
				i = match + 3;
				plain_start = i;
				continue;
			}
			no_star3 = true;
		}

		/* Bold: **text** or __text__ (underscore respects intraword boundaries) */
		if (i + 1 < text_len && ((text[i] == '*' && text[i + 1] == '*' && !no_star2) ||
								 (text[i] == '_' && text[i + 1] == '_' && !no_under2))) {
			char marker = text[i];
			bool can_open = true;
			if (marker == '_' && i > 0 && md_is_word_char((unsigned char)text[i - 1])) {
				can_open = false;
			}
			if (can_open) {
				size_t match = i + 2;
				bool found_close = false;
				while (match + 1 < text_len) {
					size_t skip = md_skip_opaque_inline(text, text_len, match);
					if (skip > match) {
						match = skip;
						continue;
					}
					if (text[match] == marker && text[match + 1] == marker) {
						if (marker == '_' && match + 2 < text_len && md_is_word_char((unsigned char)text[match + 2])) {
							match++;
							continue;
						}
						found_close = true;
						break;
					}
					match++;
				}
				if (found_close) {
					if (i > plain_start) {
						md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
					}
					md_parsed_line_add_span(pl, base_offset + i, base_offset + i + 2, MD_BOLD_MARKER);
					if (match > i + 2) {
						parse_inlines(text + i + 2, match - (i + 2), base_offset + i + 2, pl, MD_BOLD_TEXT);
					}
					md_parsed_line_add_span(pl, base_offset + match, base_offset + match + 2, MD_BOLD_MARKER);
					i = match + 2;
					plain_start = i;
					continue;
				}
				if (marker == '*') no_star2 = true;
				else no_under2 = true;
			}
		}

		/* Strikethrough: ~~text~~ */
		if (i + 1 < text_len && text[i] == '~' && text[i + 1] == '~' && !no_tilde2) {
			size_t match = i + 2;
			bool found_close = false;
			while (match + 1 < text_len) {
				size_t skip = md_skip_opaque_inline(text, text_len, match);
				if (skip > match) {
					match = skip;
					continue;
				}
				if (text[match] == '~' && text[match + 1] == '~') {
					found_close = true;
					break;
				}
				match++;
			}
			if (found_close) {
				if (i > plain_start) {
					md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
				}
				md_parsed_line_add_span(pl, base_offset + i, base_offset + i + 2, MD_STRIKE_MARKER);
				if (match > i + 2) {
					parse_inlines(text + i + 2, match - (i + 2), base_offset + i + 2, pl, MD_STRIKE_TEXT);
				}
				md_parsed_line_add_span(pl, base_offset + match, base_offset + match + 2, MD_STRIKE_MARKER);
				i = match + 2;
				plain_start = i;
				continue;
			}
			no_tilde2 = true;
		}

		/* Italic: *text* or _text_ (underscore respects intraword boundaries) */
		if (((text[i] == '*' && !no_star1) || (text[i] == '_' && !no_under1)) &&
			(i == 0 || text[i - 1] != text[i])) {
			char marker = text[i];
			bool can_open = true;
			if (marker == '_' && i > 0 && md_is_word_char((unsigned char)text[i - 1])) {
				can_open = false;
			}
			if (can_open) {
				size_t match = i + 1;
				bool found_close = false;
				while (match < text_len) {
					size_t skip = md_skip_opaque_inline(text, text_len, match);
					if (skip > match) {
						match = skip;
						continue;
					}
					if (text[match] == marker) {
						if (marker == '_' && match + 1 < text_len && md_is_word_char((unsigned char)text[match + 1])) {
							match++;
							continue;
						}
						if (match > i + 1) {
							found_close = true;
							break;
						}
					}
					match++;
				}
				if (found_close) {
					if (i > plain_start) {
						md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + i, default_type);
					}
					md_parsed_line_add_span(pl, base_offset + i, base_offset + i + 1, MD_ITALIC_MARKER);
					if (match > i + 1) {
						parse_inlines(text + i + 1, match - (i + 1), base_offset + i + 1, pl, MD_ITALIC_TEXT);
					}
					md_parsed_line_add_span(pl, base_offset + match, base_offset + match + 1, MD_ITALIC_MARKER);
					i = match + 1;
					plain_start = i;
					continue;
				}
				if (marker == '*') no_star1 = true;
				else no_under1 = true;
			}
		}

		i++;
	}

	if (plain_start < text_len) {
		md_parsed_line_add_span(pl, base_offset + plain_start, base_offset + text_len, default_type);
	}
}

/** @brief Convert heading text into a lowercase hyphenated URL anchor slug (preserving UTF-8). */
static bool g_slug_ascii_translit = false;

void md_slug_set_ascii_translit(bool enable)
{
	g_slug_ascii_translit = enable;
}

bool md_slug_get_ascii_translit(void)
{
	return g_slug_ascii_translit;
}

static uint32_t decode_utf8_cp(const char *s, size_t rem, size_t *out_len)
{
	unsigned char b0 = (unsigned char)s[0];
	if (b0 < 0x80) {
		*out_len = 1;
		return b0;
	}
	if ((b0 & 0xE0) == 0xC0 && rem >= 2 && ((unsigned char)s[1] & 0xC0) == 0x80) {
		*out_len = 2;
		return ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)((unsigned char)s[1] & 0x3F);
	}
	if ((b0 & 0xF0) == 0xE0 && rem >= 3 &&
	    ((unsigned char)s[1] & 0xC0) == 0x80 && ((unsigned char)s[2] & 0xC0) == 0x80) {
		*out_len = 3;
		return ((uint32_t)(b0 & 0x0F) << 12) |
		       ((uint32_t)((unsigned char)s[1] & 0x3F) << 6) |
		       (uint32_t)((unsigned char)s[2] & 0x3F);
	}
	if ((b0 & 0xF8) == 0xF0 && rem >= 4 &&
	    ((unsigned char)s[1] & 0xC0) == 0x80 &&
	    ((unsigned char)s[2] & 0xC0) == 0x80 &&
	    ((unsigned char)s[3] & 0xC0) == 0x80) {
		*out_len = 4;
		return ((uint32_t)(b0 & 0x07) << 18) |
		       ((uint32_t)((unsigned char)s[1] & 0x3F) << 12) |
		       ((uint32_t)((unsigned char)s[2] & 0x3F) << 6) |
		       (uint32_t)((unsigned char)s[3] & 0x3F);
	}
	*out_len = 1;
	return 0xFFFD;
}

static const char *translit_latin_cp(uint32_t cp)
{
	switch (cp) {
	case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: case 0x00C4: case 0x00C5:
	case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4: case 0x00E5:
	case 0x0100: case 0x0101: case 0x0102: case 0x0103: case 0x0104: case 0x0105:
		return "a";
	case 0x00C6: case 0x00E6:
		return "ae";
	case 0x00C7: case 0x00E7: case 0x0106: case 0x0107: case 0x010C: case 0x010D:
		return "c";
	case 0x00D0: case 0x00F0: case 0x010E: case 0x010F: case 0x0110: case 0x0111:
		return "d";
	case 0x00C8: case 0x00C9: case 0x00CA: case 0x00CB:
	case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB:
	case 0x0112: case 0x0113: case 0x0118: case 0x0119: case 0x011A: case 0x011B:
		return "e";
	case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF:
	case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF:
	case 0x012A: case 0x012B:
		return "i";
	case 0x0141: case 0x0142:
		return "l";
	case 0x00D1: case 0x00F1: case 0x0143: case 0x0144: case 0x0147: case 0x0148:
		return "n";
	case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: case 0x00D6: case 0x00D8:
	case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6: case 0x00F8:
	case 0x014C: case 0x014D:
		return "o";
	case 0x0152: case 0x0153:
		return "oe";
	case 0x0158: case 0x0159:
		return "r";
	case 0x00DF:
		return "ss";
	case 0x015A: case 0x015B: case 0x0160: case 0x0161:
		return "s";
	case 0x00DE: case 0x00FE:
		return "th";
	case 0x00D9: case 0x00DA: case 0x00DB: case 0x00DC:
	case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC:
	case 0x016A: case 0x016B: case 0x016E: case 0x016F:
		return "u";
	case 0x00DD: case 0x00FD: case 0x00FF: case 0x0178:
		return "y";
	case 0x0179: case 0x017A: case 0x017B: case 0x017C: case 0x017D: case 0x017E:
		return "z";
	default:
		return NULL;
	}
}

void md_slugify_heading(const char *text, size_t len, char *out_slug, size_t cap)
{
	if (!out_slug || cap == 0) return;
	size_t pos = 0;
	bool prev_dash = true;
	for (size_t i = 0; i < len && pos + 1 < cap; ) {
		unsigned char c = (unsigned char)text[i];
		if (isalnum(c)) {
			out_slug[pos++] = (char)tolower(c);
			prev_dash = false;
			i++;
		} else if (c >= 0x80) {
			if (g_slug_ascii_translit) {
				size_t clen = 0;
				uint32_t cp = decode_utf8_cp(text + i, len - i, &clen);
				if (clen == 0) clen = 1;
				const char *tr = translit_latin_cp(cp);
				if (tr) {
					for (size_t t = 0; tr[t] && pos + 1 < cap; ++t) {
						out_slug[pos++] = tr[t];
					}
					prev_dash = false;
				}
				i += clen;
			} else {
				out_slug[pos++] = (char)c;
				prev_dash = false;
				i++;
			}
		} else if ((c == ' ' || c == '-' || c == '_') && !prev_dash) {
			out_slug[pos++] = '-';
			prev_dash = true;
			i++;
		} else {
			i++;
		}
	}
	while (pos > 0 && out_slug[pos - 1] == '-') pos--;
	out_slug[pos] = '\0';
}

/** @brief Return true if a line is a GFM table separator row (e.g. `| --- | :---: |`). */
bool md_is_table_separator(const char *line, size_t len)
{
	if (!line || len == 0) return false;
	size_t i = 0;
	while (i < len && (line[i] == ' ' || line[i] == '\t')) i++;
	if (i >= len || line[i] != '|') return false;
	bool has_dash = false;
	for (; i < len; ++i) {
		char c = line[i];
		if (c == '-') has_dash = true;
		else if (c != '|' && c != ':' && c != ' ' && c != '\t') return false;
	}
	return has_dash;
}

/** @brief Promote MD_TABLE_CELL spans in a parsed table row to MD_TABLE_HEADER. */
void md_promote_table_header(MdParsedLine *pl)
{
	if (!pl || !pl->is_table_row) return;
	for (size_t i = 0; i < pl->span_count; ++i) {
		if (pl->spans[i].type == MD_TABLE_CELL) {
			pl->spans[i].type = MD_TABLE_HEADER;
		}
	}
}

typedef enum {
	CODE_LANG_NONE = 0,
	CODE_LANG_C,
	CODE_LANG_SH,
	CODE_LANG_PY,
	CODE_LANG_JSON,
	CODE_LANG_HTML,
	CODE_LANG_MD
} CodeLangKind;

static CodeLangKind detect_code_lang(const char *lang)
{
	if (!lang || !lang[0]) return CODE_LANG_NONE;
	if (strcasecmp(lang, "c") == 0 || strcasecmp(lang, "h") == 0 ||
	    strcasecmp(lang, "cpp") == 0 || strcasecmp(lang, "c++") == 0 ||
	    strcasecmp(lang, "cc") == 0 || strcasecmp(lang, "cxx") == 0 ||
	    strcasecmp(lang, "hpp") == 0) {
		return CODE_LANG_C;
	}
	if (strcasecmp(lang, "sh") == 0 || strcasecmp(lang, "bash") == 0 ||
	    strcasecmp(lang, "zsh") == 0 || strcasecmp(lang, "shell") == 0) {
		return CODE_LANG_SH;
	}
	if (strcasecmp(lang, "python") == 0 || strcasecmp(lang, "py") == 0 ||
	    strcasecmp(lang, "python3") == 0) {
		return CODE_LANG_PY;
	}
	if (strcasecmp(lang, "json") == 0 || strcasecmp(lang, "jsonc") == 0) {
		return CODE_LANG_JSON;
	}
	if (strcasecmp(lang, "html") == 0 || strcasecmp(lang, "htm") == 0 ||
	    strcasecmp(lang, "xml") == 0 || strcasecmp(lang, "xhtml") == 0 ||
	    strcasecmp(lang, "svg") == 0) {
		return CODE_LANG_HTML;
	}
	if (strcasecmp(lang, "markdown") == 0 || strcasecmp(lang, "md") == 0 ||
	    strcasecmp(lang, "mdown") == 0) {
		return CODE_LANG_MD;
	}
	return CODE_LANG_NONE;
}

static bool word_in_list(const char *w, size_t wlen, const char *const *list)
{
	for (size_t i = 0; list[i] != NULL; ++i) {
		if (strlen(list[i]) == wlen && memcmp(w, list[i], wlen) == 0) {
			return true;
		}
	}
	return false;
}

static bool is_ident_start(unsigned char c)
{
	return (isalpha(c) || c == '_');
}

static bool is_ident_char(unsigned char c)
{
	return (isalnum(c) || c == '_');
}

static void emit_code_plain(MdParsedLine *out_line, size_t *plain_start, size_t pos)
{
	if (pos > *plain_start) {
		md_parsed_line_add_span(out_line, *plain_start, pos, MD_CODE_BLOCK_LINE);
	}
}

/** @brief Tokenize a single fenced code block line into syntax-highlighted spans. */
static void md_tokenize_code_line(const char *line, size_t len, const char *lang,
				  MdParsedLine *out_line)
{
	if (!out_line) return;
	if (len == 0) {
		md_parsed_line_add_span(out_line, 0, 0, MD_CODE_BLOCK_LINE);
		return;
	}

	CodeLangKind kind = detect_code_lang(lang);
	if (kind == CODE_LANG_NONE) {
		md_parsed_line_add_span(out_line, 0, len, MD_CODE_BLOCK_LINE);
		return;
	}

	static const char *const s_c_kw[] = {
		"if", "else", "for", "while", "do", "switch", "case", "default",
		"break", "continue", "return", "struct", "enum", "union", "typedef",
		"sizeof", "static", "const", "extern", "inline", "volatile", "goto",
		"NULL", "true", "false", "class", "public", "private", "namespace",
		"nullptr", "auto", NULL
	};
	static const char *const s_c_types[] = {
		"void", "int", "char", "short", "long", "float", "double", "bool",
		"unsigned", "signed", "size_t", "ssize_t", "uint8_t", "uint16_t",
		"uint32_t", "uint64_t", "int32_t", "int64_t", "FILE", NULL
	};
	static const char *const s_sh_kw[] = {
		"if", "then", "else", "elif", "fi", "for", "in", "do", "done",
		"while", "until", "case", "esac", "function", "return", "exit",
		"local", "export", "set", "unset", "readonly", "echo", "printf",
		"cd", "test", "true", "false", NULL
	};
	static const char *const s_py_kw[] = {
		"def", "class", "if", "elif", "else", "for", "while", "in", "not",
		"and", "or", "is", "return", "yield", "import", "from", "as",
		"try", "except", "finally", "raise", "with", "pass", "break",
		"continue", "lambda", "async", "await", "True", "False", "None",
		"self", NULL
	};
	static const char *const s_json_kw[] = {
		"true", "false", "null", NULL
	};

	size_t i = 0;
	size_t plain_start = 0;

	/* Markdown fenced code block highlighting */
	if (kind == CODE_LANG_MD) {
		size_t ws = 0;
		while (ws < len && (line[ws] == ' ' || line[ws] == '\t')) ws++;
		if (ws < len && line[ws] == '#') {
			emit_code_plain(out_line, &plain_start, ws);
			md_parsed_line_add_span(out_line, ws, len, MD_CODE_KEYWORD);
			return;
		}
		if (ws < len && line[ws] == '>') {
			emit_code_plain(out_line, &plain_start, ws);
			md_parsed_line_add_span(out_line, ws, len, MD_CODE_COMMENT);
			return;
		}
		size_t md_colon_pref = 0;
		if (md_detect_colon_indent(line, len, &md_colon_pref, NULL, NULL, 0)) {
			emit_code_plain(out_line, &plain_start, ws);
			md_parsed_line_add_span(out_line, ws, md_colon_pref, MD_CODE_TYPE);
			i = md_colon_pref;
			plain_start = i;
		}
		if (i == 0 && ws + 1 < len && (line[ws] == '-' || line[ws] == '*' || line[ws] == '+') && line[ws + 1] == ' ') {
			emit_code_plain(out_line, &plain_start, ws);
			md_parsed_line_add_span(out_line, ws, ws + 1, MD_CODE_TYPE);
			i = ws + 1;
			plain_start = i;
		}
		while (i < len) {
			if (line[i] == '`') {
				size_t end = i + 1;
				while (end < len && line[end] != '`') end++;
				if (end < len) end++;
				emit_code_plain(out_line, &plain_start, i);
				md_parsed_line_add_span(out_line, i, end, MD_CODE_STRING);
				i = end;
				plain_start = i;
				continue;
			}
			if (line[i] == '[') {
				size_t rb = i + 1;
				while (rb < len && line[rb] != ']') rb++;
				if (rb + 1 < len && line[rb] == ']' && line[rb + 1] == '(') {
					size_t rp = rb + 2;
					while (rp < len && line[rp] != ')') rp++;
					if (rp < len) rp++;
					emit_code_plain(out_line, &plain_start, i);
					md_parsed_line_add_span(out_line, i, rp, MD_CODE_TYPE);
					i = rp;
					plain_start = i;
					continue;
				}
			}
			i++;
		}
		emit_code_plain(out_line, &plain_start, len);
		return;
	}

	/* Leading C preprocessor directive (#include, #define, etc.) */
	if (kind == CODE_LANG_C) {
		size_t ws = 0;
		while (ws < len && (line[ws] == ' ' || line[ws] == '\t')) ws++;
		if (ws < len && line[ws] == '#') {
			size_t end = ws + 1;
			while (end < len && is_ident_char((unsigned char)line[end])) end++;
			emit_code_plain(out_line, &plain_start, ws);
			md_parsed_line_add_span(out_line, ws, end, MD_CODE_TYPE);
			i = end;
			plain_start = i;
		}
	}

	while (i < len) {
		unsigned char c = (unsigned char)line[i];

		/* HTML / XML tags & comments */
		if (kind == CODE_LANG_HTML) {
			if (c == '<' && i + 3 < len && memcmp(line + i, "<!--", 4) == 0) {
				size_t end = i + 4;
				while (end + 2 < len && memcmp(line + end, "-->", 3) != 0) end++;
				end = (end + 2 < len) ? (end + 3) : len;
				emit_code_plain(out_line, &plain_start, i);
				md_parsed_line_add_span(out_line, i, end, MD_CODE_COMMENT);
				i = end;
				plain_start = i;
				continue;
			}
			if (c == '<') {
				size_t p = i + 1;
				if (p < len && (line[p] == '/' || line[p] == '!')) p++;
				size_t name_start = p;
				while (p < len && (isalnum((unsigned char)line[p]) || line[p] == '-' || line[p] == ':' || line[p] == '_')) {
					p++;
				}
				if (p > name_start) {
					emit_code_plain(out_line, &plain_start, name_start);
					md_parsed_line_add_span(out_line, name_start, p, MD_CODE_KEYWORD);
					i = p;
					plain_start = i;
					continue;
				}
			}
			if (c == '"' || c == '\'') {
				char q = (char)c;
				size_t end = i + 1;
				while (end < len && line[end] != q) end++;
				if (end < len) end++;
				emit_code_plain(out_line, &plain_start, i);
				md_parsed_line_add_span(out_line, i, end, MD_CODE_STRING);
				i = end;
				plain_start = i;
				continue;
			}
			i++;
			continue;
		}

		/* Line comments */
		if ((kind == CODE_LANG_C || kind == CODE_LANG_JSON) &&
		    c == '/' && i + 1 < len && line[i + 1] == '/') {
			emit_code_plain(out_line, &plain_start, i);
			md_parsed_line_add_span(out_line, i, len, MD_CODE_COMMENT);
			plain_start = len;
			break;
		}
		if (kind == CODE_LANG_C && c == '/' && i + 1 < len && line[i + 1] == '*') {
			size_t end = i + 2;
			while (end + 1 < len && !(line[end] == '*' && line[end + 1] == '/')) end++;
			end = (end + 1 < len) ? (end + 2) : len;
			emit_code_plain(out_line, &plain_start, i);
			md_parsed_line_add_span(out_line, i, end, MD_CODE_COMMENT);
			i = end;
			plain_start = i;
			continue;
		}
		if ((kind == CODE_LANG_SH || kind == CODE_LANG_PY) && c == '#') {
			emit_code_plain(out_line, &plain_start, i);
			md_parsed_line_add_span(out_line, i, len, MD_CODE_COMMENT);
			plain_start = len;
			break;
		}

		/* String / character literals */
		if (c == '"' || (c == '\'' && kind != CODE_LANG_JSON)) {
			char q = (char)c;
			size_t end = i + 1;
			while (end < len) {
				if (line[end] == '\\' && end + 1 < len && q != '\'') {
					end += 2;
					continue;
				}
				if (line[end] == '\\' && end + 1 < len && kind != CODE_LANG_SH) {
					end += 2;
					continue;
				}
				if (line[end] == q) {
					end++;
					break;
				}
				end++;
			}
			MdTokenType tok = MD_CODE_STRING;
			if (kind == CODE_LANG_JSON) {
				size_t k = end;
				while (k < len && (line[k] == ' ' || line[k] == '\t')) k++;
				if (k < len && line[k] == ':') {
					tok = MD_CODE_TYPE;
				}
			}
			emit_code_plain(out_line, &plain_start, i);
			md_parsed_line_add_span(out_line, i, end, tok);
			i = end;
			plain_start = i;
			continue;
		}

		/* Shell variables ($VAR / ${VAR}) */
		if (kind == CODE_LANG_SH && c == '$' && i + 1 < len) {
			size_t end = i + 1;
			if (line[end] == '{') {
				end++;
				while (end < len && line[end] != '}') end++;
				if (end < len) end++;
			} else {
				while (end < len && is_ident_char((unsigned char)line[end])) end++;
			}
			if (end > i + 1) {
				emit_code_plain(out_line, &plain_start, i);
				md_parsed_line_add_span(out_line, i, end, MD_CODE_TYPE);
				i = end;
				plain_start = i;
				continue;
			}
		}

		/* Numbers */
		if (isdigit(c) && (i == 0 || !is_ident_char((unsigned char)line[i - 1]))) {
			size_t end = i + 1;
			if (c == '0' && end < len && (line[end] == 'x' || line[end] == 'X')) {
				end++;
				while (end < len && isxdigit((unsigned char)line[end])) end++;
			} else {
				while (end < len && (isdigit((unsigned char)line[end]) || line[end] == '.')) end++;
			}
			while (end < len && (line[end] == 'u' || line[end] == 'U' || line[end] == 'l' || line[end] == 'L' || line[end] == 'f')) {
				end++;
			}
			emit_code_plain(out_line, &plain_start, i);
			md_parsed_line_add_span(out_line, i, end, MD_CODE_NUMBER);
			i = end;
			plain_start = i;
			continue;
		}

		/* Identifiers & keywords */
		if (is_ident_start(c)) {
			size_t end = i + 1;
			while (end < len && is_ident_char((unsigned char)line[end])) end++;
			size_t wlen = end - i;
			MdTokenType tok = MD_CODE_BLOCK_LINE;
			if (kind == CODE_LANG_C) {
				if (word_in_list(line + i, wlen, s_c_kw)) tok = MD_CODE_KEYWORD;
				else if (word_in_list(line + i, wlen, s_c_types)) tok = MD_CODE_TYPE;
			} else if (kind == CODE_LANG_SH) {
				if (word_in_list(line + i, wlen, s_sh_kw)) tok = MD_CODE_KEYWORD;
			} else if (kind == CODE_LANG_PY) {
				if (word_in_list(line + i, wlen, s_py_kw)) tok = MD_CODE_KEYWORD;
			} else if (kind == CODE_LANG_JSON) {
				if (word_in_list(line + i, wlen, s_json_kw)) tok = MD_CODE_KEYWORD;
			}
			if (tok != MD_CODE_BLOCK_LINE) {
				emit_code_plain(out_line, &plain_start, i);
				md_parsed_line_add_span(out_line, i, end, tok);
				plain_start = end;
			}
			i = end;
			continue;
		}

		i++;
	}

	emit_code_plain(out_line, &plain_start, len);
	if (out_line->span_count == 0) {
		md_parsed_line_add_span(out_line, 0, len, MD_CODE_BLOCK_LINE);
	}
}

/** @brief Lex a single Markdown line using explicit MdFenceState (exact fence char/length matching). */
void md_parse_line_state(const char *line, size_t len,
						 MdFenceState *state, MdParsedLine *out_line)
{
	if (!out_line) return;
	md_parsed_line_init(out_line);
	if (!line || len == 0) {
		if (state && state->in_math_block && !(state->in_code_block)) {
			out_line->is_math_block = true;
		}
		return;
	}

	size_t indent = 0;
	while (indent < len && (line[indent] == ' ' || line[indent] == '\t')) indent++;

	/* Display-math fence $$ ... $$ (outside fenced code) */
	if (!(state && state->in_code_block)) {
		bool math_fence = false;
		if (indent + 2 <= len && line[indent] == '$' && line[indent + 1] == '$') {
			size_t k = indent + 2;
			while (k < len && isspace((unsigned char)line[k])) k++;
			math_fence = (k == len);
		}
		if (state && state->in_math_block) {
			out_line->is_math_block = true;
			if (math_fence) {
				state->in_math_block = false;
				md_parsed_line_add_span(out_line, 0, len, MD_MATH_MARKER);
			} else if (len > 0) {
				md_parsed_line_add_span(out_line, 0, len, MD_MATH_DISPLAY);
			}
			return;
		}
		if (math_fence) {
			if (state) state->in_math_block = true;
			out_line->is_math_block = true;
			md_parsed_line_add_span(out_line, 0, len, MD_MATH_MARKER);
			return;
		}
	}

	/* Code fence delimiter: ``` or ~~~ (3+ matching chars) */
	if (indent + 3 <= len &&
		((line[indent] == '`' && line[indent + 1] == '`' && line[indent + 2] == '`') ||
		 (line[indent] == '~' && line[indent + 1] == '~' && line[indent + 2] == '~'))) {

		char fence_char = line[indent];
		size_t fence_end = indent;
		while (fence_end < len && line[fence_end] == fence_char) fence_end++;
		size_t fence_len = fence_end - indent;

		if (state && state->in_code_block) {
			/* CommonMark closing fence: same char, length >= opening, only trailing whitespace */
			bool trailing_ws_only = true;
			for (size_t k = fence_end; k < len; ++k) {
				if (!isspace((unsigned char)line[k])) {
					trailing_ws_only = false;
					break;
				}
			}
			bool char_ok = (state->fence_char == '\0' || fence_char == state->fence_char);
			bool len_ok = (state->fence_len == 0 || fence_len >= state->fence_len);
			if (char_ok && len_ok && trailing_ws_only) {
				state->in_code_block = false;
				state->fence_char = '\0';
				state->fence_len = 0;
				state->code_lang[0] = '\0';
				md_parsed_line_add_span(out_line, 0, len, MD_CODE_FENCE);
				out_line->is_code_block = true;
				return;
			}
			/* Otherwise treat as ordinary code block line */
			out_line->is_code_block = true;
			if (state->code_lang[0]) {
				snprintf(out_line->code_lang, sizeof(out_line->code_lang), "%s", state->code_lang);
			}
			md_tokenize_code_line(line, len, state->code_lang, out_line);
			return;
		} else {
			/* Opening code block fence (backtick info strings cannot contain backticks) */
			bool info_valid = true;
			if (fence_char == '`') {
				for (size_t k = fence_end; k < len; ++k) {
					if (line[k] == '`') {
						info_valid = false;
						break;
					}
				}
			}
			if (info_valid) {
				if (state) {
					state->in_code_block = true;
					state->fence_char = fence_char;
					state->fence_len = fence_len;
					state->code_lang[0] = '\0';
				}
				out_line->is_code_block = true;
				md_parsed_line_add_span(out_line, 0, fence_end, MD_CODE_FENCE);

				size_t lang_start = fence_end;
				while (lang_start < len && isspace((unsigned char)line[lang_start])) lang_start++;
				size_t lang_end = lang_start;
				while (lang_end < len && !isspace((unsigned char)line[lang_end])) lang_end++;

				if (lang_end > lang_start) {
					md_parsed_line_add_span(out_line, lang_start, lang_end, MD_CODE_FENCE_LANG);
					size_t l = lang_end - lang_start;
					if (l >= sizeof(out_line->code_lang)) l = sizeof(out_line->code_lang) - 1;
					memcpy(out_line->code_lang, line + lang_start, l);
					out_line->code_lang[l] = '\0';
					if (state) {
						snprintf(state->code_lang, sizeof(state->code_lang), "%s", out_line->code_lang);
					}
				}
				if (lang_end < len) {
					md_parsed_line_add_span(out_line, lang_end, len, MD_TEXT);
				}
				return;
			}
		}
	}

	/* Inside an active fenced code block */
	if (state && state->in_code_block) {
		out_line->is_code_block = true;
		if (state->code_lang[0]) {
			snprintf(out_line->code_lang, sizeof(out_line->code_lang), "%s", state->code_lang);
		}
		md_tokenize_code_line(line, len, state->code_lang, out_line);
		return;
	}

	/* Footnote definition: [^note]: */
	if (indent < len && line[indent] == '[' && indent + 1 < len && line[indent + 1] == '^') {
		size_t cb = indent + 2;
		while (cb < len && line[cb] != ']') cb++;
		if (cb < len && cb + 1 < len && line[cb + 1] == ':') {
			out_line->is_footnote_def = true;
			size_t def_end = cb + 2;
			while (def_end < len && line[def_end] == ' ') def_end++;
			md_parsed_line_add_span(out_line, 0, def_end, MD_FOOTNOTE_DEF);
			if (def_end < len) {
				parse_inlines(line + def_end, len - def_end, def_end, out_line, MD_TEXT);
			}
			return;
		}
	}

	/* Link reference definition: [ref]: url */
	if (indent < len && line[indent] == '[' && (indent + 1 >= len || line[indent + 1] != '^')) {
		size_t cb = indent + 1;
		while (cb < len && line[cb] != ']') cb++;
		if (cb < len && cb + 1 < len && line[cb + 1] == ':') {
			out_line->is_link_ref_def = true;
			size_t def_end = cb + 2;
			while (def_end < len && line[def_end] == ' ') def_end++;
			md_parsed_line_add_span(out_line, indent, indent + 1, MD_LINK_BRACKET);
			if (cb > indent + 1) {
				md_parsed_line_add_span(out_line, indent + 1, cb, MD_LINK_TEXT);
			}
			md_parsed_line_add_span(out_line, cb, def_end, MD_LINK_BRACKET);
			if (def_end < len) {
				md_parsed_line_add_span(out_line, def_end, len, MD_LINK_URL);
			}
			return;
		}
	}

	/* Horizontal rule */
	if (md_is_hrule(line, len)) {
		out_line->is_hrule = true;
		md_parsed_line_add_span(out_line, 0, len, MD_HRULE);
		return;
	}

	/* Headings: # through ###### */
	if (indent < len && line[indent] == '#') {
		size_t h = indent;
		while (h < len && line[h] == '#') h++;
		int level = (int)(h - indent);

		if (level >= 1 && level <= 6 && (h == len || isspace((unsigned char)line[h]))) {
			out_line->header_level = level;
			MdTokenType marker_type = (MdTokenType)(MD_HEADER_MARKER_1 + (level - 1) * 2);
			MdTokenType text_type = (MdTokenType)(MD_HEADER_TEXT_1 + (level - 1) * 2);

			size_t marker_end = h;
			while (marker_end < len && line[marker_end] == ' ') marker_end++;

			if (marker_end > 0) {
				md_parsed_line_add_span(out_line, 0, marker_end, marker_type);
			}
			if (marker_end < len) {
				parse_inlines(line + marker_end, len - marker_end, marker_end, out_line, text_type);
			}
			return;
		}
	}

	/* Blockquote: > */
	if (indent < len && line[indent] == '>') {
		out_line->is_blockquote = true;
		size_t b_end = indent + 1;
		while (b_end < len && (line[b_end] == '>' || line[b_end] == ' ')) b_end++;

		md_parsed_line_add_span(out_line, 0, b_end, MD_BLOCKQUOTE_MARKER);
		if (b_end < len) {
			parse_inlines(line + b_end, len - b_end, b_end, out_line, MD_BLOCKQUOTE_TEXT);
		}
		return;
	}

	/* Colon indentation / definition: : */
	size_t colon_prefix_len = 0;
	size_t colon_level = 0;
	if (md_detect_colon_indent(line, len, &colon_prefix_len, &colon_level, NULL, 0)) {
		out_line->is_indent = true;
		out_line->indent_level = colon_level;
		out_line->indent_prefix_len = colon_prefix_len;
		md_parsed_line_add_span(out_line, 0, colon_prefix_len, MD_INDENT_MARKER);
		if (colon_prefix_len < len) {
			parse_inlines(line + colon_prefix_len, len - colon_prefix_len,
						  colon_prefix_len, out_line, MD_TEXT);
		}
		return;
	}

	/* List and Task item */
	size_t prefix_len = 0;
	char bullet[16] = {0};
	bool is_task = false;
	bool task_checked = false;
	if (md_detect_list(line, len, &prefix_len, bullet, sizeof(bullet), &is_task, &task_checked)) {
		out_line->is_list_item = true;
		size_t visual_indent = 0;
		for (size_t k = 0; k < indent; ++k) {
			if (line[k] == '\t') visual_indent += 4 - (visual_indent % 4);
			else visual_indent++;
		}
		out_line->list_indent = visual_indent;
		out_line->is_task = is_task;
		out_line->task_checked = task_checked;

		if (is_task) {
			size_t bracket_pos = indent;
			while (bracket_pos < prefix_len && line[bracket_pos] != '[') bracket_pos++;
			out_line->task_bracket_start = bracket_pos;

			if (bracket_pos > 0) {
				md_parsed_line_add_span(out_line, 0, bracket_pos, MD_LIST_BULLET);
			}
			size_t box_end = bracket_pos + 3;
			if (box_end <= prefix_len) {
				md_parsed_line_add_span(out_line, bracket_pos, box_end,
										task_checked ? MD_TASK_CHECKED : MD_TASK_UNCHECKED);
			}
			if (box_end < prefix_len) {
				md_parsed_line_add_span(out_line, box_end, prefix_len, MD_TEXT);
			}
		} else {
			md_parsed_line_add_span(out_line, 0, prefix_len, MD_LIST_BULLET);
		}

		if (prefix_len < len) {
			parse_inlines(line + prefix_len, len - prefix_len, prefix_len, out_line, MD_TEXT);
		}
		return;
	}

	/* Table row detection (| header | header |) */
	if (indent < len && line[indent] == '|') {
		out_line->is_table_row = true;
		size_t cur = 0;
		while (cur < len) {
			bool escaped = false;
			if (line[cur] == '|') {
				size_t bs = 0;
				size_t p = cur;
				while (p > 0 && line[p - 1] == '\\') {
					bs++;
					p--;
				}
				escaped = ((bs % 2) == 1);
			}
			if (line[cur] == '|' && !escaped) {
				md_parsed_line_add_span(out_line, cur, cur + 1, MD_TABLE_BORDER);
				cur++;
			} else {
				size_t cell_start = cur;
				while (cur < len) {
					if (line[cur] == '|') {
						size_t bs = 0;
						size_t p = cur;
						while (p > cell_start && line[p - 1] == '\\') {
							bs++;
							p--;
						}
						if ((bs % 2) == 0) break;
					}
					cur++;
				}
				parse_inlines(line + cell_start, cur - cell_start, cell_start, out_line, MD_TABLE_CELL);
			}
		}
		return;
	}

	/* Regular text paragraph */
	parse_inlines(line, len, 0, out_line, MD_TEXT);
}

/** @brief Lex a single Markdown line into token spans, updating multi-line code-fence state. */
void md_parse_line(const char *line, size_t len,
				   bool *in_code_block, char *code_lang, size_t lang_cap,
				   MdParsedLine *out_line)
{
	static const bool *s_last_flag = NULL;
	static char s_last_fence_char = '\0';
	static size_t s_last_fence_len = 0;

	MdFenceState st;
	memset(&st, 0, sizeof(st));
	if (in_code_block && *in_code_block) {
		st.in_code_block = true;
		if (in_code_block == s_last_flag) {
			st.fence_char = s_last_fence_char;
			st.fence_len = s_last_fence_len;
		}
		if (code_lang && code_lang[0]) {
			snprintf(st.code_lang, sizeof(st.code_lang), "%s", code_lang);
		}
	}

	md_parse_line_state(line, len, &st, out_line);

	if (in_code_block) {
		*in_code_block = st.in_code_block;
		if (st.in_code_block) {
			s_last_flag = in_code_block;
			s_last_fence_char = st.fence_char;
			s_last_fence_len = st.fence_len;
		} else if (in_code_block == s_last_flag) {
			s_last_flag = NULL;
			s_last_fence_char = '\0';
			s_last_fence_len = 0;
		}
	}
	if (code_lang && lang_cap > 0) {
		snprintf(code_lang, lang_cap, "%s", st.code_lang);
	}
}

size_t md_smart_typography(const char *src, size_t len, char *out, size_t out_cap)
{
	if (!out || out_cap == 0) return 0;
	if (!src || len == 0) {
		out[0] = '\0';
		return 0;
	}

	size_t o = 0;
	size_t i = 0;
	while (i < len && o + 1 < out_cap) {
		const char *rep = NULL;
		size_t rep_len = 0;
		size_t advance = 1;

		if (src[i] == '-' && i + 2 < len && src[i + 1] == '-' && src[i + 2] == '-') {
			rep = "\xE2\x80\x94"; /* — em-dash */
			rep_len = 3;
			advance = 3;
		} else if (src[i] == '-' && i + 1 < len && src[i + 1] == '-') {
			rep = "\xE2\x80\x93"; /* – en-dash */
			rep_len = 3;
			advance = 2;
		} else if (src[i] == '.' && i + 2 < len && src[i + 1] == '.' && src[i + 2] == '.') {
			rep = "\xE2\x80\xA6"; /* … ellipsis */
			rep_len = 3;
			advance = 3;
		} else if (src[i] == '"') {
			bool opening = (i == 0 || isspace((unsigned char)src[i - 1]) ||
					src[i - 1] == '(' || src[i - 1] == '[' || src[i - 1] == '{');
			rep = opening ? "\xE2\x80\x9C" : "\xE2\x80\x9D"; /* “ or ” */
			rep_len = 3;
		} else if (src[i] == '\'') {
			bool opening = (i == 0 || isspace((unsigned char)src[i - 1]) ||
					src[i - 1] == '(' || src[i - 1] == '[' || src[i - 1] == '{');
			rep = opening ? "\xE2\x80\x98" : "\xE2\x80\x99"; /* ‘ or ’ */
			rep_len = 3;
		}

		if (rep) {
			if (o + rep_len >= out_cap) break;
			memcpy(out + o, rep, rep_len);
			o += rep_len;
			i += advance;
		} else {
			out[o++] = src[i++];
		}
	}
	out[o] = '\0';
	return o;
}
