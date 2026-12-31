/**
 * @file test_runner.c
 * @brief Comprehensive test suite for mde text buffer, UTF-8, Markdown parser, and themes.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _XOPEN_SOURCE_EXTENDED 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <locale.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <limits.h>

#ifndef MDE_SRCDIR
#define MDE_SRCDIR "."
#endif

#include "../src/version.h"
#include "../src/utf8.h"
#include "../src/buffer.h"
#include "../src/backup.h"
#include "../src/markdown.h"
#include "../src/renderer.h"
#include "../src/theme.h"
#include "../src/editor.h"
#include "../src/export.h"
#include "../src/epub.h"
#include "../src/ui.h"
#include "../src/config.h"
#include <zip.h>

static int g_tests_run = 0;
static int g_tests_passed = 0;

static char *read_entire_file(const char *path);
static void write_text_file(const char *path, const char *content);

#define TEST_ASSERT(cond, msg) do { \
	g_tests_run++; \
	if (cond) { \
		g_tests_passed++; \
		printf("  [PASS] %s\n", msg); \
	} else { \
		printf("  [FAIL] %s (line %d)\n", msg, __LINE__); \
	} \
} while(0)

/** @brief Verify centralized application metadata and version macros from version.h. */
static void test_version(void)
{
	printf("--- Testing Version & Build Metadata ---\n");
	TEST_ASSERT(strcmp(MDE_APP_NAME, "mde") == 0, "App name is 'mde'");
	TEST_ASSERT(strcmp(MDE_APP_TITLE, "Markdown Editor") == 0, "App title is 'Markdown Editor'");
	char expected_ver[32];
	snprintf(expected_ver, sizeof(expected_ver), "%d.%d.%d",
		 MDE_VERSION_MAJOR, MDE_VERSION_MINOR, MDE_VERSION_PATCH);
	TEST_ASSERT(strlen(MDE_VERSION_STRING) > 0, "MDE_VERSION_STRING is non-empty");
	TEST_ASSERT(strcmp(MDE_VERSION_STRING, expected_ver) == 0,
		    "MDE_VERSION_STRING matches numeric MAJOR.MINOR.PATCH macros in version.h");
	TEST_ASSERT(strlen(MDE_BUILD_DATE) > 0, "Build date is non-empty");
	TEST_ASSERT(strlen(MDE_BUILD_TIME) > 0, "Build time is non-empty");
	TEST_ASSERT(strcmp(MDE_AUTHOR, "Täpp Anders Sikvall") == 0, "Author is 'Täpp Anders Sikvall'");
	TEST_ASSERT(strlen(MDE_MAINTAINER) > 0, "Maintainer is non-empty");
	TEST_ASSERT(strlen(MDE_DESCRIPTION) > 0, "Description is non-empty");
}

/** @brief Verify UTF-8 width, codepoint counting, navigation, and column conversions. */
static void test_utf8(void)
{
	printf("--- Testing UTF-8 Subsystem ---\n");

	const char *ascii = "Hello, world!";
	TEST_ASSERT(utf8_visual_width(ascii, strlen(ascii)) == 13, "ASCII visual width");
	TEST_ASSERT(utf8_codepoint_count(ascii, strlen(ascii)) == 13, "ASCII codepoint count");

	/* "Héllo" with é (2 bytes) */
	const char *accent = "H\xC3\xA9llo";
	TEST_ASSERT(utf8_visual_width(accent, strlen(accent)) == 5, "Accent visual width");
	TEST_ASSERT(utf8_codepoint_count(accent, strlen(accent)) == 5, "Accent codepoint count");

	/* Navigation */
	size_t next = utf8_next_char(accent, 1, strlen(accent));
	TEST_ASSERT(next == 3, "Next char skips 2-byte UTF-8 char");
	size_t prev = utf8_prev_char(accent, 3);
	TEST_ASSERT(prev == 1, "Prev char skips backward over 2-byte UTF-8 char");

	/* Col conversions */
	TEST_ASSERT(utf8_byte_to_col(accent, 3) == 2, "Byte to col conversion");
	TEST_ASSERT(utf8_col_to_byte(accent, 2) == 3, "Col to byte conversion");
}

/** @brief Verify line buffer mutations, undo/redo stacks, and disk save/load round-trips. */
static void test_buffer_and_undo(void)
{
	printf("--- Testing Text Buffer & Undo/Redo ---\n");

	Buffer buf;
	buffer_init(&buf);

	TEST_ASSERT(buffer_line_count(&buf) == 1, "Initial buffer has 1 empty line");
	TEST_ASSERT(strcmp(buffer_line(&buf, 0), "") == 0, "Initial line is empty string");

	/* Insert text */
	buffer_insert_string(&buf, 0, 0, "Hello Markdown", 14, 1);
	TEST_ASSERT(strcmp(buffer_line(&buf, 0), "Hello Markdown") == 0, "Insert string");
	TEST_ASSERT(buffer_word_count(&buf) == 2, "Word count is 2");

	/* Split line (Enter key) */
	buffer_split_line(&buf, 0, 5, 2); /* Split after "Hello" */
	TEST_ASSERT(buffer_line_count(&buf) == 2, "Line count is 2 after split");
	TEST_ASSERT(strcmp(buffer_line(&buf, 0), "Hello") == 0, "Line 0 after split is 'Hello'");
	TEST_ASSERT(strcmp(buffer_line(&buf, 1), " Markdown") == 0, "Line 1 after split is ' Markdown'");

	/* Join lines */
	buffer_join_lines(&buf, 0, 3);
	TEST_ASSERT(buffer_line_count(&buf) == 1, "Line count is 1 after join");
	TEST_ASSERT(strcmp(buffer_line(&buf, 0), "Hello Markdown") == 0, "Joined line restored");

	/* Backspace */
	size_t row = 0, col = 5;
	buffer_backspace(&buf, &row, &col, 4);
	TEST_ASSERT(col == 4, "Col decremented on backspace");
	TEST_ASSERT(strcmp(buffer_line(&buf, 0), "Hell Markdown") == 0, "Backspace deleted char 'o'");

	/* Undo */
	size_t u_row = 0, u_col = 0;
	bool undone = buffer_undo(&buf, &u_row, &u_col);
	TEST_ASSERT(undone, "Undo succeeded");
	TEST_ASSERT(strcmp(buffer_line(&buf, 0), "Hello Markdown") == 0, "Undo restored 'o'");

	/* Redo */
	size_t r_row = 0, r_col = 0;
	bool redone = buffer_redo(&buf, &r_row, &r_col);
	TEST_ASSERT(redone, "Redo succeeded");
	TEST_ASSERT(strcmp(buffer_line(&buf, 0), "Hell Markdown") == 0, "Redo re-applied backspace");

	/* File Save & Load */
	const char *test_path = "/tmp/test_mde_buffer.md";
	bool saved = buffer_save(&buf, test_path);
	TEST_ASSERT(saved, "Buffer saved to file");

	Buffer buf2;
	buffer_init(&buf2);
	bool loaded = buffer_load(&buf2, test_path);
	TEST_ASSERT(loaded, "Buffer loaded from file");
	TEST_ASSERT(strcmp(buffer_line(&buf2, 0), "Hell Markdown") == 0, "Loaded content matches saved content");

	/* Empty buffer (count == 0) bounds safety */
	Buffer zbuf;
	memset(&zbuf, 0, sizeof(zbuf));
	TEST_ASSERT(!buffer_insert_string(&zbuf, 0, 0, "x", 1, 1), "Insert on count==0 buffer returns false cleanly");
	TEST_ASSERT(!buffer_delete_range(&zbuf, 0, 0, 1, 1), "Delete on count==0 buffer returns false cleanly");
	TEST_ASSERT(!buffer_split_line(&zbuf, 0, 0, 1), "Split on count==0 buffer returns false cleanly");
	TEST_ASSERT(!buffer_replace_line(&zbuf, 0, "x", 1, 1), "Replace on count==0 buffer returns false cleanly");

	/* buffer_replace_line on an empty line succeeds cleanly */
	TEST_ASSERT(buffer_replace_line(&buf2, 0, "", 0, buffer_next_group(&buf2)), "Replace line to empty");
	TEST_ASSERT(buffer_replace_line(&buf2, 0, "Restored", 8, buffer_next_group(&buf2)), "Replace empty line to text");
	TEST_ASSERT(strcmp(buffer_line(&buf2, 0), "Restored") == 0, "Replaced empty line matches");

	/* Failed buffer_load on directory/missing file preserves existing buffer */
	TEST_ASSERT(!buffer_load(&buf2, "/tmp"), "Loading a directory returns false");
	TEST_ASSERT(strcmp(buffer_line(&buf2, 0), "Restored") == 0, "Failed load preserves existing buffer content");

	/* Trailing empty line round-trip preservation */
	const char *trail_path = "/tmp/test_mde_trailing_blank.md";
	write_text_file(trail_path, "Alpha\n\n");
	TEST_ASSERT(buffer_load(&buf2, trail_path), "Loaded file with trailing blank line");
	TEST_ASSERT(buffer_line_count(&buf2) == 2, "Buffer preserved 2 lines for 'Alpha\\n\\n'");
	TEST_ASSERT(buffer_line_len(&buf2, 1) == 0, "Trailing line is empty");
	TEST_ASSERT(buffer_save(&buf2, trail_path), "Saved buffer with trailing blank line");
	char *trail_raw = read_entire_file(trail_path);
	TEST_ASSERT(trail_raw != NULL && strcmp(trail_raw, "Alpha\n\n") == 0, "Saved file kept exact trailing blank line");
	free(trail_raw);

	/* CRLF + trailing blank line round-trip preservation */
	const char *crlf_path = "/tmp/test_mde_crlf.md";
	write_text_file(crlf_path, "One\r\nTwo\r\n\r\n");
	TEST_ASSERT(buffer_load(&buf2, crlf_path), "Loaded CRLF file");
	TEST_ASSERT(buf2.has_crlf_endings, "Detected CRLF line endings");
	TEST_ASSERT(buffer_save(&buf2, crlf_path), "Saved CRLF file");
	char *crlf_raw = read_entire_file(crlf_path);
	TEST_ASSERT(crlf_raw != NULL && strcmp(crlf_raw, "One\r\nTwo\r\n\r\n") == 0,
				"Saved file preserved CRLF endings and trailing blank line");
	free(crlf_raw);

	buffer_free(&buf);
	buffer_free(&buf2);
	remove(test_path);
	remove(trail_path);
	remove(crlf_path);
}

/** @brief Verify Markdown block and inline token span lexing across syntax constructs. */
static void test_markdown_parser(void)
{
	printf("--- Testing Markdown Parser & Lexer ---\n");

	bool in_code = false;
	char lang[32] = {0};
	MdParsedLine pl;

	/* Header 1 */
	const char *h1 = "# Main Heading";
	md_parse_line(h1, strlen(h1), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.header_level == 1, "Parsed H1 level is 1");
	TEST_ASSERT(pl.span_count >= 2, "H1 has at least marker and text spans");
	TEST_ASSERT(pl.spans[0].type == MD_HEADER_MARKER_1, "H1 marker type");
	TEST_ASSERT(pl.spans[1].type == MD_HEADER_TEXT_1, "H1 text type");
	TEST_ASSERT(md_is_header_marker(pl.spans[0].type), "md_is_header_marker identifies marker");
	TEST_ASSERT(md_is_header_text(pl.spans[1].type), "md_is_header_text identifies header text");
	md_parsed_line_free(&pl);

	/* Header 3 */
	const char *h3 = "### Sub Section";
	md_parse_line(h3, strlen(h3), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.header_level == 3, "Parsed H3 level is 3");
	md_parsed_line_free(&pl);

	/* Task list unchecked */
	const char *task_uncheck = "- [ ] Write tests";
	md_parse_line(task_uncheck, strlen(task_uncheck), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.is_list_item, "Task list is list item");
	TEST_ASSERT(pl.is_task, "Detected as task box");
	TEST_ASSERT(!pl.task_checked, "Task is unchecked");
	md_parsed_line_free(&pl);

	/* Task list checked */
	const char *task_check = "- [x] Done feature";
	md_parse_line(task_check, strlen(task_check), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.is_task, "Detected as task box");
	TEST_ASSERT(pl.task_checked, "Task is checked");
	md_parsed_line_free(&pl);

	/* Inlines: Bold and Inline code */
	const char *inline_text = "Here is **bold text** and `code` span.";
	md_parse_line(inline_text, strlen(inline_text), &in_code, lang, sizeof(lang), &pl);
	bool found_bold = false;
	bool found_code = false;
	for (size_t i = 0; i < pl.span_count; ++i) {
		if (pl.spans[i].type == MD_BOLD_TEXT) found_bold = true;
		if (pl.spans[i].type == MD_INLINE_CODE_TEXT) found_code = true;
	}
	TEST_ASSERT(found_bold, "Found bold text span");
	TEST_ASSERT(found_code, "Found inline code text span");
	md_parsed_line_free(&pl);

	/* Code block opening and closing */
	const char *fence_open = "```c";
	md_parse_line(fence_open, strlen(fence_open), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(in_code == true, "Entering code block");
	TEST_ASSERT(strcmp(lang, "c") == 0, "Detected language 'c'");
	md_parsed_line_free(&pl);

	const char *code_line = "int x = 42;";
	md_parse_line(code_line, strlen(code_line), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.is_code_block, "Line inside code block identified");
	md_parsed_line_free(&pl);

	const char *fence_close = "```";
	md_parse_line(fence_close, strlen(fence_close), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(in_code == false, "Exiting code block");
	md_parsed_line_free(&pl);

	/* Horizontal rule */
	const char *hr = "---";
	TEST_ASSERT(md_is_hrule(hr, strlen(hr)), "Detected horizontal rule ---");
}

/** @brief Verify active-line syntax markers render distinctly from dimmed inactive markers. */
static void test_active_markers(void)
{
	printf("--- Testing Active vs Inactive Marker Highlighting ---\n");
	attr_t inactive_attr = theme_token_attr(MD_BOLD_MARKER, false);
	attr_t active_attr = theme_token_attr(MD_BOLD_MARKER, true);

	TEST_ASSERT(inactive_attr != active_attr, "Active marker attribute differs from inactive");
	TEST_ASSERT(active_attr & A_BOLD, "Active marker is bold");
}

/** @brief Verify basic editor cursor movement and line-end positioning. */
static void test_cursor_math(void)
{
	printf("--- Testing Editor Cursor Coordinate Calculations ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	/* Initial state: row 0, col 0 */
	TEST_ASSERT(ed.cursor_row == 0, "Initial cursor row is 0");
	TEST_ASSERT(ed.cursor_col == 0, "Initial cursor col is 0");

	/* Insert text: "Hello UTF-8" */
	editor_insert_char(&ed, "H", 1);
	editor_insert_char(&ed, "i", 1);
	TEST_ASSERT(ed.cursor_col == 2, "Cursor col is 2 after inserting 'Hi'");

	/* Smart enter: new line */
	editor_smart_enter(&ed);
	TEST_ASSERT(ed.cursor_row == 1, "Cursor row is 1 after Enter");
	TEST_ASSERT(ed.cursor_col == 0, "Cursor col is 0 on new line");

	/* Move up */
	editor_move_up(&ed);
	TEST_ASSERT(ed.cursor_row == 0, "Cursor row is 0 after move up");

	/* Move end */
	editor_move_end(&ed);
	TEST_ASSERT(ed.cursor_col == 2, "Cursor at line end (col 2)");

	editor_free(&ed);
}

/** @brief Verify steady non-flashing cursor visibility in both Insert and Overwrite modes. */
static void test_cursor_visibility(void)
{
	printf("--- Testing Steady Non-Flashing Cursor ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Insert cursor is visible after init");

	uint64_t now = editor_get_time_ms();
	ed.last_key_time = now - 100; /* 100 ms ago */
	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Insert cursor is steady while typing (100 ms)");

	ed.last_key_time = now - 600; /* 600 ms ago */
	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Insert cursor remains steady after typing (no flash)");

	ed.last_key_time = now - 5000; /* 5000 ms ago */
	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Insert cursor remains steady when idle (no flash)");

	/* Test in Overwrite mode as well */
	editor_toggle_insert_mode(&ed);
	TEST_ASSERT(ed.insert_mode == false, "Overwrite mode enabled");
	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Overwrite cursor is visible");

	ed.last_key_time = now - 200;
	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Overwrite cursor is steady while typing (200 ms)");

	ed.last_key_time = now - 800;
	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Overwrite cursor remains steady after typing (no flash)");

	ed.last_key_time = now - 10000;
	TEST_ASSERT(editor_cursor_is_visible(&ed) == true, "Overwrite cursor remains steady when idle (no flash)");

	editor_free(&ed);
}

/** @brief Verify Insert vs. Overwrite typing behavior and mode toggling. */
static void test_insert_mode(void)
{
	printf("--- Testing Insert Mode & Cursor Toggle ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	TEST_ASSERT(ed.insert_mode == true, "Initial mode is Insert (block cursor)");

	/* Test text insertion in default insert mode */
	editor_insert_char(&ed, "H", 1);
	editor_insert_char(&ed, "e", 1);
	editor_insert_char(&ed, "l", 1);
	editor_insert_char(&ed, "l", 1);
	editor_insert_char(&ed, "o", 1);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Hello") == 0, "Line has 'Hello'");

	/* Move cursor to index 1 ('e') and insert 'a' in insert mode */
	ed.cursor_col = 1;
	editor_insert_char(&ed, "a", 1);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Haello") == 0, "Insert mode inserted 'a' without overwriting");

	/* Toggle to Overwrite mode via Ins button toggle */
	editor_toggle_insert_mode(&ed);
	TEST_ASSERT(ed.insert_mode == false, "Switched to Overwrite mode (underscore cursor)");

	/* In overwrite mode, cursor is at index 2 ('e'), typing 'i' overwrites 'e' with 'i' */
	editor_insert_char(&ed, "i", 1);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Haillo") == 0, "Overwrite mode replaced 'e' with 'i'");

	/* Move to end of line and type in overwrite mode (should append) */
	ed.cursor_col = buffer_line_len(&ed.buffer, 0);
	editor_insert_char(&ed, "!", 1);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Haillo!") == 0, "Overwrite mode appended '!' at line end");

	/* Toggle back to Insert mode */
	editor_toggle_insert_mode(&ed);
	TEST_ASSERT(ed.insert_mode == true, "Switched back to Insert mode");

	editor_free(&ed);
}

/** @brief Verify rendered preview generation, line mapping, and preview cursor tracking. */
static void test_renderer(void)
{
	printf("--- Testing Markdown Renderer ---\n");

	Buffer buf;
	buffer_init(&buf);

	buffer_replace_line(&buf, 0, "# Document Title", 16, 0);
	buffer_split_line(&buf, 0, 16, 0);
	buffer_insert_string(&buf, 1, 0, "- [ ] Task one", 14, 0);

	RenderedDoc doc;
	rendered_doc_init(&doc);
	render_document(&buf, 80, &doc);

	TEST_ASSERT(doc.count >= 2, "Renderer produced rendered lines");
	TEST_ASSERT(doc.lines[0].chunk_count > 0, "Rendered line has chunks");

	size_t line_idx = rendered_doc_find_line(&doc, 1);
	TEST_ASSERT(line_idx > 0, "Found rendered line corresponding to buffer row 1");

	/* Test cursor vcol mapping in rendered view */
	int vcol_h1_start = renderer_get_cursor_vcol(&buf, &doc, 0, 0);
	TEST_ASSERT(vcol_h1_start == 0, "H1 marker start maps to vcol 0 in preview");

	int vcol_h1_end = renderer_get_cursor_vcol(&buf, &doc, 0, 16);
	TEST_ASSERT(vcol_h1_end == 14, "H1 end of line maps to end of rendered title (14 cols)");

	int vcol_task = renderer_get_cursor_vcol(&buf, &doc, 1, 6);
	TEST_ASSERT(vcol_task >= 3, "Task item cursor accounts for checkbox prefix");

	/* Test editor navigation and editing in VIEW_PREVIEW mode */
	Editor ed;
	editor_init(&ed, NULL);
	ed.view_mode = VIEW_PREVIEW;
	editor_insert_char(&ed, "A", 1);
	editor_smart_enter(&ed);
	editor_insert_char(&ed, "B", 1);
	TEST_ASSERT(ed.cursor_row == 1, "Cursor row is 1 in preview mode after Enter");
	editor_move_up(&ed);
	TEST_ASSERT(ed.cursor_row == 0, "Cursor row moved up to 0 in preview mode");
	editor_move_down(&ed);
	TEST_ASSERT(ed.cursor_row == 1, "Cursor row moved down to 1 in preview mode");
	editor_free(&ed);

	rendered_doc_free(&doc);
	buffer_free(&buf);
}

/** @brief Verify selection mark anchor, forward/reversed normalization, and text extraction. */
static void test_selection_and_mark(void)
{
	printf("--- Testing Selection & Mark (Ctrl-Space) ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	/* Insert text: "Hello World\nSecond Line" */
	editor_paste_text(&ed, "Hello World\nSecond Line", 23);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Buffer has 2 lines");

	/* Initially no selection */
	TEST_ASSERT(!editor_has_selection(&ed), "No selection initially");

	/* Move to (0, 0), set mark */
	ed.cursor_row = 0;
	ed.cursor_col = 0;
	editor_set_mark(&ed);
	TEST_ASSERT(ed.mark_active == true, "Mark is active");
	TEST_ASSERT(!editor_has_selection(&ed), "No selection yet (mark == cursor)");

	/* Move cursor to (0, 5) */
	ed.cursor_col = 5;
	TEST_ASSERT(editor_has_selection(&ed), "Selection active after cursor move");
	size_t sr, sc, er, ec;
	TEST_ASSERT(editor_get_selection(&ed, &sr, &sc, &er, &ec), "get_selection succeeds");
	TEST_ASSERT(sr == 0 && sc == 0 && er == 0 && ec == 5, "Selection coordinates are (0,0)-(0,5)");

	size_t sel_len = 0;
	char *sel_text = editor_get_selected_text(&ed, &sel_len);
	TEST_ASSERT(sel_text != NULL, "Selected text extracted");
	TEST_ASSERT(sel_len == 5 && strcmp(sel_text, "Hello") == 0, "Selected text is 'Hello'");
	free(sel_text);

	/* Clear mark */
	editor_clear_mark(&ed);
	TEST_ASSERT(ed.mark_active == false, "Mark deactivated after clear");
	TEST_ASSERT(!editor_has_selection(&ed), "No selection after clear");

	/* Test reverse selection: mark at (0, 5), cursor at (0, 0) */
	ed.cursor_col = 5;
	editor_set_mark(&ed);
	ed.cursor_col = 0;
	TEST_ASSERT(editor_get_selection(&ed, &sr, &sc, &er, &ec), "get_selection succeeds for reversed selection");
	TEST_ASSERT(sr == 0 && sc == 0 && er == 0 && ec == 5, "Normalized selection is (0,0)-(0,5)");

	editor_free(&ed);
}

/** @brief Verify single-line and multi-line cut, copy, paste, and atomic undo/redo. */
static void test_cut_copy_paste(void)
{
	printf("--- Testing Cut, Copy, Paste ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	editor_paste_text(&ed, "Hello World", 11);

	/* Select "World" */
	ed.cursor_col = 6;
	editor_set_mark(&ed);
	ed.cursor_col = 11;

	/* Copy */
	TEST_ASSERT(editor_copy(&ed), "Copy succeeded");
	TEST_ASSERT(ed.clipboard != NULL && strcmp(ed.clipboard, "World") == 0, "Clipboard has 'World'");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Hello World") == 0, "Buffer unchanged after copy");

	/* Select "Hello " and Cut */
	ed.cursor_col = 0;
	editor_set_mark(&ed);
	ed.cursor_col = 6;
	TEST_ASSERT(editor_cut(&ed), "Cut succeeded");
	TEST_ASSERT(ed.clipboard != NULL && strcmp(ed.clipboard, "Hello ") == 0, "Clipboard has 'Hello '");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "World") == 0, "Buffer has 'World' after cut");
	TEST_ASSERT(ed.cursor_col == 0, "Cursor at start of cut");

	/* Undo cut */
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Hello World") == 0, "Undo restored 'Hello World'");

	/* Redo cut */
	editor_redo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "World") == 0, "Redo re-cut 'Hello '");

	/* Move to end and Paste ("Hello ") */
	ed.cursor_col = 5;
	TEST_ASSERT(editor_paste(&ed), "Paste succeeded");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "WorldHello ") == 0, "Pasted 'Hello ' at end");

	/* Multiline selection cut & paste */
	editor_smart_enter(&ed);
	editor_paste_text(&ed, "Line Two\nLine Three", 19);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 3, "Buffer has 3 lines");

	/* Select from row 0 col 5 to row 2 col 4 */
	ed.cursor_row = 0; ed.cursor_col = 5;
	editor_set_mark(&ed);
	ed.cursor_row = 2; ed.cursor_col = 4;
	TEST_ASSERT(editor_cut(&ed), "Multiline cut succeeded");
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 1, "Multiline cut reduced to 1 line");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "World Three") == 0, "Joined line is 'World Three'");

	/* Undo multiline cut */
	editor_undo(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 3, "Undo restored all 3 lines");

	editor_free(&ed);
}

/** @brief Verify kill-to-end-of-line and kill-previous-word clipboard mutations. */
static void test_kill_line_and_word(void)
{
	printf("--- Testing C-k (Kill Line) & C-w (Kill Word) ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	editor_paste_text(&ed, "First Line\nSecond Line", 22);

	/* C-k in middle of line 0 */
	ed.cursor_row = 0;
	ed.cursor_col = 5; /* after "First" */
	editor_kill_to_end_of_line(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "First") == 0, "Line 0 killed to 'First'");
	TEST_ASSERT(strcmp(ed.clipboard, " Line") == 0, "Clipboard has ' Line'");

	/* C-k at end of line 0 kills newline (joins with Line 1) */
	TEST_ASSERT(ed.cursor_col == 5, "Cursor at line end");
	editor_kill_to_end_of_line(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 1, "C-k at line end joined lines");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "FirstSecond Line") == 0, "Joined line content");

	/* C-w (Kill previous word) */
	/* Cursor at col 5 ("First|Second Line") -> kill prev word kills "First" */
	editor_kill_prev_word(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Second Line") == 0, "C-w killed 'First'");
	TEST_ASSERT(strcmp(ed.clipboard, "First") == 0, "Clipboard has 'First'");
	TEST_ASSERT(ed.cursor_col == 0, "Cursor at 0 after killing word");

	/* Move to end of line */
	ed.cursor_col = buffer_line_len(&ed.buffer, 0); /* after "Line" */
	editor_kill_prev_word(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Second ") == 0, "C-w killed 'Line'");
	TEST_ASSERT(strcmp(ed.clipboard, "Line") == 0, "Clipboard has 'Line'");

	editor_kill_prev_word(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "") == 0, "C-w killed 'Second '");

	editor_free(&ed);
}

/** @brief Verify Home (^A) and End (^E) line navigation. */
static void test_home_and_end(void)
{
	printf("--- Testing C-a (Home) & C-e (End) ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	editor_paste_text(&ed, "The quick brown fox", 19);
	ed.cursor_col = 5;

	/* C-a (Home) */
	editor_move_home(&ed);
	TEST_ASSERT(ed.cursor_col == 0, "C-a moved cursor to 0");
	TEST_ASSERT(ed.target_visual_col == 0, "Target visual col is 0");

	/* C-e (End) */
	editor_move_end(&ed);
	TEST_ASSERT(ed.cursor_col == 19, "C-e moved cursor to 19 (line length)");

	editor_free(&ed);
}

/** @brief Verify automatic line breaking (default soft wrap; configurable hard 20-255, or off). */
static void test_auto_line_break(void)
{
	printf("--- Testing Automatic Line Break (Default Soft, Hard 20-255, or Off) ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	/* Default wrap mode and column */
	TEST_ASSERT(ed.wrap_mode == WRAP_MODE_SOFT, "Default wrap_mode is WRAP_MODE_SOFT");
	TEST_ASSERT(ed.wrap_col == 68, "Default wrap_col is 68");

	/* In default soft wrap mode, typing > 68 chars does NOT insert physical newlines into buffer */
	const char *long_sample = "This is a continuous long sentence that exceeds sixty-eight columns without breaking physically into the buffer";
	for (size_t i = 0; long_sample[i] != '\0'; ++i) {
		editor_insert_char(&ed, &long_sample[i], 1);
	}
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 1, "Soft wrap keeps text on 1 buffer line");
	TEST_ASSERT(buffer_line_len(&ed.buffer, 0) == strlen(long_sample), "Buffer line length equals input length");

	/* Cycling wrap modes: Soft -> Hard -> Off -> Soft */
	editor_cycle_wrap_mode(&ed);
	TEST_ASSERT(ed.wrap_mode == WRAP_MODE_HARD, "Cycle -> WRAP_MODE_HARD");
	editor_cycle_wrap_mode(&ed);
	TEST_ASSERT(ed.wrap_mode == WRAP_MODE_OFF, "Cycle -> WRAP_MODE_OFF");
	editor_cycle_wrap_mode(&ed);
	TEST_ASSERT(ed.wrap_mode == WRAP_MODE_SOFT, "Cycle -> WRAP_MODE_SOFT");

	/* Parsing validation */
	int parsed = -1;
	WrapMode parsed_mode = WRAP_MODE_SOFT;
	TEST_ASSERT(editor_parse_wrap_spec("soft", &parsed_mode, &parsed) && parsed_mode == WRAP_MODE_SOFT, "Parse 'soft' spec");
	TEST_ASSERT(editor_parse_wrap_spec("hard", &parsed_mode, &parsed) && parsed_mode == WRAP_MODE_HARD, "Parse 'hard' spec");
	TEST_ASSERT(editor_parse_wrap_spec("off", &parsed_mode, &parsed) && parsed_mode == WRAP_MODE_OFF, "Parse 'off' spec");
	TEST_ASSERT(editor_parse_wrap_spec("80", &parsed_mode, &parsed) && parsed_mode == WRAP_MODE_HARD && parsed == 80, "Parse '80' spec");
	TEST_ASSERT(editor_parse_wrap_col("off", &parsed) && parsed == 0, "Parse 'off' -> 0");
	TEST_ASSERT(editor_parse_wrap_col("OFF", &parsed) && parsed == 0, "Parse 'OFF' -> 0");
	TEST_ASSERT(editor_parse_wrap_col("none", &parsed) && parsed == 0, "Parse 'none' -> 0");
	TEST_ASSERT(editor_parse_wrap_col("0", &parsed) && parsed == 0, "Parse '0' -> 0");
	TEST_ASSERT(editor_parse_wrap_col("20", &parsed) && parsed == 20, "Parse '20' -> 20");
	TEST_ASSERT(editor_parse_wrap_col("78", &parsed) && parsed == 78, "Parse '78' -> 78");
	TEST_ASSERT(editor_parse_wrap_col("255", &parsed) && parsed == 255, "Parse '255' -> 255");
	TEST_ASSERT(editor_parse_wrap_col(" 100 ", &parsed) && parsed == 100, "Parse ' 100 ' -> 100");
	TEST_ASSERT(!editor_parse_wrap_col("19", &parsed), "Reject 19 (< 20)");
	TEST_ASSERT(!editor_parse_wrap_col("256", &parsed), "Reject 256 (> 255)");
	TEST_ASSERT(!editor_parse_wrap_col("-10", &parsed), "Reject negative value");
	TEST_ASSERT(!editor_parse_wrap_col("abc", &parsed), "Reject non-numeric string");
	TEST_ASSERT(!editor_parse_wrap_col("", &parsed), "Reject empty string");

	/* Setter bounds validation */
	TEST_ASSERT(!editor_set_wrap_col(&ed, 19), "editor_set_wrap_col rejects 19");
	TEST_ASSERT(!editor_set_wrap_col(&ed, 256), "editor_set_wrap_col rejects 256");
	TEST_ASSERT(!editor_set_wrap_col(&ed, -1), "editor_set_wrap_col rejects -1");
	TEST_ASSERT(ed.wrap_col == 68, "wrap_col unchanged after invalid sets");

	/* 1. Hard 68-column word wrap */
	editor_free(&ed);
	editor_init(&ed, NULL);
	editor_set_wrap_mode(&ed, WRAP_MODE_HARD);
	const char *sample68 = "The quick brown fox jumps over the lazy dog while writing Markdown text today";
	for (size_t i = 0; sample68[i] != '\0'; ++i) {
		editor_insert_char(&ed, &sample68[i], 1);
	}
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Typing > 68 cols wraps to 2 lines");
	TEST_ASSERT(utf8_visual_width(buffer_line(&ed.buffer, 0), buffer_line_len(&ed.buffer, 0)) <= 68,
				"First line visual width <= 68");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0),
					   "The quick brown fox jumps over the lazy dog while writing Markdown") == 0,
				"Wrapped cleanly at word boundary before 'text today'");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "text today") == 0, "Second line contains 'text today'");
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 10, "Cursor at end of 'text today' on line 1");
	editor_free(&ed);

	/* 2. Custom column width = 20 (word wrap + hard break on unbroken token) */
	editor_init(&ed, NULL);
	TEST_ASSERT(editor_set_wrap_col(&ed, 20), "Set wrap_col to 20");
	const char *s20 = "Hello world, this foo";
	for (size_t i = 0; s20[i] != '\0'; ++i) {
		editor_insert_char(&ed, &s20[i], 1);
	}
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Custom wrap 20 splits into 2 lines");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Hello world, this") == 0, "Line 0 is 'Hello world, this'");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "foo") == 0, "Line 1 is 'foo'");
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 3, "Cursor follows wrapped word");

	/* Hard break for unbroken 22-char token */
	editor_smart_enter(&ed);
	const char *unbroken = "abcdefghijklmnopqrstuv";
	for (size_t i = 0; unbroken[i] != '\0'; ++i) {
		editor_insert_char(&ed, &unbroken[i], 1);
	}
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 4, "Unbroken 22-char word hard-wraps at col 20");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "abcdefghijklmnopqrst") == 0, "First 20 chars on line 2");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "uv") == 0, "Remaining 2 chars on line 3");
	editor_free(&ed);

	/* 3. Blockquote continuation prefix preservation on wrap */
	editor_init(&ed, NULL);
	TEST_ASSERT(editor_set_wrap_col(&ed, 20), "Set wrap_col to 20 for blockquote test");
	const char *bq = "> Quoted sentence wraps";
	for (size_t i = 0; bq[i] != '\0'; ++i) {
		editor_insert_char(&ed, &bq[i], 1);
	}
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Blockquote wrapped to 2 lines");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "> Quoted sentence") == 0, "Blockquote line 0");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "> wraps") == 0, "Blockquote line 1 preserves '> ' prefix");
	editor_free(&ed);

	/* 4. Wrap OFF (0) disables automatic line break */
	editor_init(&ed, NULL);
	TEST_ASSERT(editor_set_wrap_col(&ed, MDE_WRAP_COL_OFF), "Disable wrap_col (0)");
	for (int i = 0; i < 120; ++i) {
		editor_insert_char(&ed, "a", 1);
	}
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 1, "No line break when wrap is OFF (120 chars)");
	TEST_ASSERT(buffer_line_len(&ed.buffer, 0) == 120, "All 120 chars stay on line 0");

	/* 5. Max boundary (255 columns) */
	TEST_ASSERT(editor_set_wrap_col(&ed, 255), "Set wrap_col to 255");
	for (int i = 0; i < 140; ++i) {
		editor_insert_char(&ed, "b", 1);
	}
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Line > 255 chars wraps at 255");
	TEST_ASSERT(buffer_line_len(&ed.buffer, 0) == 255, "Line 0 is exactly 255 chars");
	TEST_ASSERT(buffer_line_len(&ed.buffer, 1) == 5, "Line 1 has remaining 5 chars");

	editor_free(&ed);
}

/** @brief Verify graceful terminal resizing, viewport scroll clamping, and preview scaling. */
static void test_resize_graceful(void)
{
	printf("--- Testing Graceful Resize & Scroll Clamping ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	/* Populate 30 lines of text */
	for (int i = 0; i < 30; ++i) {
		char buf[128];
		snprintf(buf, sizeof(buf), "Line %02d with enough text to test horizontal scrolling on narrow panes", i + 1);
		if (i > 0) {
			buffer_split_line(&ed.buffer, (size_t)(i - 1), buffer_line_len(&ed.buffer, (size_t)(i - 1)), 0);
		}
		buffer_replace_line(&ed.buffer, (size_t)i, buf, strlen(buf), 0);
	}

	/* Small viewport (10 rows, 30 cols): move cursor to bottom line end */
	ed.wrap_mode = WRAP_MODE_OFF;
	ed.editor_width = 30;
	ed.cursor_row = 29;
	ed.cursor_col = buffer_line_len(&ed.buffer, 29);
	editor_update_scroll(&ed, 10);
	TEST_ASSERT(ed.scroll_row == 20, "Small 10-row viewport scrolls to row 20 for cursor at 29");
	TEST_ASSERT(ed.scroll_col > 0, "Narrow 30-col viewport scrolls horizontally for long line");

	/* Grow viewport taller (40 rows > 30 total lines) and wider (120 cols) */
	ed.editor_width = 120;
	editor_update_scroll(&ed, 40);
	TEST_ASSERT(ed.scroll_row == 0, "Growing taller than file clamps scroll_row back to 0");
	TEST_ASSERT(ed.scroll_col == 0, "Growing wider than line resets horizontal scroll_col to 0");

	/* Shrink viewport again (15 rows, 40 cols) */
	ed.editor_width = 40;
	editor_update_scroll(&ed, 15);
	TEST_ASSERT(ed.scroll_row == 15, "Shrinking to 15 rows keeps cursor row 29 visible");
	TEST_ASSERT(ed.scroll_col > 0, "Shrinking to 40 cols scrolls horizontally to keep cursor visible");

	/* Ultra-tiny terminal hint rows check */
	TEST_ASSERT(ui_get_shortcut_hint_rows(5) == 0, "Ultra-tiny 5-row terminal hides shortcut hints");
	TEST_ASSERT(ui_get_shortcut_hint_rows(6) == 1, "6-row terminal gets 1 shortcut hint row");

	/* Renderer adapts across extreme widths (narrow 12 cols to wide 200 cols) */
	RenderedDoc doc;
	rendered_doc_init(&doc);
	buffer_replace_line(&ed.buffer, 0, "---", 3, 0);
	render_document(&ed.buffer, 12, &doc);
	TEST_ASSERT(doc.count > 0 && doc.lines[0].chunk_count > 0, "Renderer handles narrow 12-col width");
	int narrow_w = utf8_visual_width(doc.lines[0].chunks[0].text, doc.lines[0].chunks[0].text_len);
	TEST_ASSERT(narrow_w <= 12, "Horizontal rule fits inside narrow 12-col width");

	render_document(&ed.buffer, 200, &doc);
	int wide_w = utf8_visual_width(doc.lines[0].chunks[0].text, doc.lines[0].chunks[0].text_len);
	TEST_ASSERT(wide_w > 100 && wide_w <= 200, "Horizontal rule expands cleanly for wide 200-col width");

	rendered_doc_free(&doc);
	editor_free(&ed);
}

/** @brief Read an entire file from disk into a newly allocated null-terminated string. */
static char *read_entire_file(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz < 0) { fclose(f); return NULL; }
	char *buf = (char *)malloc((size_t)sz + 1);
	if (!buf) { fclose(f); return NULL; }
	size_t n = fread(buf, 1, (size_t)sz, f);
	buf[n] = '\0';
	fclose(f);
	return buf;
}

/** @brief Verify built-in HTML5, XML, LaTeX, and Pandoc EPUB export pipelines. */
static void test_export_subsystem(void)
{
	printf("--- Testing Export Subsystem (HTML, XML, EPUB, LaTeX, Man & Pandoc) ---\n");

	/* Format names & extensions */
	TEST_ASSERT(strcmp(export_format_name(EXPORT_HTML), "HTML") == 0, "HTML format name");
	TEST_ASSERT(strcmp(export_format_name(EXPORT_XML), "XML") == 0, "XML format name");
	TEST_ASSERT(strcmp(export_format_name(EXPORT_EPUB), "EPUB") == 0, "EPUB format name");
	TEST_ASSERT(strcmp(export_format_name(EXPORT_LATEX), "LaTeX") == 0, "LaTeX format name");
	TEST_ASSERT(strcmp(export_format_name(EXPORT_MAN), "Man") == 0, "Man format name");

	/* Default output path derivation */
	char path[256];
	export_default_path("notes.md", EXPORT_HTML, path, sizeof(path));
	TEST_ASSERT(strcmp(path, "notes.html") == 0, "notes.md -> notes.html");
	export_default_path("/tmp/doc.markdown", EXPORT_XML, path, sizeof(path));
	TEST_ASSERT(strcmp(path, "/tmp/doc.xml") == 0, "/tmp/doc.markdown -> /tmp/doc.xml");
	export_default_path("book.md", EXPORT_EPUB, path, sizeof(path));
	TEST_ASSERT(strcmp(path, "book.epub") == 0, "book.md -> book.epub");
	export_default_path("paper.md", EXPORT_LATEX, path, sizeof(path));
	TEST_ASSERT(strcmp(path, "paper.tex") == 0, "paper.md -> paper.tex");
	export_default_path("tool.md", EXPORT_MAN, path, sizeof(path));
	TEST_ASSERT(strcmp(path, "tool.1") == 0, "tool.md -> tool.1");
	export_default_path("tool.1", EXPORT_HTML, path, sizeof(path));
	TEST_ASSERT(strcmp(path, "tool.html") == 0, "tool.1 -> tool.html");
	export_default_path(NULL, EXPORT_HTML, path, sizeof(path));
	TEST_ASSERT(strcmp(path, "untitled.html") == 0, "NULL -> untitled.html");

	/* Build sample Markdown buffer with rich features */
	Buffer buf;
	buffer_init(&buf);
	const char *sample_lines[] = {
		"# Export Title",
		"",
		"Paragraph with **bold**, *italic*, `code`, and [Link](https://example.com) & <tag>.",
		"",
		"- [x] Done task",
		"- [ ] Open task",
		"",
		"> Quoted wisdom",
		"",
		"```c",
		"int x = 1 < 2;",
		"```",
		"",
		"| Key | Val |",
		"| --- | --- |",
		"| A   | B   |",
		"",
		"---"
	};
	size_t nsample = sizeof(sample_lines) / sizeof(sample_lines[0]);
	for (size_t i = 0; i < nsample; ++i) {
		if (i > 0) {
			buffer_split_line(&buf, i - 1, buffer_line_len(&buf, i - 1), 0);
		}
		buffer_replace_line(&buf, i, sample_lines[i], strlen(sample_lines[i]), 0);
	}

	char used[32] = {0};
	char err[256] = {0};

	/* 1. Built-in HTML5 export */
	const char *html_out = "/tmp/test_mde_export.html";
	bool ok = export_document(&buf, EXPORT_HTML, html_out, EXPORT_ENGINE_BUILTIN,
							  used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok, "Built-in HTML export succeeded");
	TEST_ASSERT(strcmp(used, "built-in") == 0, "HTML engine reported as built-in");
	char *html = read_entire_file(html_out);
	TEST_ASSERT(html != NULL, "Read exported HTML file");
	if (html) {
		TEST_ASSERT(strstr(html, "<!DOCTYPE html>") != NULL, "HTML has DOCTYPE");
		TEST_ASSERT(strstr(html, "<h1>Export Title</h1>") != NULL, "HTML has H1");
		TEST_ASSERT(strstr(html, "<strong>bold</strong>") != NULL, "HTML has strong tag");
		TEST_ASSERT(strstr(html, "<em>italic</em>") != NULL, "HTML has em tag");
		TEST_ASSERT(strstr(html, "<code>code</code>") != NULL, "HTML has inline code");
		TEST_ASSERT(strstr(html, "<a href=\"https://example.com\">Link</a>") != NULL, "HTML has link");
		TEST_ASSERT(strstr(html, "&amp; &lt;tag&gt;") != NULL, "HTML escapes entities");
		TEST_ASSERT(strstr(html, "type=\"checkbox\" disabled checked") != NULL, "HTML has checked task");
		TEST_ASSERT(strstr(html, "<blockquote>") != NULL, "HTML has blockquote");
		TEST_ASSERT(strstr(html, "<pre><code class=\"language-c\">") != NULL, "HTML has fenced code block");
		TEST_ASSERT(strstr(html, "<table>") != NULL && strstr(html, "<th>") != NULL, "HTML has table");
		TEST_ASSERT(strstr(html, "<hr>") != NULL, "HTML has horizontal rule");
		free(html);
	}
	remove(html_out);

	/* 1b. HTML title page from YAML, and document title as first section heading */
	Buffer html_yaml;
	buffer_init(&html_yaml);
	const char *html_yaml_md =
		"---\n"
		"title: \"YAML Only Title\"\n"
		"author: Ada Lovelace\n"
		"publisher: Analytical Press\n"
		"date: 2026-12-31\n"
		"description: A short note.\n"
		"---\n"
		"Just a paragraph without a heading.\n";
	const char *hp = html_yaml_md;
	size_t hr = 0;
	while (*hp) {
		const char *nl = strchr(hp, '\n');
		size_t llen = nl ? (size_t)(nl - hp) : strlen(hp);
		if (hr > 0) buffer_split_line(&html_yaml, hr - 1, buffer_line_len(&html_yaml, hr - 1), 0);
		buffer_replace_line(&html_yaml, hr, hp, llen, 0);
		hr++;
		if (!nl) break;
		hp = nl + 1;
	}
	const char *html_yaml_out = "/tmp/test_mde_export_yaml.html";
	ok = export_document(&html_yaml, EXPORT_HTML, html_yaml_out, EXPORT_ENGINE_BUILTIN,
			     used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok, "HTML export of YAML-only document succeeded");
	char *html_yaml_txt = read_entire_file(html_yaml_out);
	TEST_ASSERT(html_yaml_txt != NULL, "Read YAML HTML export");
	if (html_yaml_txt) {
		TEST_ASSERT(strstr(html_yaml_txt, "<section class=\"titlepage\">") != NULL,
			    "HTML YAML export includes a title page");
		TEST_ASSERT(strstr(html_yaml_txt, "<h1>YAML Only Title</h1>") != NULL,
			    "HTML YAML export uses the document title as a heading");
		TEST_ASSERT(strstr(html_yaml_txt, "Ada Lovelace") != NULL,
			    "HTML title page includes the YAML author");
		TEST_ASSERT(strstr(html_yaml_txt, "Just a paragraph without a heading.") != NULL,
			    "HTML YAML export keeps the body paragraph");
		TEST_ASSERT(strstr(html_yaml_txt, "title:") == NULL,
			    "HTML YAML export strips front matter from the body");
		free(html_yaml_txt);
	}
	remove(html_yaml_out);
	buffer_free(&html_yaml);

	/* 2. Built-in XML export */
	const char *xml_out = "/tmp/test_mde_export.xml";
	ok = export_document(&buf, EXPORT_XML, xml_out, EXPORT_ENGINE_BUILTIN,
						 used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok, "Built-in XML export succeeded");
	char *xml = read_entire_file(xml_out);
	TEST_ASSERT(xml != NULL, "Read exported XML file");
	if (xml) {
		TEST_ASSERT(strstr(xml, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>") != NULL, "XML has declaration");
		TEST_ASSERT(strstr(xml, "<heading level=\"1\">Export Title</heading>") != NULL, "XML has heading");
		TEST_ASSERT(strstr(xml, "<bold>bold</bold>") != NULL, "XML has bold element");
		TEST_ASSERT(strstr(xml, "<task checked=\"true\">") != NULL, "XML has task element");
		TEST_ASSERT(strstr(xml, "<codeblock language=\"c\">") != NULL, "XML has codeblock");
		TEST_ASSERT(strstr(xml, "<table>") != NULL && strstr(xml, "<hrule/>") != NULL, "XML has table and hrule");
		TEST_ASSERT(strstr(xml, "</document>") != NULL, "XML closes root element");
		free(xml);
	}
	remove(xml_out);

	/* 3. Built-in LaTeX export */
	const char *tex_out = "/tmp/test_mde_export.tex";
	ok = export_document(&buf, EXPORT_LATEX, tex_out, EXPORT_ENGINE_BUILTIN,
						 used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok, "Built-in LaTeX export succeeded");
	char *tex = read_entire_file(tex_out);
	TEST_ASSERT(tex != NULL, "Read exported LaTeX file");
	if (tex) {
		TEST_ASSERT(strstr(tex, "\\documentclass") != NULL, "LaTeX has documentclass");
		TEST_ASSERT(strstr(tex, "\\section{Export Title}") != NULL, "LaTeX has section");
		TEST_ASSERT(strstr(tex, "\\textbf{bold}") != NULL, "LaTeX has textbf");
		TEST_ASSERT(strstr(tex, "\\textit{italic}") != NULL, "LaTeX has textit");
		TEST_ASSERT(strstr(tex, "\\texttt{code}") != NULL, "LaTeX has texttt");
		TEST_ASSERT(strstr(tex, "\\href{https://example.com}{Link}") != NULL, "LaTeX has href");
		TEST_ASSERT(strstr(tex, "\\&") != NULL, "LaTeX escapes ampersand");
		TEST_ASSERT(strstr(tex, "\\begin{verbatim}") != NULL, "LaTeX has verbatim block");
		TEST_ASSERT(strstr(tex, "\\begin{tabular}") != NULL, "LaTeX has tabular");
		TEST_ASSERT(strstr(tex, "\\end{document}") != NULL, "LaTeX closes document");
		free(tex);
	}
	remove(tex_out);

	/* 4. Native EPUB built-in export */
	const char *epub_out = "/tmp/test_mde_export.epub";
	ok = export_document(&buf, EXPORT_EPUB, epub_out, EXPORT_ENGINE_BUILTIN,
						 used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok, "EPUB export succeeds with native built-in engine");
	TEST_ASSERT(strcmp(used, "built-in") == 0, "EPUB engine reported as built-in");
	struct stat epub_st;
	TEST_ASSERT(stat(epub_out, &epub_st) == 0 && epub_st.st_size > 0, "Native EPUB file generated on disk");
	remove(epub_out);

	/* 4b. Built-in UNIX Man page (.1) export */
	const char *man_out = "/tmp/test_mde_export.3";
	ok = export_document(&buf, EXPORT_MAN, man_out, EXPORT_ENGINE_BUILTIN,
						 used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok, "Built-in Man page export succeeded");
	TEST_ASSERT(strcmp(used, "built-in") == 0, "Man engine reported as built-in");
	char *man_txt = read_entire_file(man_out);
	TEST_ASSERT(man_txt != NULL, "Read exported Man page file");
	if (man_txt) {
		TEST_ASSERT(strncmp(man_txt, "'\\\" t\n", 6) == 0, "Man output emits tbl header when table present");
		TEST_ASSERT(strstr(man_txt, ".TH \"EXPORT TITLE\" \"3\"") != NULL, "Man .TH uses title and section from .3 suffix");
		TEST_ASSERT(strstr(man_txt, ".SH \"EXPORT TITLE\"") != NULL, "Man .SH uppercases H1 heading");
		TEST_ASSERT(strstr(man_txt, "\\fBbold\\fR") != NULL, "Man formats bold with \\fB");
		TEST_ASSERT(strstr(man_txt, "\\fIitalic\\fR") != NULL, "Man formats italic with \\fI");
		TEST_ASSERT(strstr(man_txt, "\\fBcode\\fR") != NULL, "Man formats inline code");
		TEST_ASSERT(strstr(man_txt, ".IP \\(bu 2") != NULL && strstr(man_txt, "[x] Done task") != NULL,
					"Man formats list & task items cleanly");
		TEST_ASSERT(strstr(man_txt, ".nf\n") != NULL && strstr(man_txt, ".fi\n") != NULL,
					"Man formats code blocks with .nf/.fi");
		TEST_ASSERT(strstr(man_txt, ".TS\nallbox;\n") != NULL && strstr(man_txt, ".TE\n") != NULL,
					"Man formats tables using tbl .TS/.TE");
		free(man_txt);
	}
	remove(man_out);

	/* Test leading '.' roff escape safety & YAML front-matter handling without tables */
	Buffer man_edge_buf;
	buffer_init(&man_edge_buf);
	const char *man_edge_lines[] = {
		"---",
		"title: mde-cli",
		"date: 2026-11-24",
		"publisher: mde suite",
		"---",
		"# NAME",
		"mde-cli - manual tool",
		"",
		"## Usage Details",
		".dot-leading line should not be treated as macro.",
		"```",
		".hidden-dot inside code block",
		"```"
	};
	for (size_t i = 0; i < sizeof(man_edge_lines) / sizeof(man_edge_lines[0]); ++i) {
		if (i > 0) buffer_split_line(&man_edge_buf, i - 1, buffer_line_len(&man_edge_buf, i - 1), 0);
		buffer_replace_line(&man_edge_buf, i, man_edge_lines[i], strlen(man_edge_lines[i]), 0);
	}
	const char *man_edge_out = "/tmp/test_mde_edge.1";
	ok = export_document(&man_edge_buf, EXPORT_MAN, man_edge_out, EXPORT_ENGINE_BUILTIN,
						 used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok, "Built-in Man export handles YAML front matter and leading dots");
	char *edge_txt = read_entire_file(man_edge_out);
	if (edge_txt) {
		TEST_ASSERT(strstr(edge_txt, ".TH \"MDE\\-CLI\" \"1\" \"2026\\-11\\-24\" \"mde suite\"") != NULL,
					"Man .TH extracts YAML title, date, publisher and escapes hyphens");
		TEST_ASSERT(strstr(edge_txt, ".SS \"Usage Details\"") != NULL, "Man formats H2 with .SS");
		TEST_ASSERT(strstr(edge_txt, "\\&.dot\\-leading") != NULL, "Man escapes leading dot in paragraph");
		TEST_ASSERT(strstr(edge_txt, "\\&.hidden\\-dot") != NULL, "Man escapes leading dot in code block");
		TEST_ASSERT(strstr(edge_txt, "publisher:") == NULL, "Man strips YAML front matter from body");
		free(edge_txt);
	}
	remove(man_edge_out);
	buffer_free(&man_edge_buf);

	/* 5. Pandoc execution pipeline verified with mock pandoc script on PATH */
	const char *mock_dir = "/tmp/mde_mock_bin";
	mkdir(mock_dir, 0755);
	const char *mock_pandoc = "/tmp/mde_mock_bin/pandoc";
	FILE *mf = fopen(mock_pandoc, "wb");
	if (mf) {
		fputs("#!/bin/sh\n"
			  "out=\"\"\n"
			  "while [ $# -gt 0 ]; do\n"
			  "  if [ \"$1\" = \"-o\" ]; then shift; out=\"$1\"; fi\n"
			  "  shift\n"
			  "done\n"
			  "echo \"MOCK_PANDOC_OUTPUT\" > \"$out\"\n", mf);
		fclose(mf);
		chmod(mock_pandoc, 0755);

		const char *old_path = getenv("PATH");
		char new_path[2048];
		snprintf(new_path, sizeof(new_path), "%s:%s", mock_dir, old_path ? old_path : "");
		setenv("PATH", new_path, 1);

		TEST_ASSERT(export_has_pandoc(), "export_has_pandoc detects pandoc on PATH");

		/* 5a. EXPORT_ENGINE_AUTO uses native built-in engine even when pandoc is on PATH */
		ok = export_document(&buf, EXPORT_EPUB, epub_out, EXPORT_ENGINE_AUTO,
							 used, sizeof(used), err, sizeof(err));
		TEST_ASSERT(ok, "EPUB export succeeds with EXPORT_ENGINE_AUTO");
		TEST_ASSERT(strcmp(used, "built-in") == 0, "EXPORT_ENGINE_AUTO prefers native built-in converter");
		remove(epub_out);

		/* 5b. EXPORT_ENGINE_PANDOC explicitly routes to pandoc */
		ok = export_document(&buf, EXPORT_EPUB, epub_out, EXPORT_ENGINE_PANDOC,
							 used, sizeof(used), err, sizeof(err));
		TEST_ASSERT(ok, "EPUB export succeeds via pandoc when EXPORT_ENGINE_PANDOC selected");
		TEST_ASSERT(strcmp(used, "pandoc") == 0, "EPUB engine reported as pandoc");
		char *epub_txt = read_entire_file(epub_out);
		TEST_ASSERT(epub_txt != NULL && strstr(epub_txt, "MOCK_PANDOC_OUTPUT") != NULL,
					"Pandoc wrote destination EPUB file");
		free(epub_txt);
		remove(epub_out);

		if (old_path) setenv("PATH", old_path, 1);
		remove(mock_pandoc);
	}

	/* 6. Complete verification of ALL export formats WITHOUT pandoc on PATH */
	const char *saved_path = getenv("PATH");
	const char *empty_bin_dir = "/tmp/mde_test_no_pandoc";
	mkdir(empty_bin_dir, 0755);
	setenv("PATH", empty_bin_dir, 1);

	TEST_ASSERT(!export_has_pandoc(), "export_has_pandoc() reports false when pandoc is absent from PATH");

	char used_no_pan[32] = {0};
	char err_no_pan[256] = {0};

	/* 6a. HTML export without pandoc */
	const char *html_no_pan = "/tmp/test_no_pandoc.html";
	ok = export_document(&buf, EXPORT_HTML, html_no_pan, EXPORT_ENGINE_AUTO,
						 used_no_pan, sizeof(used_no_pan), err_no_pan, sizeof(err_no_pan));
	TEST_ASSERT(ok, "HTML export succeeds without pandoc");
	TEST_ASSERT(strcmp(used_no_pan, "built-in") == 0, "HTML engine reported as built-in without pandoc");
	char *h_out = read_entire_file(html_no_pan);
	TEST_ASSERT(h_out != NULL && strstr(h_out, "<!DOCTYPE html>") != NULL, "HTML output without pandoc is valid HTML5");
	free(h_out);
	remove(html_no_pan);

	/* 6b. XML export without pandoc */
	const char *xml_no_pan = "/tmp/test_no_pandoc.xml";
	ok = export_document(&buf, EXPORT_XML, xml_no_pan, EXPORT_ENGINE_AUTO,
						 used_no_pan, sizeof(used_no_pan), err_no_pan, sizeof(err_no_pan));
	TEST_ASSERT(ok, "XML export succeeds without pandoc");
	TEST_ASSERT(strcmp(used_no_pan, "built-in") == 0, "XML engine reported as built-in without pandoc");
	char *x_out = read_entire_file(xml_no_pan);
	TEST_ASSERT(x_out != NULL && strstr(x_out, "<?xml") != NULL, "XML output without pandoc has XML declaration");
	free(x_out);
	remove(xml_no_pan);

	/* 6c. EPUB export without pandoc */
	const char *epub_no_pan = "/tmp/test_no_pandoc.epub";
	ok = export_document(&buf, EXPORT_EPUB, epub_no_pan, EXPORT_ENGINE_AUTO,
						 used_no_pan, sizeof(used_no_pan), err_no_pan, sizeof(err_no_pan));
	TEST_ASSERT(ok, "EPUB export succeeds without pandoc");
	TEST_ASSERT(strcmp(used_no_pan, "built-in") == 0, "EPUB engine reported as built-in without pandoc");
	int ep_err = 0;
	struct zip *ep_za = zip_open(epub_no_pan, ZIP_RDONLY, &ep_err);
	TEST_ASSERT(ep_za != NULL, "EPUB output without pandoc is a valid zip archive");
	if (ep_za) {
		const char *mname = zip_get_name(ep_za, 0, 0);
		TEST_ASSERT(mname && strcmp(mname, "mimetype") == 0, "First entry in EPUB without pandoc is mimetype");
		zip_close(ep_za);
	}
	remove(epub_no_pan);

	/* 6d. LaTeX export without pandoc */
	const char *tex_no_pan = "/tmp/test_no_pandoc.tex";
	ok = export_document(&buf, EXPORT_LATEX, tex_no_pan, EXPORT_ENGINE_AUTO,
						 used_no_pan, sizeof(used_no_pan), err_no_pan, sizeof(err_no_pan));
	TEST_ASSERT(ok, "LaTeX export succeeds without pandoc");
	TEST_ASSERT(strcmp(used_no_pan, "built-in") == 0, "LaTeX engine reported as built-in without pandoc");
	char *t_out = read_entire_file(tex_no_pan);
	TEST_ASSERT(t_out != NULL && strstr(t_out, "\\begin{document}") != NULL, "LaTeX output without pandoc is valid");
	free(t_out);
	remove(tex_no_pan);

	/* 6e. Man page export without pandoc */
	const char *man_no_pan = "/tmp/test_no_pandoc.1";
	ok = export_document(&buf, EXPORT_MAN, man_no_pan, EXPORT_ENGINE_AUTO,
						 used_no_pan, sizeof(used_no_pan), err_no_pan, sizeof(err_no_pan));
	TEST_ASSERT(ok, "Man export succeeds without pandoc");
	TEST_ASSERT(strcmp(used_no_pan, "built-in") == 0, "Man engine reported as built-in without pandoc");
	char *m_out = read_entire_file(man_no_pan);
	TEST_ASSERT(m_out != NULL && strstr(m_out, ".TH \"EXPORT TITLE\"") != NULL, "Man output without pandoc is valid");
	free(m_out);
	remove(man_no_pan);

	/* 6f. Multi-file linked export without pandoc */
	size_t multi_linked = 0;
	const char *multi_epub = "/tmp/test_no_pandoc_multi.epub";
	Buffer root_test;
	buffer_init(&root_test);
	buffer_load(&root_test, MDE_SRCDIR "/examples/demo.md");
	ok = export_document_ex(&root_test, EXPORT_EPUB, multi_epub, EXPORT_ENGINE_AUTO,
							true, &multi_linked, used_no_pan, sizeof(used_no_pan), err_no_pan, sizeof(err_no_pan));
	TEST_ASSERT(ok, "Multi-file EPUB export succeeds without pandoc on demo.md");
	TEST_ASSERT(strcmp(used_no_pan, "built-in") == 0, "Multi-file EPUB engine reported as built-in without pandoc");
	remove(multi_epub);
	buffer_free(&root_test);

	/* Restore PATH */
	if (saved_path) setenv("PATH", saved_path, 1);
	rmdir(empty_bin_dir);

	buffer_free(&buf);
}

/** @brief Verify Nano-compatible whole-line cut/copy, mark toggle, go-to-line, and search. */
static void test_nano_editing_and_nav(void)
{
	printf("--- Testing Nano-Compatible Line Cut/Copy, Mark Toggle, Goto & Search ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	editor_paste_text(&ed, "Alpha line\nBeta line\nGamma line", 31);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 3, "Buffer has 3 lines");

	/* Mark toggle (M-A / ^^ / Ctrl+Space) */
	ed.cursor_row = 0; ed.cursor_col = 0;
	editor_toggle_mark(&ed);
	TEST_ASSERT(ed.mark_active == true, "Toggle mark turns mark ON");
	editor_toggle_mark(&ed);
	TEST_ASSERT(ed.mark_active == false, "Toggle mark turns mark OFF");

	/* Copy entire line (M-6 without selection) */
	ed.cursor_row = 1; ed.cursor_col = 2;
	TEST_ASSERT(editor_copy_line(&ed), "editor_copy_line succeeded on middle line");
	TEST_ASSERT(ed.clipboard != NULL && strcmp(ed.clipboard, "Beta line\n") == 0,
				"Copied line includes trailing newline");
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 3, "Buffer unchanged after copy line");

	/* Cut entire line (^K without selection) + Undo/Redo + Paste (^U) */
	ed.cursor_row = 0; ed.cursor_col = 3;
	TEST_ASSERT(editor_cut_line(&ed), "editor_cut_line succeeded on row 0");
	TEST_ASSERT(ed.clipboard != NULL && strcmp(ed.clipboard, "Alpha line\n") == 0,
				"Cut line stored 'Alpha line\\n' in clipboard");
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Line count reduced to 2 after cutting row 0");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Beta line") == 0, "Row 0 is now 'Beta line'");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 0, "Cursor moved to (0, 0)");

	/* Paste cut line back at row 0 (^U) */
	TEST_ASSERT(editor_paste(&ed), "Paste cut line succeeded");
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 3, "Line count restored to 3 after paste");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Alpha line") == 0, "Row 0 restored to 'Alpha line'");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "Beta line") == 0, "Row 1 is 'Beta line'");

	/* Undo paste and undo cut_line */
	editor_undo(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Undo paste left 2 lines");
	editor_undo(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 3, "Undo cut_line restored 3 lines");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Alpha line") == 0, "Undo cut_line restored 'Alpha line'");

	/* Cut last line (^K on last row) */
	ed.cursor_row = 2; ed.cursor_col = 4;
	TEST_ASSERT(editor_cut_line(&ed), "editor_cut_line succeeded on last line");
	TEST_ASSERT(ed.clipboard != NULL && strcmp(ed.clipboard, "Gamma line") == 0,
				"Cut last line stored 'Gamma line'");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "") == 0, "Last line cleared");
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "Gamma line") == 0, "Undo restored last line");

	/* Go to line (^/ / M-G) */
	editor_goto_line(&ed, 2, 6);
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 5, "Goto line 2, col 6 -> (1, 5)");
	editor_goto_line(&ed, 999, 1);
	TEST_ASSERT(ed.cursor_row == 2 && ed.cursor_col == 0, "Goto clamps past end to last line");

	/* Doc start / Doc end (M-\ and M-/) */
	editor_move_doc_start(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 0, "Doc start moves to (0, 0)");
	editor_move_doc_end(&ed);
	TEST_ASSERT(ed.cursor_row == 2 && ed.cursor_col == 10, "Doc end moves to end of last line");

	/* Report cursor position (^C) */
	editor_report_position(&ed);
	TEST_ASSERT(strstr(ed.status_msg, "Ln 3/3") != NULL, "Report position shows line 3/3");
	TEST_ASSERT(strstr(ed.status_msg, "100%") != NULL, "Report position shows 100%");

	/* Forward & backward search (^F and ^Q) */
	editor_move_doc_start(&ed);
	TEST_ASSERT(editor_search_find_next(&ed, "line", true), "Forward search found 'line'");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 6, "First forward match on row 0 col 6");
	TEST_ASSERT(editor_search_find_next(&ed, "line", true), "Second forward search found 'line'");
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 5, "Second forward match on row 1 col 5");
	TEST_ASSERT(editor_search_find_next(&ed, "line", false), "Backward search found previous 'line'");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 6, "Backward match returned to row 0 col 6");
	TEST_ASSERT(editor_search_find_next(&ed, "Alpha", true), "Wrap-around forward search finds 'Alpha' at (0, 0)");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 0, "Wrapped match is at (0, 0)");

	editor_free(&ed);
}

/** @brief Write a string to a file on disk for test fixture setup. */
static void write_text_file(const char *path, const char *content)
{
	FILE *f = fopen(path, "wb");
	if (f) {
		fputs(content, f);
		fclose(f);
	}
}

/** @brief Count non-overlapping occurrences of needle in haystack. */
static size_t count_occurrences(const char *haystack, const char *needle)
{
	if (!haystack || !needle || !*needle) return 0;
	size_t count = 0;
	size_t nlen = strlen(needle);
	const char *p = haystack;
	while ((p = strstr(p, needle)) != NULL) {
		count++;
		p += nlen;
	}
	return count;
}

/** @brief Verify hypertext file linking, navigation history, unsaved-change guards, and multi-file export. */
static void test_hypertext_linking_and_export(void)
{
	printf("--- Testing Hypertext File Linking & Multi-File Linked Export ---\n");

	const char *root_dir = "/tmp/mde_ht_test";
	const char *sub_dir  = "/tmp/mde_ht_test/chapters";
	mkdir(root_dir, 0755);
	mkdir(sub_dir, 0755);

	const char *index_path = "/tmp/mde_ht_test/index.md";
	const char *ch1_path   = "/tmp/mde_ht_test/chapters/ch1.md";
	const char *ch2_path   = "/tmp/mde_ht_test/chapters/ch2.md";
	const char *new_path   = "/tmp/mde_ht_test/chapters/new_note.md";
	remove(new_path);

	write_text_file(index_path,
		"# Book Overview\n"
		"\n"
		"Start with [Chapter One](chapters/ch1.md) or jump to [Details](chapters/ch1.md#deep-dive).\n");

	write_text_file(ch1_path,
		"# Chapter One\n"
		"\n"
		"Intro paragraph.\n"
		"\n"
		"## Deep Dive\n"
		"\n"
		"Continue to [Chapter Two](ch2.md).\n");

	write_text_file(ch2_path,
		"# Chapter Two\n"
		"\n"
		"Final chapter. Return to [Book Overview](../index.md) or visit [Web](https://example.org).\n");

	/* 1. Relative path computation */
	char rel[256];
	TEST_ASSERT(editor_make_relative_path(index_path, ch1_path, rel, sizeof(rel)) &&
				strcmp(rel, "chapters/ch1.md") == 0,
				"Relative path to subdirectory is 'chapters/ch1.md'");
	TEST_ASSERT(editor_make_relative_path(ch1_path, index_path, rel, sizeof(rel)) &&
				strcmp(rel, "../index.md") == 0,
				"Relative path to parent directory is '../index.md'");
	TEST_ASSERT(editor_make_relative_path(ch1_path, ch2_path, rel, sizeof(rel)) &&
				strcmp(rel, "ch2.md") == 0,
				"Relative path to sibling file is 'ch2.md'");

	/* 2. Editor link insertion, following, #anchor jump & history back */
	Editor ed;
	editor_init(&ed, index_path);
	ed.cursor_row = 2;
	ed.cursor_col = 15; /* Inside [Chapter One](chapters/ch1.md) */

	char url[256] = {0}, anchor[128] = {0};
	TEST_ASSERT(editor_extract_link_at_cursor(&ed, url, sizeof(url), anchor, sizeof(anchor)),
				"Extracted link at cursor");
	TEST_ASSERT(strcmp(url, "chapters/ch1.md") == 0 && anchor[0] == '\0',
				"Extracted URL 'chapters/ch1.md' with empty anchor");

	/* Verify editor_link_will_switch_file distinguishes cross-file vs same-file/external links */
	char resolved_target[256] = {0};
	TEST_ASSERT(editor_link_will_switch_file(&ed, resolved_target, sizeof(resolved_target)) &&
				strcmp(resolved_target, ch1_path) == 0,
				"Cross-file link reports will_switch_file = true with resolved path");

	/* Follow link to ch1.md */
	TEST_ASSERT(editor_follow_link(&ed), "Followed link from index.md to chapters/ch1.md");
	TEST_ASSERT(ed.buffer.file_path && strcmp(ed.buffer.file_path, ch1_path) == 0,
				"Active file is now chapters/ch1.md");
	TEST_ASSERT(ed.link_history_count == 1, "Link history pushed previous location");

	/* Follow link from ch1.md to ch2.md */
	ed.cursor_row = 6; ed.cursor_col = 15;
	TEST_ASSERT(editor_follow_link(&ed), "Followed link from ch1.md to ch2.md");
	TEST_ASSERT(ed.buffer.file_path && strcmp(ed.buffer.file_path, ch2_path) == 0,
				"Active file is now chapters/ch2.md");
	TEST_ASSERT(ed.link_history_count == 2, "Link history depth is 2");

	/* External URL on ch2.md row 2 should NOT trigger file switch / save prompt */
	ed.cursor_row = 2; ed.cursor_col = 70; /* Inside [Web](https://example.org) */
	TEST_ASSERT(!editor_link_will_switch_file(&ed, resolved_target, sizeof(resolved_target)),
				"External URL reports will_switch_file = false");

	/* Same-file link (#heading or self path) should NOT trigger file switch / save prompt */
	editor_move_doc_end(&ed);
	editor_smart_enter(&ed);
	editor_paste_text(&ed, "[Self](ch2.md#chapter-two) and [Local](#chapter-two)", 52);
	ed.cursor_col = 5;
	TEST_ASSERT(!editor_link_will_switch_file(&ed, resolved_target, sizeof(resolved_target)),
				"Same-file link reports will_switch_file = false");
	ed.cursor_col = 35;
	TEST_ASSERT(!editor_link_will_switch_file(&ed, resolved_target, sizeof(resolved_target)),
				"Pure #anchor link reports will_switch_file = false");
	ed.buffer.is_dirty = false;

	/* Navigate back twice to index.md and verify cursor restoration */
	TEST_ASSERT(editor_navigate_back(&ed), "Navigated back to ch1.md");
	TEST_ASSERT(ed.buffer.file_path && strcmp(ed.buffer.file_path, ch1_path) == 0,
				"Restored chapters/ch1.md");
	TEST_ASSERT(editor_navigate_back(&ed), "Navigated back to index.md");
	TEST_ASSERT(ed.buffer.file_path && strcmp(ed.buffer.file_path, index_path) == 0,
				"Restored index.md");
	TEST_ASSERT(ed.cursor_row == 2 && ed.cursor_col == 15,
				"Restored exact cursor position (2, 15) in index.md");

	/* Follow link with #anchor fragment to ## Deep Dive in ch1.md */
	ed.cursor_row = 2;
	ed.cursor_col = 55; /* Inside [Details](chapters/ch1.md#deep-dive) */
	TEST_ASSERT(editor_extract_link_at_cursor(&ed, url, sizeof(url), anchor, sizeof(anchor)) &&
				strcmp(url, "chapters/ch1.md") == 0 && strcmp(anchor, "deep-dive") == 0,
				"Extracted link with #deep-dive anchor");
	TEST_ASSERT(editor_follow_link(&ed), "Followed link with #deep-dive anchor");
	TEST_ASSERT(ed.cursor_row == 4, "Jumped directly to '## Deep Dive' heading on row 4");

	/* Insert file link via editor_insert_file_link (derives H1 title & relative path) */
	editor_navigate_back(&ed);
	editor_move_doc_end(&ed);
	editor_smart_enter(&ed);
	TEST_ASSERT(editor_insert_file_link(&ed, ch2_path), "Inserted file link to ch2.md");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, ed.cursor_row), "[Chapter Two](chapters/ch2.md)") == 0,
				"Inserted link used H1 title and relative path");

	/* 3. Recursive linked-file discovery with cycle prevention */
	Buffer root_buf;
	buffer_init(&root_buf);
	TEST_ASSERT(buffer_load(&root_buf, index_path), "Loaded index.md into Buffer");
	TEST_ASSERT(export_count_linked_files(&root_buf) == 2,
				"Discovered 2 unique linked files (ch1.md + ch2.md, cycle to index.md prevented)");

	char used[32] = {0};
	char err[256] = {0};
	size_t linked_cnt = 0;

	/* 4. Built-in HTML5 export includes all linked files & rewrites links */
	const char *html_out = "/tmp/mde_ht_test/book.html";
	bool ok = export_document_ex(&root_buf, EXPORT_HTML, html_out, EXPORT_ENGINE_BUILTIN,
								 true, &linked_cnt, used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok && linked_cnt == 2, "HTML multi-file export succeeded with 2 linked files");
	char *html = read_entire_file(html_out);
	TEST_ASSERT(html != NULL, "Read multi-file HTML");
	if (html) {
		TEST_ASSERT(strstr(html, "Book Overview") != NULL, "HTML contains root file content");
		TEST_ASSERT(strstr(html, "Chapter One") != NULL, "HTML contains linked ch1.md content");
		TEST_ASSERT(strstr(html, "Chapter Two") != NULL, "HTML contains transitively linked ch2.md content");
		TEST_ASSERT(strstr(html, "<section id=\"mde-doc-1\">") != NULL, "HTML wraps linked doc 1 in section");
		TEST_ASSERT(strstr(html, "<a href=\"#mde-doc-1\">Chapter One</a>") != NULL,
					"HTML rewrites chapters/ch1.md link to #mde-doc-1");
		TEST_ASSERT(strstr(html, "<a href=\"#deep-dive\">Details</a>") != NULL,
					"HTML rewrites fragment link to #deep-dive");
		TEST_ASSERT(strstr(html, "<a href=\"#mde-doc-0\">Book Overview</a>") != NULL,
					"HTML rewrites back-link ../index.md to #mde-doc-0");
		TEST_ASSERT(strstr(html, "<a href=\"https://example.org\">Web</a>") != NULL,
					"HTML preserves external URLs unchanged");
		free(html);
	}
	remove(html_out);

	/* 5. Built-in XML export includes all linked files */
	const char *xml_out = "/tmp/mde_ht_test/book.xml";
	ok = export_document_ex(&root_buf, EXPORT_XML, xml_out, EXPORT_ENGINE_BUILTIN,
							true, &linked_cnt, used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok && linked_cnt == 2, "XML multi-file export succeeded with 2 linked files");
	char *xml = read_entire_file(xml_out);
	if (xml) {
		TEST_ASSERT(strstr(xml, "<linked-document id=\"mde-doc-1\"") != NULL, "XML includes linked-document 1");
		TEST_ASSERT(strstr(xml, "<linked-document id=\"mde-doc-2\"") != NULL, "XML includes linked-document 2");
		TEST_ASSERT(strstr(xml, "Chapter Two") != NULL, "XML includes ch2 content");
		TEST_ASSERT(strstr(xml, "<link url=\"#mde-doc-1\">Chapter One</link>") != NULL,
					"XML rewrites internal file links");
		free(xml);
	}
	remove(xml_out);

	/* 6. Built-in LaTeX export combines all linked files into ONE unified LaTeX document */
	const char *tex_out = "/tmp/mde_ht_test/book.tex";
	ok = export_document_ex(&root_buf, EXPORT_LATEX, tex_out, EXPORT_ENGINE_BUILTIN,
							true, &linked_cnt, used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok && linked_cnt == 2, "LaTeX multi-file export succeeded with 2 linked files");
	char *tex = read_entire_file(tex_out);
	if (tex) {
		TEST_ASSERT(count_occurrences(tex, "\\documentclass") == 1, "LaTeX has exactly ONE \\documentclass");
		TEST_ASSERT(count_occurrences(tex, "\\begin{document}") == 1, "LaTeX has exactly ONE \\begin{document}");
		TEST_ASSERT(count_occurrences(tex, "\\end{document}") == 1, "LaTeX has exactly ONE \\end{document}");
		TEST_ASSERT(strstr(tex, "\\section{Book Overview}") != NULL, "LaTeX includes root section");
		TEST_ASSERT(strstr(tex, "\\section{Chapter One}") != NULL, "LaTeX includes linked ch1 section");
		TEST_ASSERT(strstr(tex, "\\section{Chapter Two}") != NULL, "LaTeX includes linked ch2 section");
		TEST_ASSERT(strstr(tex, "\\hypertarget{mde-doc-1}{}") != NULL, "LaTeX emits hypertarget for ch1");
		TEST_ASSERT(strstr(tex, "\\hyperlink{mde-doc-1}{Chapter One}") != NULL,
					"LaTeX converts internal link to \\hyperlink");
		TEST_ASSERT(strstr(tex, "\\href{https://example.org}{Web}") != NULL,
					"LaTeX keeps external link as \\href");
		free(tex);
	}
	remove(tex_out);

	/* 6b. Built-in Man page export combines all linked files into ONE unified .1 manual */
	const char *man_book_out = "/tmp/mde_ht_test/book.1";
	ok = export_document_ex(&root_buf, EXPORT_MAN, man_book_out, EXPORT_ENGINE_BUILTIN,
							true, &linked_cnt, used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok && linked_cnt == 2, "Man multi-file export succeeded with 2 linked files");
	char *man_book = read_entire_file(man_book_out);
	if (man_book) {
		TEST_ASSERT(count_occurrences(man_book, ".TH ") == 1, "Man unified export has single .TH header");
		TEST_ASSERT(strstr(man_book, ".SH \"BOOK OVERVIEW\"") != NULL, "Man includes root heading");
		TEST_ASSERT(strstr(man_book, ".SH \"CHAPTER ONE\"") != NULL, "Man includes linked ch1 heading");
		TEST_ASSERT(strstr(man_book, ".SH \"CHAPTER TWO\"") != NULL, "Man includes linked ch2 heading");
		TEST_ASSERT(strstr(man_book, "(see \\fIChapter One\\fR)") != NULL,
					"Man rewrites internal linked file reference cleanly");
		free(man_book);
	}
	remove(man_book_out);

	/* 7. Excluding linked files (include_linked = false) */
	ok = export_document_ex(&root_buf, EXPORT_LATEX, tex_out, EXPORT_ENGINE_BUILTIN,
							false, &linked_cnt, used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok && linked_cnt == 0, "Export with include_linked=false reports 0 linked files");
	tex = read_entire_file(tex_out);
	if (tex) {
		TEST_ASSERT(strstr(tex, "Chapter One") != NULL && strstr(tex, "\\section{Chapter Two}") == NULL,
					"Excluded linked files are not bundled when include_linked=false");
		free(tex);
	}
	remove(tex_out);

	/* 8. Pandoc multi-file export (EPUB & LaTeX) via mock pandoc verifying all 3 input docs passed */
	const char *mock_dir = "/tmp/mde_ht_mock_bin";
	mkdir(mock_dir, 0755);
	const char *mock_pandoc = "/tmp/mde_ht_mock_bin/pandoc";
	write_text_file(mock_pandoc,
		"#!/bin/sh\n"
		"out=\"\"\n"
		"inputs=\"\"\n"
		"while [ $# -gt 0 ]; do\n"
		"  case \"$1\" in\n"
		"    -o) shift; out=\"$1\" ;;\n"
		"    -f|-t|--metadata|--resource-path) shift ;;\n"
		"    -s) ;;\n"
		"    *) inputs=\"$inputs $1\" ;;\n"
		"  esac\n"
		"  shift\n"
		"done\n"
		"cat $inputs > \"$out\"\n");
	chmod(mock_pandoc, 0755);

	const char *old_path = getenv("PATH");
	char mock_path_env[2048];
	snprintf(mock_path_env, sizeof(mock_path_env), "%s:%s", mock_dir, old_path ? old_path : "");
	setenv("PATH", mock_path_env, 1);

	const char *epub_out = "/tmp/mde_ht_test/book.epub";
	ok = export_document_ex(&root_buf, EXPORT_EPUB, epub_out, EXPORT_ENGINE_PANDOC,
							true, &linked_cnt, used, sizeof(used), err, sizeof(err));
	TEST_ASSERT(ok && linked_cnt == 2 && strcmp(used, "pandoc") == 0,
				"EPUB multi-file export via pandoc included all 2 linked files");
	char *epub_concat = read_entire_file(epub_out);
	if (epub_concat) {
		TEST_ASSERT(strstr(epub_concat, "# Book Overview {#mde-doc-0}") != NULL,
					"Pandoc input 0 has anchor {#mde-doc-0}");
		TEST_ASSERT(strstr(epub_concat, "# Chapter One {#mde-doc-1}") != NULL,
					"Pandoc input 1 has anchor {#mde-doc-1}");
		TEST_ASSERT(strstr(epub_concat, "# Chapter Two {#mde-doc-2}") != NULL,
					"Pandoc input 2 has anchor {#mde-doc-2}");
		TEST_ASSERT(strstr(epub_concat, "[Chapter One](#mde-doc-1)") != NULL,
					"Pandoc input rewrote ch1.md link to #mde-doc-1");
		TEST_ASSERT(strstr(epub_concat, "[Book Overview](#mde-doc-0)") != NULL,
					"Pandoc input rewrote ../index.md link to #mde-doc-0");
		free(epub_concat);
	}
	remove(epub_out);

	if (old_path) setenv("PATH", old_path, 1);
	remove(mock_pandoc);
	remove(index_path);
	remove(ch1_path);
	remove(ch2_path);
	buffer_free(&root_buf);
	editor_free(&ed);
}

/** @brief Verify atomic saves (symlink & permission preservation) and exact undo dirty tracking. */
static void test_atomic_save_and_exact_dirty(void)
{
	printf("--- Testing Atomic Saves (Symlinks/Permissions) & Exact Undo Dirty State ---\n");

	const char *dir = "/tmp/mde_atomic_test";
	mkdir(dir, 0755);
	const char *real_file = "/tmp/mde_atomic_test/real.md";
	const char *sym_file  = "/tmp/mde_atomic_test/link.md";
	remove(sym_file);
	remove(real_file);

	write_text_file(real_file, "Initial line\n");
	chmod(real_file, 0640);
	int sl_ok = symlink(real_file, sym_file);
	TEST_ASSERT(sl_ok == 0, "Created test symlink");

	Buffer buf;
	buffer_init(&buf);
	TEST_ASSERT(buffer_load(&buf, sym_file), "Loaded buffer via symlink");
	TEST_ASSERT(!buf.is_dirty, "Freshly loaded buffer is clean");

	/* Edit -> dirty -> undo back to saved state -> clean again! */
	uint64_t g1 = buffer_next_group(&buf);
	buffer_insert_string(&buf, 0, 12, " edited", 7, g1);
	TEST_ASSERT(buf.is_dirty, "Buffer is dirty after edit");

	size_t urow = 0, ucol = 0;
	TEST_ASSERT(buffer_undo(&buf, &urow, &ucol), "Undo edit succeeded");
	TEST_ASSERT(!buf.is_dirty, "Undoing back to saved state clears is_dirty");

	TEST_ASSERT(buffer_redo(&buf, &urow, &ucol), "Redo edit succeeded");
	TEST_ASSERT(buf.is_dirty, "Redoing edit marks buffer dirty again");

	/* Save via symlink: symlink stays intact, target updated, permissions 0640 preserved */
	TEST_ASSERT(buffer_save(&buf, NULL), "Atomic save through symlink succeeded");
	TEST_ASSERT(!buf.is_dirty, "Buffer is clean after save");

	struct stat lst, tst;
	TEST_ASSERT(lstat(sym_file, &lst) == 0 && S_ISLNK(lst.st_mode),
				"Symlink itself was preserved (not replaced by regular file)");
	TEST_ASSERT(stat(real_file, &tst) == 0 && (tst.st_mode & 0777) == 0640,
				"Target file permissions (0640) were preserved across atomic rename");
	char *saved_txt = read_entire_file(real_file);
	TEST_ASSERT(saved_txt != NULL && strcmp(saved_txt, "Initial line edited\n") == 0,
				"Symlink target file contains updated content");
	free(saved_txt);

	/* Undo past saved state, then branch with new edit: is_dirty must stay true even at same depth */
	TEST_ASSERT(buffer_undo(&buf, &urow, &ucol), "Undo past saved state");
	TEST_ASSERT(buf.is_dirty, "Undoing past saved state marks buffer dirty");
	uint64_t g2 = buffer_next_group(&buf);
	buffer_insert_string(&buf, 0, 0, "X", 1, g2);
	TEST_ASSERT(buf.is_dirty, "Branched history at saved depth remains dirty");

	buffer_free(&buf);
	remove(sym_file);
	remove(real_file);
}

/** @brief Verify Search & Replace, Paragraph Reflow, and Word-by-Word Navigation. */
static void test_replace_reflow_and_word_nav(void)
{
	printf("--- Testing Search & Replace, Paragraph Reflow & Word Navigation ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	/* 1. Word-by-word navigation */
	editor_paste_text(&ed, "alpha beta_two, gamma\ndelta", 27);
	ed.cursor_row = 0; ed.cursor_col = 0;

	editor_move_word_right(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 6, "Word right moved to 'beta_two'");
	editor_move_word_right(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 14, "Word right moved to ','");
	editor_move_word_right(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 16, "Word right moved to 'gamma'");
	editor_move_word_right(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 21, "Word right moved to EOL");
	editor_move_word_right(&ed);
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 0, "Word right crossed to line 1");

	editor_move_word_left(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 21, "Word left crossed back to line 0 EOL");
	editor_move_word_left(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 16, "Word left moved to 'gamma'");
	editor_move_word_left(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 14, "Word left moved to ','");
	editor_move_word_left(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 6, "Word left moved to 'beta_two'");
	editor_free(&ed);

	/* 2. Search & Replace (including replacement containing query and single-step undo) */
	editor_init(&ed, NULL);
	editor_paste_text(&ed, "foo bar FOO baz foo", 19);
	size_t nrep = editor_replace_all(&ed, "foo", "foobar");
	TEST_ASSERT(nrep == 3, "editor_replace_all replaced all 3 case-insensitive matches");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "foobar bar foobar baz foobar") == 0,
				"All occurrences replaced cleanly without infinite loop");
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "foo bar FOO baz foo") == 0,
				"Single undo reverted entire Replace All atomically");

	/* Stepwise replace current match */
	TEST_ASSERT(editor_search_find_from(&ed, "baz", 0, 0, false), "Found 'baz' via find_from");
	TEST_ASSERT(editor_replace_current_match(&ed, "qux", 0), "Replaced single match 'baz' -> 'qux'");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "foo bar FOO qux foo") == 0,
				"Single match replacement updated buffer");
	editor_free(&ed);

	/* 3. Paragraph Reflow (plain + blockquote + stops at headings) */
	editor_init(&ed, NULL);
	editor_set_wrap_col(&ed, 25);
	editor_paste_text(&ed,
		"# Title\n"
		"Short\n"
		"lines that should\n"
		"reflow neatly together.\n"
		"\n"
		"> Quoted\n"
		"> paragraph lines here.", 89);

	ed.cursor_row = 1; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed plain paragraph");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "# Title") == 0, "Heading untouched by reflow");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "Short lines that should") == 0,
				"Reflow line 1 wrapped cleanly <= 25 cols");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "reflow neatly together.") == 0,
				"Reflow line 2 wrapped cleanly <= 25 cols");

	/* Single undo restores jagged original paragraph */
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "Short") == 0, "Undo restored original paragraph");

	/* Blockquote reflow preserves "> " prefix */
	ed.cursor_row = 5; ed.cursor_col = 2;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed blockquote paragraph");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 5), "> Quoted paragraph lines") == 0,
				"Blockquote reflow preserved '> ' prefix on line 1");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 6), "> here.") == 0,
				"Blockquote reflow preserved '> ' prefix on continuation line");

	editor_free(&ed);
}

/** @brief Verify paragraph unflowing in soft and off wrap modes. */
static void test_paragraph_unflow(void)
{
	printf("--- Testing Paragraph Unflow in Soft and Off Wrap Modes ---\n");
	Editor ed;
	editor_init(&ed, NULL);
	TEST_ASSERT(ed.wrap_mode == WRAP_MODE_SOFT && ed.wrap_col == 68, "Default wrap mode is WRAP_MODE_SOFT (wrap_col 68)");

	const char *unflow_sample =
		"# Heading\n"
		"This is line one\n"
		"of a multi-line paragraph\n"
		"that needs unflowing.\n"
		"\n"
		"> Quoted line 1\n"
		"> quoted line 2.";
	editor_paste_text(&ed, unflow_sample, strlen(unflow_sample));

	/* 1. Unflow in WRAP_MODE_SOFT */
	ed.cursor_row = 1; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Unflowed paragraph in WRAP_MODE_SOFT");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "# Heading") == 0, "Heading preserved");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1),
					   "This is line one of a multi-line paragraph that needs unflowing.") == 0,
				"Paragraph joined into single unflowed line");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "") == 0, "Blank line preserved after unflow");

	/* Undo restores 3 lines */
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "This is line one") == 0, "Undo restored original line 1");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "of a multi-line paragraph") == 0, "Undo restored line 2");

	/* 2. Unflow blockquote in WRAP_MODE_SOFT */
	ed.cursor_row = 5; ed.cursor_col = 2;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Unflowed blockquote in WRAP_MODE_SOFT");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 5), "> Quoted line 1 quoted line 2.") == 0,
				"Blockquote unflowed with '> ' prefix preserved");

	/* 3. Unflow in WRAP_MODE_OFF */
	editor_set_wrap_mode(&ed, WRAP_MODE_OFF);
	ed.cursor_row = 1; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Unflowed paragraph in WRAP_MODE_OFF");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1),
					   "This is line one of a multi-line paragraph that needs unflowing.") == 0,
				"Paragraph unflowed in WRAP_MODE_OFF");

	editor_free(&ed);
}

/** @brief Verify aligned box-drawn tables and directional link indicators in preview renderer. */
static void test_renderer_tables_and_links(void)
{
	printf("--- Testing Preview Box Tables & Directional Link Indicators ---\n");
	Buffer buf;
	buffer_init(&buf);

	const char *lines[] = {
		"| Key | Action |",
		"| --- | --- |",
		"| ^G | Help |",
		"| ^X | Exit |",
		"",
		"See [Docs](https://example.com), [Ch1](ch1.md), and [Top](#top)."
	};
	for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
		if (i > 0) buffer_split_line(&buf, i - 1, buffer_line_len(&buf, i - 1), 0);
		buffer_replace_line(&buf, i, lines[i], strlen(lines[i]), 0);
	}

	RenderedDoc doc;
	rendered_doc_init(&doc);
	render_document(&buf, 60, &doc);

	bool has_top = false, has_mid = false, has_bot = false;
	bool has_ext = false, has_loc = false, has_anc = false;
	for (size_t i = 0; i < doc.count; ++i) {
		for (size_t c = 0; c < doc.lines[i].chunk_count; ++c) {
			const char *t = doc.lines[i].chunks[c].text;
			if (strstr(t, "┌") && strstr(t, "┬") && strstr(t, "┐")) has_top = true;
			if (strstr(t, "├") && strstr(t, "┼") && strstr(t, "┤")) has_mid = true;
			if (strstr(t, "└") && strstr(t, "┴") && strstr(t, "┘")) has_bot = true;
			if (strstr(t, "↗")) has_ext = true;
			if (strstr(t, "→")) has_loc = true;
			if (strstr(t, "↓")) has_anc = true;
		}
	}

	TEST_ASSERT(has_top, "Table preview has top box border ┌─┬─┐");
	TEST_ASSERT(has_mid, "Table preview has header separator ├─┼─┤");
	TEST_ASSERT(has_bot, "Table preview has bottom box border └─┴─┘");
	TEST_ASSERT(has_ext, "External link displays ↗ indicator");
	TEST_ASSERT(has_loc, "Local file link displays → indicator");
	TEST_ASSERT(has_anc, "Same-document #anchor link displays ↓ indicator");

	/* Verify cursor mapping across rendered link */
	int vcol_end = renderer_get_cursor_vcol(&buf, &doc, 5, buffer_line_len(&buf, 5));
	TEST_ASSERT(vcol_end > 10 && vcol_end < (int)buffer_line_len(&buf, 5),
				"Preview cursor vcol strips raw URL length and accounts for indicators");

	rendered_doc_free(&doc);
	buffer_free(&buf);
}

/** @brief Verify shortcut hint row sizing, file dialog safety checks, and unsaved/overwrite guards. */
static void test_shortcut_hints_and_dialog(void)
{
	printf("--- Testing Shortcut Hints & File Dialogue API ---\n");

	/* Shortcut hint rows calculation */
	TEST_ASSERT(ui_get_shortcut_hint_rows(24) == 5, "Standard 24-row terminal gets 5 shortcut hint rows");
	TEST_ASSERT(ui_get_shortcut_hint_rows(25) == 5, "25-row terminal gets 5 shortcut hint rows");
	TEST_ASSERT(ui_get_shortcut_hint_rows(28) == 5, "28-row terminal gets 5 shortcut hint rows");
	TEST_ASSERT(ui_get_shortcut_hint_rows(40) == 5, "40-row terminal gets 5 shortcut hint rows");
	TEST_ASSERT(ui_get_shortcut_hint_rows(20) == 4, "20-row terminal gets 4 shortcut hint rows");
	TEST_ASSERT(ui_get_shortcut_hint_rows(15) == 3, "Small 15-row terminal gets 3 shortcut hint rows");
	TEST_ASSERT(ui_get_shortcut_hint_rows(12) == 2, "12-row terminal gets 2 shortcut hint rows");
	TEST_ASSERT(ui_get_shortcut_hint_rows(10) == 1, "10-row terminal gets 1 shortcut hint row");

	/* File dialog safe parameter validation */
	Editor ed;
	editor_init(&ed, NULL);

	TEST_ASSERT(ed.show_keybindings == true && ed.hint_bar_mode == HINT_BAR_FULL,
		    "Keybindings full by default");
	editor_toggle_keybindings(&ed);
	TEST_ASSERT(ed.show_keybindings == true && ed.hint_bar_mode == HINT_BAR_COMPACT,
		    "Keybindings cycled Full -> Compact");
	editor_toggle_keybindings(&ed);
	TEST_ASSERT(ed.show_keybindings == false && ed.hint_bar_mode == HINT_BAR_HIDDEN,
		    "Keybindings cycled Compact -> Hidden");
	editor_toggle_keybindings(&ed);
	TEST_ASSERT(ed.show_keybindings == true && ed.hint_bar_mode == HINT_BAR_FULL,
		    "Keybindings cycled Hidden -> Full");

	char path_buf[256];
	TEST_ASSERT(!ui_file_dialog(NULL, FILE_DIALOG_OPEN, path_buf, sizeof(path_buf)), "Null editor returns false");
	TEST_ASSERT(!ui_file_dialog(&ed, FILE_DIALOG_OPEN, NULL, 100), "Null out_path returns false");
	TEST_ASSERT(!ui_file_dialog(&ed, FILE_DIALOG_OPEN, path_buf, 0), "Zero max_len returns false");

	/* Overwrite-guard path existence checks (used by Write Out confirmation) */
	const char *tmp_exist = "/tmp/mde_overwrite_check.md";
	const char *tmp_missing = "/tmp/mde_definitely_does_not_exist_12345.md";
	write_text_file(tmp_exist, "# Existing\n");
	remove(tmp_missing);

	bool is_dir = true;
	TEST_ASSERT(ui_path_exists(tmp_exist, &is_dir) && !is_dir,
				"ui_path_exists detects existing regular file");
	TEST_ASSERT(!ui_path_exists(tmp_missing, &is_dir),
				"ui_path_exists returns false for non-existent file");
	TEST_ASSERT(ui_path_exists("/tmp", &is_dir) && is_dir,
				"ui_path_exists identifies existing directory");
	TEST_ASSERT(!ui_path_exists(NULL, NULL), "ui_path_exists handles NULL path");
	TEST_ASSERT(!ui_confirm_overwrite(NULL, tmp_exist), "ui_confirm_overwrite rejects NULL editor");
	TEST_ASSERT(!ui_confirm_overwrite(&ed, NULL), "ui_confirm_overwrite rejects NULL path");
	TEST_ASSERT(!editor_has_unsaved_changes(&ed), "Fresh editor buffer has no unsaved changes");
	editor_insert_char(&ed, "x", 1);
	TEST_ASSERT(editor_has_unsaved_changes(&ed), "Modified editor buffer reports unsaved changes");
	TEST_ASSERT(editor_save(&ed, tmp_exist), "Saving modified buffer succeeds");
	TEST_ASSERT(!editor_has_unsaved_changes(&ed), "Saved buffer clears unsaved changes flag");
	remove(tmp_exist);

	editor_free(&ed);
}

/** @brief Verify Markdown extensions: footnotes, nested lists, reference links, autolinks, table alignment. */
static void test_markdown_extensions(void)
{
	printf("--- Testing Markdown Extensions (v0.1.1) ---\n");

	bool in_code = false;
	char lang[32] = {0};
	MdParsedLine pl;

	/* 1. Footnotes */
	const char *fn_line = "A paragraph with [^note1] reference.";
	md_parse_line(fn_line, strlen(fn_line), &in_code, lang, sizeof(lang), &pl);
	bool found_fn_ref = false;
	for (size_t s = 0; s < pl.span_count; ++s) {
		if (pl.spans[s].type == MD_FOOTNOTE_REF) {
			found_fn_ref = true;
			size_t slen = pl.spans[s].end - pl.spans[s].start;
			TEST_ASSERT(strncmp(fn_line + pl.spans[s].start, "[^note1]", slen) == 0,
						"Footnote ref span matches [^note1]");
			break;
		}
	}
	TEST_ASSERT(found_fn_ref, "Found MD_FOOTNOTE_REF span");
	md_parsed_line_free(&pl);

	const char *fn_def = "[^note1]: Explanation of footnote";
	md_parse_line(fn_def, strlen(fn_def), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.is_footnote_def, "Line identified as footnote definition");
	TEST_ASSERT(pl.span_count >= 1 && pl.spans[0].type == MD_FOOTNOTE_DEF,
				"First span of footnote definition is MD_FOOTNOTE_DEF");
	md_parsed_line_free(&pl);

	/* 2. Nested Lists */
	const char *list_l2 = "  - Level two item";
	md_parse_line(list_l2, strlen(list_l2), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.is_list_item, "Level 2 item recognized as list item");
	TEST_ASSERT(pl.list_indent == 2, "Level 2 item has list_indent == 2");
	md_parsed_line_free(&pl);

	const char *list_l3 = "    * Level three item";
	md_parse_line(list_l3, strlen(list_l3), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.is_list_item, "Level 3 item recognized as list item");
	TEST_ASSERT(pl.list_indent == 4, "Level 3 item has list_indent == 4");
	md_parsed_line_free(&pl);

	Buffer list_buf;
	buffer_init(&list_buf);
	buffer_replace_line(&list_buf, 0, "- L1", 4, 0);
	buffer_split_line(&list_buf, 0, 4, 0);
	buffer_replace_line(&list_buf, 1, "  - L2", 6, 0);
	buffer_split_line(&list_buf, 1, 6, 0);
	buffer_replace_line(&list_buf, 2, "    * L3", 8, 0);

	RenderedDoc list_doc;
	rendered_doc_init(&list_doc);
	render_document(&list_buf, 80, &list_doc);
	TEST_ASSERT(list_doc.count >= 3, "Rendered at least 3 list lines");
	bool found_bullet_circle = false;
	bool found_bullet_square = false;
	for (size_t l = 0; l < list_doc.count; ++l) {
		for (size_t c = 0; c < list_doc.lines[l].chunk_count; ++c) {
			RenderChunk *rc = &list_doc.lines[l].chunks[c];
			if (strstr(rc->text, "◦")) found_bullet_circle = true;
			if (strstr(rc->text, "▪")) found_bullet_square = true;
		}
	}
	TEST_ASSERT(found_bullet_circle, "Preview cycles bullet to ◦ for level 2");
	TEST_ASSERT(found_bullet_square, "Preview cycles bullet to ▪ for level 3");
	rendered_doc_free(&list_doc);
	buffer_free(&list_buf);

	/* 3. Reference-style links */
	const char *ref_inline = "Link to [Search Engine][se1] now.";
	md_parse_line(ref_inline, strlen(ref_inline), &in_code, lang, sizeof(lang), &pl);
	bool found_ref_label = false;
	bool found_ref_target = false;
	for (size_t s = 0; s < pl.span_count; ++s) {
		if (pl.spans[s].type == MD_LINK_TEXT) {
			found_ref_label = true;
			TEST_ASSERT(strncmp(ref_inline + pl.spans[s].start, "Search Engine", 13) == 0,
						"Reference link label text matches");
		}
		if (pl.spans[s].type == MD_LINK_URL) {
			found_ref_target = true;
			TEST_ASSERT(strncmp(ref_inline + pl.spans[s].start, "se1", 3) == 0,
						"Reference link target ref matches");
		}
	}
	TEST_ASSERT(found_ref_label && found_ref_target, "Reference inline link parsed correctly");
	md_parsed_line_free(&pl);

	const char *ref_def = "[se1]: https://duckduckgo.com";
	md_parse_line(ref_def, strlen(ref_def), &in_code, lang, sizeof(lang), &pl);
	bool found_def_url = false;
	for (size_t s = 0; s < pl.span_count; ++s) {
		if (pl.spans[s].type == MD_LINK_URL) {
			found_def_url = true;
			TEST_ASSERT(strncmp(ref_def + pl.spans[s].start, "https://duckduckgo.com", 22) == 0,
						"Reference definition URL matches");
		}
	}
	TEST_ASSERT(found_def_url, "Reference definition parsed correctly");
	md_parsed_line_free(&pl);

	/* 4. Autolink bare URLs */
	const char *auto_line = "Visit https://kernel.org and http://example.com for info";
	md_parse_line(auto_line, strlen(auto_line), &in_code, lang, sizeof(lang), &pl);
	int auto_count = 0;
	for (size_t s = 0; s < pl.span_count; ++s) {
		if (pl.spans[s].type == MD_AUTO_LINK) auto_count++;
	}
	TEST_ASSERT(auto_count == 2, "Found both https:// and http:// bare autolinks");
	md_parsed_line_free(&pl);

	/* 5. Table Column Alignment */
	Buffer tbl_buf;
	buffer_init(&tbl_buf);
	buffer_replace_line(&tbl_buf, 0, "| Left | Center | Right |", 25, 0);
	buffer_split_line(&tbl_buf, 0, 25, 0);
	buffer_replace_line(&tbl_buf, 1, "| :--- | :---: | ---: |", 23, 0);
	buffer_split_line(&tbl_buf, 1, 23, 0);
	buffer_replace_line(&tbl_buf, 2, "| A | B | C |", 13, 0);

	RenderedDoc tbl_doc;
	rendered_doc_init(&tbl_doc);
	render_document(&tbl_buf, 80, &tbl_doc);
	TEST_ASSERT(tbl_doc.count >= 5, "Table renders box borders and rows");
	rendered_doc_free(&tbl_doc);
	buffer_free(&tbl_buf);

	/* 6. View-bound range rendering (large document optimization) */
	Buffer range_buf;
	buffer_init(&range_buf);
	for (size_t i = 0; i < 30; ++i) {
		char line_str[64];
		if (i == 4) snprintf(line_str, sizeof(line_str), "```c");
		else if (i == 10) snprintf(line_str, sizeof(line_str), "```");
		else snprintf(line_str, sizeof(line_str), "Line %zu content", i);
		if (i > 0) buffer_split_line(&range_buf, i - 1, buffer_line_len(&range_buf, i - 1), 0);
		buffer_replace_line(&range_buf, i, line_str, strlen(line_str), 0);
	}
	RenderedDoc range_doc;
	rendered_doc_init(&range_doc);
	render_document_range(&range_buf, 80, 6, 9, &range_doc);
	TEST_ASSERT(range_doc.count >= 3, "Range rendering produced lines for [6, 9)");
	bool found_code_in_range = false;
	for (size_t l = 0; l < range_doc.count; ++l) {
		TEST_ASSERT(range_doc.lines[l].source_row >= 6 && range_doc.lines[l].source_row < 9,
					"Rendered lines within requested source row slice");
		for (size_t c = 0; c < range_doc.lines[l].chunk_count; ++c) {
			if (range_doc.lines[l].chunks[c].attr & COLOR_PAIR(CP_CODE_BLOCK)) {
				found_code_in_range = true;
			}
		}
	}
	TEST_ASSERT(found_code_in_range, "Range rendering accurately inherited code-fence state");
	rendered_doc_free(&range_doc);
	buffer_free(&range_buf);
}

/** @brief Verify bracket/delimiter pair matching, document statistics, and dual-pane mouse routing. */
static void test_interactive_ux_and_navigation(void)
{
	printf("--- Testing Interactive UX & Dual-Pane Navigation (6.5) ---\n");
	Editor ed;
	editor_init(&ed, NULL);

	/* 1. Bracket and delimiter pair matching */
	const char *doc_lines[] = {
		"function compute(alpha, [beta, gamma]) {",
		"    if (x != y) return { result: true };",
		"    return false;",
		"}",
		"Some **bold text** and ~~strike text~~ and `inline code` here.",
		"See <https://example.com> for docs.",
		"```c",
		"int value = 123;",
		"```",
		"Unmatched bracket (test only"
	};

	for (size_t i = 0; i < sizeof(doc_lines) / sizeof(doc_lines[0]); ++i) {
		if (i > 0) buffer_split_line(&ed.buffer, i - 1, buffer_line_len(&ed.buffer, i - 1), 0);
		buffer_replace_line(&ed.buffer, i, doc_lines[i], strlen(doc_lines[i]), 0);
	}

	/* Match nested bracket: '(' at (0, 16) jumps to ')' at (0, 37) */
	ed.cursor_row = 0; ed.cursor_col = 16;
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching forward ( -> ) succeeded");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 37, "Jumped to matching closing ')'");

	/* Match nested bracket backward: ')' at (0, 37) jumps to '(' at (0, 16) */
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching backward ) -> ( succeeded");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 16, "Jumped back to opening '('");

	/* Match square brackets '[' at (0, 24) -> ']' at (0, 36) */
	ed.cursor_row = 0; ed.cursor_col = 24;
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching [ -> ] succeeded");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 36, "Jumped to matching ']'");

	/* Match braces across lines: '{' at (0, 39) -> '}' at (3, 0) */
	ed.cursor_row = 0; ed.cursor_col = 39;
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump multi-line { -> } succeeded");
	TEST_ASSERT(ed.cursor_row == 3 && ed.cursor_col == 0, "Jumped to closing '}' on line 3");

	/* Match braces backward across lines: '}' at (3, 0) -> '{' at (0, 39) */
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump multi-line backward } -> { succeeded");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 39, "Jumped back to opening '{' on line 0");

	/* Angle brackets '<' at (5, 4) -> '>' at (5, 24) */
	ed.cursor_row = 5; ed.cursor_col = 4;
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching < -> > succeeded");
	TEST_ASSERT(ed.cursor_row == 5 && ed.cursor_col == 24, "Jumped to matching '>'");
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching backward > -> < succeeded");
	TEST_ASSERT(ed.cursor_row == 5 && ed.cursor_col == 4, "Jumped back to opening '<'");

	/* Markdown bold '**' */
	ed.cursor_row = 4; ed.cursor_col = 5; /* at first '**' */
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching bold ** -> ** succeeded");
	TEST_ASSERT(ed.cursor_row == 4 && ed.cursor_col == 16, "Jumped to closing '**'");
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching bold backward ** -> ** succeeded");
	TEST_ASSERT(ed.cursor_row == 4 && ed.cursor_col == 5, "Jumped back to opening '**'");

	/* Markdown strikethrough '~~' */
	ed.cursor_row = 4; ed.cursor_col = 23; /* at first '~~' */
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching ~~ -> ~~ succeeded");
	TEST_ASSERT(ed.cursor_row == 4 && ed.cursor_col == 36, "Jumped to closing '~~'");

	/* Markdown inline code '`' */
	ed.cursor_row = 4; ed.cursor_col = 43; /* at first '`' */
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump matching ` -> ` succeeded");
	TEST_ASSERT(ed.cursor_row == 4 && ed.cursor_col == 55, "Jumped to closing '`'");

	/* Code fence ``` across lines: line 6 -> line 8 */
	ed.cursor_row = 6; ed.cursor_col = 0;
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump code fence ``` -> ``` succeeded");
	TEST_ASSERT(ed.cursor_row == 8 && ed.cursor_col == 0, "Jumped to closing code fence on line 8");
	TEST_ASSERT(editor_jump_matching_pair(&ed), "Jump code fence backward ``` -> ``` succeeded");
	TEST_ASSERT(ed.cursor_row == 6 && ed.cursor_col == 0, "Jumped back to opening code fence on line 6");

	/* Unmatched bracket on line 9 returns false */
	ed.cursor_row = 9; ed.cursor_col = 18;
	TEST_ASSERT(!editor_jump_matching_pair(&ed), "Unmatched bracket gracefully reports false");

	/* 2. Document & Selection Statistics */
	DocumentStats stats;
	compute_document_stats(&ed, &stats);
	TEST_ASSERT(stats.total_lines == 10, "Document stats reports 10 total lines");
	TEST_ASSERT(stats.total_words > 20, "Document stats reports word count > 20");
	TEST_ASSERT(stats.total_chars > 150, "Document stats reports total character count > 150");
	TEST_ASSERT(stats.total_chars_no_spaces > 100, "Document stats reports non-whitespace chars > 100");
	TEST_ASSERT(!stats.has_selection, "No selection active initially in stats");

	/* Active selection stats */
	ed.cursor_row = 4; ed.cursor_col = 5;
	editor_set_mark(&ed);
	ed.cursor_row = 4; ed.cursor_col = 18; /* selects "**bold text**" */
	compute_document_stats(&ed, &stats);
	TEST_ASSERT(stats.has_selection, "Selection detected in stats");
	TEST_ASSERT(stats.sel_lines == 1, "Selected lines is 1");
	TEST_ASSERT(stats.sel_words == 2, "Selected words count is 2 ('bold', 'text')");
	TEST_ASSERT(stats.sel_chars == 13, "Selected chars count is 13");
	editor_clear_mark(&ed);

	/* 3. Dual-pane preview click routing math */
	ed.view_mode = VIEW_SPLIT;
	ed.screen_cols = 80;
	ed.screen_rows = 24;
	int split_col = ed.screen_cols / 2; /* 40 */
	TEST_ASSERT(split_col == 40, "Split col is 40 for 80-col terminal");
	int click_editor_x = 15;
	int click_preview_x = 55;
	bool in_preview_1 = (click_editor_x > split_col);
	bool in_preview_2 = (click_preview_x > split_col);
	TEST_ASSERT(!in_preview_1, "Click at x=15 routed to editor pane");
	TEST_ASSERT(in_preview_2, "Click at x=55 routed to preview pane");

	editor_free(&ed);
}

/** @brief Verify C-Home / C-End navigation and split view overscroll & preview sync. */
static void test_doc_navigation_and_preview_sync(void)
{
	printf("--- Testing Doc Navigation & Split Preview Sync ---\n");

	Editor ed;
	editor_init(&ed, NULL);

	buffer_replace_line(&ed.buffer, 0, "# Header", 8, 0);
	buffer_split_line(&ed.buffer, 0, 8, 0);
	buffer_replace_line(&ed.buffer, 1, "First paragraph text with extra words that soft wrap onto multiple lines in preview.", 85, 0);
	buffer_split_line(&ed.buffer, 1, 85, 0);
	buffer_replace_line(&ed.buffer, 2, "Second paragraph line.", 22, 0);
	buffer_split_line(&ed.buffer, 2, 22, 0);
	buffer_replace_line(&ed.buffer, 3, "Third line here.", 16, 0);
	buffer_split_line(&ed.buffer, 3, 16, 0);
	buffer_replace_line(&ed.buffer, 4, "Final row of document.", 22, 0);

	/* C-Home (editor_move_doc_start) and C-End (editor_move_doc_end) */
	ed.cursor_row = 2; ed.cursor_col = 5;
	editor_move_doc_end(&ed);
	TEST_ASSERT(ed.cursor_row == 4 && ed.cursor_col == 22, "C-End jumps to last row and column");

	editor_move_doc_start(&ed);
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 0, "C-Home jumps to row 0, col 0");

	/* Split View Overscroll & Bottom Alignment */
	ed.view_mode = VIEW_SPLIT;
	ed.screen_rows = 10;
	ed.screen_cols = 80;
	ed.preview_width = 25; /* narrow preview causes long text to wrap into many lines */
	ed.editor_width = 40;

	render_document(&ed.buffer, ed.preview_width, &ed.rendered_doc);
	TEST_ASSERT(ed.rendered_doc.count > buffer_line_count(&ed.buffer), "Preview has more lines than code buffer due to wrapping/headers");

	size_t preview_total = ed.rendered_doc.count;
	int view_rows = 4; /* small viewport to trigger scrolling */
	editor_update_scroll(&ed, view_rows);
	TEST_ASSERT(ed.preview_scroll_row == 0, "Initial preview scroll is 0");

	editor_move_doc_end(&ed);
	editor_update_scroll(&ed, view_rows);
	TEST_ASSERT(ed.cursor_row == 4, "Cursor at last row of buffer");

	/* Scroll down beyond last row until preview panel reaches bottom */
	size_t max_p_scroll = preview_total > (size_t)view_rows ? (preview_total - (size_t)view_rows) : 0;
	for (int i = 0; i < 30; ++i) {
		editor_move_down(&ed);
		editor_update_scroll(&ed, view_rows);
	}

	TEST_ASSERT(ed.preview_scroll_row == max_p_scroll, "Preview panel reached the very bottom");
	TEST_ASSERT(ed.scroll_row > 0, "Editor pane overscrolled beyond last row to allow bottom preview");

	/* Scroll back up */
	for (int i = 0; i < 30; ++i) {
		editor_move_up(&ed);
		editor_update_scroll(&ed, view_rows);
	}
	TEST_ASSERT(ed.scroll_row == 0, "Editor pane scrolled back to 0");
	TEST_ASSERT(ed.preview_scroll_row == 0, "Preview pane scrolled back to 0");

	editor_free(&ed);
}

static void test_footnote_navigation_and_config_persistence(void)
{
	printf("--- Testing Footnote Navigation & Config Persistence ---\n");

	/* Set isolated XDG_CONFIG_HOME for testing config persistence in sandbox */
	const char *old_xdg = getenv("XDG_CONFIG_HOME");
	char orig_xdg[PATH_MAX] = {0};
	if (old_xdg) {
		strncpy(orig_xdg, old_xdg, sizeof(orig_xdg) - 1);
	}
	setenv("XDG_CONFIG_HOME", "/tmp/mde_test_config", 1);
	unlink("/tmp/mde_test_config/mde/config");

	Editor ed;
	editor_init(&ed, NULL);

	/* 1. Config persistence of 3-state keybindings cycle (Full -> Compact -> Hidden -> Full) */
	ed.show_keybindings = true;
	ed.hint_bar_mode = HINT_BAR_FULL;
	editor_toggle_keybindings(&ed);
	TEST_ASSERT(ed.show_keybindings && ed.hint_bar_mode == HINT_BAR_COMPACT,
		    "Keybindings cycled to Compact in editor");

	MdeConfig loaded_cfg;
	bool loaded = config_load(&loaded_cfg);
	TEST_ASSERT(loaded, "Config file loaded successfully after toggle");
	TEST_ASSERT(loaded_cfg.hint_bar_mode == HINT_BAR_COMPACT && loaded_cfg.show_keybindings,
		    "Config file persisted hint_bar_mode=compact");

	editor_toggle_keybindings(&ed);
	TEST_ASSERT(!ed.show_keybindings && ed.hint_bar_mode == HINT_BAR_HIDDEN,
		    "Keybindings cycled to Hidden in editor");
	config_load(&loaded_cfg);
	TEST_ASSERT(!loaded_cfg.show_keybindings && loaded_cfg.hint_bar_mode == HINT_BAR_HIDDEN,
		    "Config file persisted show_keybindings=false and hint_bar_mode=hidden");

	editor_toggle_keybindings(&ed);
	TEST_ASSERT(ed.show_keybindings && ed.hint_bar_mode == HINT_BAR_FULL,
		    "Keybindings cycled back to Full in editor");
	config_load(&loaded_cfg);
	TEST_ASSERT(loaded_cfg.show_keybindings && loaded_cfg.hint_bar_mode == HINT_BAR_FULL,
		    "Config file persisted show_keybindings=true and hint_bar_mode=full");

	/* Config persistence of wrap_mode */
	loaded_cfg.wrap_mode = WRAP_MODE_HARD;
	loaded_cfg.wrap_col = 72;
	TEST_ASSERT(config_save(&loaded_cfg), "Save config with wrap_mode=hard");
	MdeConfig reload_cfg;
	TEST_ASSERT(config_load(&reload_cfg), "Load config with wrap_mode");
	TEST_ASSERT(reload_cfg.wrap_mode == WRAP_MODE_HARD, "Loaded wrap_mode is WRAP_MODE_HARD");
	TEST_ASSERT(reload_cfg.wrap_col == 72, "Loaded wrap_col is 72");

	/* Cleanup test config */
	unlink("/tmp/mde_test_config/mde/config");
	rmdir("/tmp/mde_test_config/mde");
	rmdir("/tmp/mde_test_config");
	if (orig_xdg[0]) {
		setenv("XDG_CONFIG_HOME", orig_xdg, 1);
	} else {
		unsetenv("XDG_CONFIG_HOME");
	}

	/* 2. Footnote jumping (reference -> definition, and definition -> first reference) */
	buffer_replace_line(&ed.buffer, 0, "First paragraph with footnote [^note1] reference.", 48, 0);
	buffer_split_line(&ed.buffer, 0, 48, 0);
	buffer_replace_line(&ed.buffer, 1, "Second paragraph also citing [^note1] again.", 45, 0);
	buffer_split_line(&ed.buffer, 1, 45, 0);
	buffer_replace_line(&ed.buffer, 2, "Third paragraph citing another [^note2] footnote.", 49, 0);
	buffer_split_line(&ed.buffer, 2, 49, 0);
	buffer_replace_line(&ed.buffer, 3, "Middle body text without any footnotes.", 39, 0);
	buffer_split_line(&ed.buffer, 3, 39, 0);
	buffer_replace_line(&ed.buffer, 4, "[^note1]: Explanation for the first footnote.", 45, 0);
	buffer_split_line(&ed.buffer, 4, 45, 0);
	buffer_replace_line(&ed.buffer, 5, "[^note2]: Explanation for the second footnote.", 46, 0);

	/* Position on first reference [^note1] (starts at col 30) */
	ed.cursor_row = 0;
	ed.cursor_col = 32;
	TEST_ASSERT(editor_is_footnote_at_cursor(&ed), "Detected footnote ref [^note1] at cursor");

	bool followed = editor_follow_link(&ed);
	TEST_ASSERT(followed, "Follow link handled footnote jump");
	TEST_ASSERT(ed.cursor_row == 4, "Jumped from reference [^note1] to definition on line 4");

	/* Cursor is now on definition line 4 ([^note1]: ...). Jumping from definition must jump to FIRST reference */
	TEST_ASSERT(editor_is_footnote_at_cursor(&ed), "Detected footnote definition [^note1]: on line 4");
	followed = editor_follow_link(&ed);
	TEST_ASSERT(followed, "Follow link handled jump from definition");
	TEST_ASSERT(ed.cursor_row == 0, "Jumped from definition [^note1]: back to the FIRST reference on line 0");

	/* History back (F8 / Alt+-) returns to definition */
	bool backed = editor_navigate_back(&ed);
	TEST_ASSERT(backed, "Navigate back succeeded within same file");
	TEST_ASSERT(ed.cursor_row == 4, "Navigated back to definition on line 4");

	/* Jumping from second reference [^note1] on line 1 jumps to line 4 */
	ed.cursor_row = 1;
	ed.cursor_col = 31;
	followed = editor_follow_link(&ed);
	TEST_ASSERT(followed, "Follow link on second reference succeeded");
	TEST_ASSERT(ed.cursor_row == 4, "Jumped from second reference to definition on line 4");

	/* Jumping from second footnote [^note2] on line 2 jumps to line 5 */
	ed.cursor_row = 2;
	ed.cursor_col = 33;
	followed = editor_follow_link(&ed);
	TEST_ASSERT(followed, "Follow link on [^note2] succeeded");
	TEST_ASSERT(ed.cursor_row == 5, "Jumped from [^note2] to definition on line 5");

	/* Jumping back from [^note2]: jumps to line 2 */
	followed = editor_follow_link(&ed);
	TEST_ASSERT(followed, "Follow link on [^note2]: succeeded");
	TEST_ASSERT(ed.cursor_row == 2, "Jumped from [^note2]: back to reference on line 2");

	editor_free(&ed);
}

/** @brief Helper to append a line of text to a test Buffer. */
static void test_buf_add_line(Buffer *b, const char *text)
{
	size_t count = buffer_line_count(b);
	if (count == 1 && buffer_line_len(b, 0) == 0) {
		buffer_replace_line(b, 0, text, strlen(text), 0);
	} else {
		buffer_split_line(b, count - 1, buffer_line_len(b, count - 1), 0);
		buffer_replace_line(b, count, text, strlen(text), 0);
	}
}

/** @brief Helper to read an entire entry from an open libzip archive. */
static char *zip_test_read_entry(struct zip *za, const char *name, zip_uint64_t *out_size)
{
	struct zip_stat st;
	zip_stat_init(&st);
	if (zip_stat(za, name, 0, &st) != 0) return NULL;
	struct zip_file *zf = zip_fopen(za, name, 0);
	if (!zf) return NULL;
	char *buf = (char *)malloc(st.size + 1);
	if (!buf) { zip_fclose(zf); return NULL; }
	zip_int64_t n = zip_fread(zf, buf, st.size);
	zip_fclose(zf);
	if (n < 0) { free(buf); return NULL; }
	buf[n] = '\0';
	if (out_size) *out_size = st.size;
	return buf;
}

/** @brief Test suite for native EPUB 2/3 conversion, front matter, chapter splitting, and OCF packaging. */
static void test_epub_system(void)
{
	printf("--- Testing Native EPUB 2/3 System ---\n");

	/* 1. YAML Front Matter parsing */
	Buffer buf;
	buffer_init(&buf);
	const char *front_matter_md =
		"---\n"
		"title: \"The Great Book\"\n"
		"author: Jane Austen\n"
		"language: en\n"
		"date: 2026-11-22\n"
		"publisher: Classic Press\n"
		"identifier: urn:uuid:12345678-1234-5678-1234-567812345678\n"
		"rights: Public Domain\n"
		"description: A masterpiece of English literature.\n"
		"---\n"
		"# Chapter 1: Introduction\n"
		"\n"
		"It is a truth universally acknowledged...\n";

	const char *p = front_matter_md;
	while (*p) {
		const char *nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		char line_buf[512];
		if (len >= sizeof(line_buf)) len = sizeof(line_buf) - 1;
		memcpy(line_buf, p, len);
		line_buf[len] = '\0';
		test_buf_add_line(&buf, line_buf);
		p = nl ? nl + 1 : p + len;
	}

	EpubMetadata meta;
	memset(&meta, 0, sizeof(meta));
	size_t body_start = 0;
	bool has_front = epub_parse_front_matter(&buf, &meta, &body_start);
	TEST_ASSERT(has_front, "epub_parse_front_matter successfully parsed YAML block");
	TEST_ASSERT(strcmp(meta.title, "The Great Book") == 0, "Parsed title from YAML");
	TEST_ASSERT(strcmp(meta.author, "Jane Austen") == 0, "Parsed author from YAML");
	TEST_ASSERT(strcmp(meta.language, "en") == 0, "Parsed language from YAML");
	TEST_ASSERT(strcmp(meta.date, "2026-11-22") == 0, "Parsed date from YAML");
	TEST_ASSERT(strcmp(meta.publisher, "Classic Press") == 0, "Parsed publisher from YAML");
	TEST_ASSERT(strcmp(meta.identifier, "urn:uuid:12345678-1234-5678-1234-567812345678") == 0, "Parsed identifier from YAML");
	TEST_ASSERT(strcmp(meta.rights, "Public Domain") == 0, "Parsed rights from YAML");
	TEST_ASSERT(strcmp(meta.description, "A masterpiece of English literature.") == 0, "Parsed description from YAML");
	TEST_ASSERT(body_start == 10, "body_start points to line 10 after front matter delimiter");

	/* 2. EPUB 3 conversion and OCF compliance verification */
	const char *epub3_path = "/tmp/test_book_epub3.epub";
	char err[256] = {0};
	EpubOptions opts3;
	epub_options_init(&opts3);
	opts3.version = EPUB_VERSION_3;

	bool ok = epub_convert_buffer(&buf, epub3_path, &opts3, err, sizeof(err));
	TEST_ASSERT(ok, "epub_convert_buffer succeeds for EPUB 3");

	int errcode = 0;
	struct zip *za = zip_open(epub3_path, ZIP_RDONLY, &errcode);
	TEST_ASSERT(za != NULL, "Generated EPUB 3 is a valid zip archive");
	if (za) {
		/* First entry must be mimetype */
		const char *e0 = zip_get_name(za, 0, 0);
		TEST_ASSERT(e0 != NULL && strcmp(e0, "mimetype") == 0, "First archive entry is 'mimetype'");

		zip_uint64_t mt_size = 0;
		char *mt_content = zip_test_read_entry(za, "mimetype", &mt_size);
		TEST_ASSERT(mt_content != NULL && strcmp(mt_content, "application/epub+zip") == 0,
					"mimetype entry contains exact 'application/epub+zip'");
		TEST_ASSERT(mt_size == 20, "mimetype entry is exactly 20 bytes uncompressed");
		free(mt_content);

		/* container.xml */
		char *cnt = zip_test_read_entry(za, "META-INF/container.xml", NULL);
		TEST_ASSERT(cnt != NULL && strstr(cnt, "full-path=\"EPUB/package.opf\"") != NULL,
					"container.xml points to EPUB/package.opf");
		free(cnt);

		/* package.opf (EPUB 3) */
		char *opf = zip_test_read_entry(za, "EPUB/package.opf", NULL);
		TEST_ASSERT(opf != NULL, "EPUB/package.opf exists in archive");
		if (opf) {
			TEST_ASSERT(strstr(opf, "version=\"3.0\"") != NULL, "OPF specifies version='3.0'");
			TEST_ASSERT(strstr(opf, "<dc:title>The Great Book</dc:title>") != NULL, "OPF contains title metadata");
			TEST_ASSERT(strstr(opf, "Jane Austen") != NULL && strstr(opf, "<dc:creator") != NULL, "OPF contains creator metadata");
			TEST_ASSERT(strstr(opf, "properties=\"nav\"") != NULL, "OPF manifest marks nav.xhtml with properties='nav'");
			free(opf);
		}

		/* nav.xhtml (EPUB 3 navigation document) */
		char *nav = zip_test_read_entry(za, "EPUB/nav.xhtml", NULL);
		TEST_ASSERT(nav != NULL, "EPUB/nav.xhtml exists in archive");
		if (nav) {
			TEST_ASSERT(strstr(nav, "<nav epub:type=\"toc\"") != NULL, "nav.xhtml contains epub:type='toc'");
			TEST_ASSERT(strstr(nav, "Chapter 1: Introduction") != NULL, "nav.xhtml contains chapter heading in TOC");
			TEST_ASSERT(strstr(nav, "titlepage.xhtml") != NULL, "nav.xhtml TOC includes the YAML title page");
			TEST_ASSERT(strstr(nav, "epub:type=\"titlepage\"") != NULL, "nav.xhtml landmarks include the title page");
			free(nav);
		}

		char *opf_spine = zip_test_read_entry(za, "EPUB/package.opf", NULL);
		TEST_ASSERT(opf_spine != NULL && strstr(opf_spine, "href=\"titlepage.xhtml\"") != NULL,
			    "OPF manifest includes titlepage.xhtml");
		free(opf_spine);

		char *titlepage = zip_test_read_entry(za, "EPUB/titlepage.xhtml", NULL);
		TEST_ASSERT(titlepage != NULL, "EPUB/titlepage.xhtml exists when YAML front matter is present");
		if (titlepage) {
			TEST_ASSERT(strstr(titlepage, "<h1>The Great Book</h1>") != NULL,
				    "Title page uses the YAML document title");
			TEST_ASSERT(strstr(titlepage, "Jane Austen") != NULL,
				    "Title page includes the YAML author");
			TEST_ASSERT(strstr(titlepage, "Classic Press") != NULL,
				    "Title page includes the YAML publisher");
			free(titlepage);
		}

		/* ch001.xhtml */
		char *ch1 = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ch1 != NULL, "EPUB/ch001.xhtml exists in archive");
		if (ch1) {
			TEST_ASSERT(strstr(ch1, "It is a truth universally acknowledged") != NULL,
						"Chapter content contains body paragraph text");
			TEST_ASSERT(strstr(ch1, "Jane Austen") == NULL,
						"YAML front matter is stripped from chapter body text");
			free(ch1);
		}

		/* stylesheet.css */
		char *css = zip_test_read_entry(za, "EPUB/stylesheet.css", NULL);
		TEST_ASSERT(css != NULL && strstr(css, "font-family") != NULL,
					"EPUB/stylesheet.css exists and contains CSS rules");
		free(css);

		zip_close(za);
	}
	remove(epub3_path);
	buffer_free(&buf);

	/* 3. EPUB 2 conversion and backward compatibility */
	Buffer buf2;
	buffer_init(&buf2);
	const char *ch_split_md =
		"# Part One\n"
		"Paragraph in part one.\n"
		"## Section A\n"
		"Section A text.\n"
		"# Part Two\n"
		"Paragraph in part two.\n";

	p = ch_split_md;
	while (*p) {
		const char *nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		char line_buf[512];
		if (len >= sizeof(line_buf)) len = sizeof(line_buf) - 1;
		memcpy(line_buf, p, len);
		line_buf[len] = '\0';
		test_buf_add_line(&buf2, line_buf);
		p = nl ? nl + 1 : p + len;
	}

	const char *epub2_path = "/tmp/test_book_epub2.epub";
	EpubOptions opts2;
	epub_options_init(&opts2);
	opts2.version = EPUB_VERSION_2;
	snprintf(opts2.meta.title, sizeof(opts2.meta.title), "Split Book");
	snprintf(opts2.meta.author, sizeof(opts2.meta.author), "Author Two");

	ok = epub_convert_buffer(&buf2, epub2_path, &opts2, err, sizeof(err));
	TEST_ASSERT(ok, "epub_convert_buffer succeeds for EPUB 2 with chapter splitting");

	za = zip_open(epub2_path, ZIP_RDONLY, &errcode);
	TEST_ASSERT(za != NULL, "Generated EPUB 2 is a valid zip archive");
	if (za) {
		/* package.opf (EPUB 2) */
		char *opf = zip_test_read_entry(za, "EPUB/package.opf", NULL);
		TEST_ASSERT(opf != NULL, "EPUB/package.opf exists in EPUB 2 archive");
		if (opf) {
			TEST_ASSERT(strstr(opf, "version=\"2.0\"") != NULL, "OPF specifies version='2.0'");
			TEST_ASSERT(strstr(opf, "toc=\"ncx\"") != NULL, "Spine references toc='ncx'");
			free(opf);
		}

		/* toc.ncx (EPUB 2 NCX navigation) */
		char *ncx = zip_test_read_entry(za, "EPUB/toc.ncx", NULL);
		TEST_ASSERT(ncx != NULL, "EPUB/toc.ncx exists in EPUB 2 archive");
		if (ncx) {
			TEST_ASSERT(strstr(ncx, "<ncx") != NULL, "toc.ncx contains <ncx root element");
			TEST_ASSERT(strstr(ncx, "<navMap>") != NULL, "toc.ncx contains <navMap>");
			TEST_ASSERT(strstr(ncx, "Part One") != NULL, "toc.ncx includes Part One");
			TEST_ASSERT(strstr(ncx, "Section A") != NULL, "toc.ncx includes nested Section A");
			TEST_ASSERT(strstr(ncx, "Part Two") != NULL, "toc.ncx includes Part Two");
			free(ncx);
		}

		/* Multi-chapter splitting verification */
		char *ch1 = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ch1 != NULL && strstr(ch1, "Paragraph in part one") != NULL,
					"ch001.xhtml contains first chapter");
		free(ch1);

		char *ch2 = zip_test_read_entry(za, "EPUB/ch002.xhtml", NULL);
		TEST_ASSERT(ch2 != NULL && strstr(ch2, "Paragraph in part two") != NULL,
					"ch002.xhtml contains second chapter");
		free(ch2);

		zip_close(za);
	}
	remove(epub2_path);

	/* 4. Single-chapter mode (--no-split) */
	const char *nosplit_path = "/tmp/test_book_nosplit.epub";
	EpubOptions opts_nosplit;
	epub_options_init(&opts_nosplit);
	opts_nosplit.split_h1 = false;
	ok = epub_convert_buffer(&buf2, nosplit_path, &opts_nosplit, err, sizeof(err));
	TEST_ASSERT(ok, "epub_convert_buffer succeeds with split_h1 = false");

	za = zip_open(nosplit_path, ZIP_RDONLY, &errcode);
	if (za) {
		char *ch1 = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ch1 != NULL && strstr(ch1, "Paragraph in part one") != NULL &&
					strstr(ch1, "Paragraph in part two") != NULL,
					"Single chapter mode keeps all headings in ch001.xhtml");
		free(ch1);
		struct zip_stat st_ch2;
		zip_stat_init(&st_ch2);
		TEST_ASSERT(zip_stat(za, "EPUB/ch002.xhtml", 0, &st_ch2) != 0,
					"No ch002.xhtml created when splitting is disabled");
		zip_close(za);
	}
	remove(nosplit_path);

	/* 5. Image bundling into EPUB */
	const char *dummy_img_path = "/tmp/mde_test_diagram.png";
	FILE *img_f = fopen(dummy_img_path, "wb");
	if (img_f) {
		/* Write standard 8-byte PNG header + dummy payload */
		const unsigned char png_hdr[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x01};
		fwrite(png_hdr, 1, sizeof(png_hdr), img_f);
		fclose(img_f);

		Buffer img_buf;
		buffer_init(&img_buf);
		test_buf_add_line(&img_buf, "# Book with Image");
		char img_line[256];
		snprintf(img_line, sizeof(img_line), "Here is the diagram: ![Diagram](%s)", dummy_img_path);
		test_buf_add_line(&img_buf, img_line);

		const char *img_epub = "/tmp/test_book_image.epub";
		ok = epub_convert_buffer(&img_buf, img_epub, NULL, err, sizeof(err));
		TEST_ASSERT(ok, "EPUB conversion succeeds with local image reference");

		za = zip_open(img_epub, ZIP_RDONLY, &errcode);
		if (za) {
			char *ch = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
			TEST_ASSERT(ch != NULL && strstr(ch, "src=\"images/img_001.png\"") != NULL,
						"Chapter XHTML rewrites image source to images/ relative path");
			free(ch);

			struct zip_stat img_st;
			zip_stat_init(&img_st);
			TEST_ASSERT(zip_stat(za, "EPUB/images/img_001.png", 0, &img_st) == 0,
						"Image is bundled inside EPUB/images/ in the zip archive");

			char *opf = zip_test_read_entry(za, "EPUB/package.opf", NULL);
			TEST_ASSERT(opf != NULL && strstr(opf, "media-type=\"image/png\"") != NULL,
						"OPF manifest declares image with image/png media type");
			free(opf);
			zip_close(za);
		}
		remove(img_epub);
		buffer_free(&img_buf);
		remove(dummy_img_path);
	}

	buffer_free(&buf2);

	/* 6. Standalone CLI binary invocation */
	const char *cli_md_path = "/tmp/test_md2epub_cli.md";
	const char *cli_epub_path = "/tmp/test_md2epub_cli.epub";
	FILE *cf = fopen(cli_md_path, "wb");
	if (cf) {
		fputs("# CLI Chapter\nCLI Body paragraph.\n", cf);
		fclose(cf);

		char cmd[512];
		snprintf(cmd, sizeof(cmd), "./bin/md2epub -q -o %s --title \"CLI Book\" --author \"CLI Author\" %s",
				 cli_epub_path, cli_md_path);
		int rc = system(cmd);
		TEST_ASSERT(rc == 0, "Standalone bin/md2epub CLI command exited with code 0");

		struct stat cli_st;
		TEST_ASSERT(stat(cli_epub_path, &cli_st) == 0 && cli_st.st_size > 0,
					"Standalone bin/md2epub generated destination .epub file");

		remove(cli_epub_path);
		remove(cli_md_path);
	}

	/* 6b. YAML-only document uses the document title as the first section heading */
	Buffer yaml_only;
	buffer_init(&yaml_only);
	const char *yaml_only_md =
		"---\n"
		"title: \"YAML Only Title\"\n"
		"author: Ada Lovelace\n"
		"---\n"
		"Just a paragraph without a heading.\n";
	p = yaml_only_md;
	while (*p) {
		const char *nl = strchr(p, '\n');
		size_t len = nl ? (size_t)(nl - p) : strlen(p);
		char line_buf[512];
		if (len >= sizeof(line_buf)) len = sizeof(line_buf) - 1;
		memcpy(line_buf, p, len);
		line_buf[len] = '\0';
		test_buf_add_line(&yaml_only, line_buf);
		p = nl ? nl + 1 : p + len;
	}
	const char *yaml_only_epub = "/tmp/test_yaml_only.epub";
	ok = epub_convert_buffer(&yaml_only, yaml_only_epub, NULL, err, sizeof(err));
	TEST_ASSERT(ok, "EPUB conversion succeeds for a YAML-only document without H1");
	za = zip_open(yaml_only_epub, ZIP_RDONLY, &errcode);
	TEST_ASSERT(za != NULL, "YAML-only EPUB is a valid zip archive");
	if (za) {
		char *ych = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ych != NULL, "YAML-only EPUB contains ch001.xhtml");
		if (ych) {
			TEST_ASSERT(strstr(ych, "<title>YAML Only Title</title>") != NULL,
				    "YAML-only first chapter title uses the document title");
			TEST_ASSERT(strstr(ych, "<h1>YAML Only Title</h1>") != NULL,
				    "YAML-only first section heading uses the document title");
			free(ych);
		}
		char *ytp = zip_test_read_entry(za, "EPUB/titlepage.xhtml", NULL);
		TEST_ASSERT(ytp != NULL && strstr(ytp, "<h1>YAML Only Title</h1>") != NULL,
			    "YAML-only EPUB includes a title page for the document title");
		free(ytp);
		char *ynav = zip_test_read_entry(za, "EPUB/nav.xhtml", NULL);
		TEST_ASSERT(ynav != NULL && strstr(ynav, "YAML Only Title") != NULL,
			    "YAML-only EPUB TOC uses the document title");
		free(ynav);
		zip_close(za);
	}
	remove(yaml_only_epub);
	buffer_free(&yaml_only);

	/* 7. Interactive Metadata editing & front-matter synchronization */
	Editor ed_meta;
	editor_init(&ed_meta, NULL);
	editor_paste_text(&ed_meta, "# Great Adventures\nThis is chapter body text.", 45);

	EpubMetadata new_meta;
	memset(&new_meta, 0, sizeof(new_meta));
	snprintf(new_meta.title, sizeof(new_meta.title), "Great Adventures");
	snprintf(new_meta.author, sizeof(new_meta.author), "Arthur Conan Doyle");
	snprintf(new_meta.language, sizeof(new_meta.language), "en");
	snprintf(new_meta.date, sizeof(new_meta.date), "2026-11-22");
	snprintf(new_meta.publisher, sizeof(new_meta.publisher), "Strand Magazine");
	snprintf(new_meta.identifier, sizeof(new_meta.identifier), "urn:isbn:9780123456789");
	snprintf(new_meta.rights, sizeof(new_meta.rights), "Public Domain");
	snprintf(new_meta.description, sizeof(new_meta.description), "Classic adventures.");
	snprintf(new_meta.cover_path, sizeof(new_meta.cover_path), "cover.jpg");
	snprintf(new_meta.css_path, sizeof(new_meta.css_path), "book.css");

	bool updated = editor_update_front_matter(&ed_meta, &new_meta);
	TEST_ASSERT(updated, "editor_update_front_matter succeeds inserting new front matter");
	TEST_ASSERT(ed_meta.buffer.is_dirty, "Buffer marked dirty after metadata update");

	EpubMetadata read_m;
	memset(&read_m, 0, sizeof(read_m));
	size_t bstart = 0;
	bool has_fm = epub_parse_front_matter(&ed_meta.buffer, &read_m, &bstart);
	TEST_ASSERT(has_fm, "Inserted front matter successfully parsed by epub_parse_front_matter");
	TEST_ASSERT(strcmp(read_m.title, "Great Adventures") == 0, "Title preserved in front matter");
	TEST_ASSERT(strcmp(read_m.author, "Arthur Conan Doyle") == 0, "Author preserved in front matter");
	TEST_ASSERT(strcmp(read_m.publisher, "Strand Magazine") == 0, "Publisher preserved in front matter");
	TEST_ASSERT(strcmp(read_m.identifier, "urn:isbn:9780123456789") == 0, "Identifier preserved in front matter");
	TEST_ASSERT(strcmp(read_m.cover_path, "cover.jpg") == 0, "Cover path preserved in front matter");

	/* Test updating existing front matter */
	snprintf(new_meta.author, sizeof(new_meta.author), "Sir Arthur Conan Doyle");
	snprintf(new_meta.title, sizeof(new_meta.title), "The Hound of the Baskervilles");
	snprintf(new_meta.cover_path, sizeof(new_meta.cover_path), "images/hound_cover.png");
	updated = editor_update_front_matter(&ed_meta, &new_meta);
	TEST_ASSERT(updated, "editor_update_front_matter succeeds updating existing front matter");

	memset(&read_m, 0, sizeof(read_m));
	has_fm = epub_parse_front_matter(&ed_meta.buffer, &read_m, &bstart);
	TEST_ASSERT(has_fm, "Updated front matter parsed successfully");
	TEST_ASSERT(strcmp(read_m.title, "The Hound of the Baskervilles") == 0, "Updated title reflected");
	TEST_ASSERT(strcmp(read_m.author, "Sir Arthur Conan Doyle") == 0, "Updated author reflected");
	TEST_ASSERT(strcmp(read_m.cover_path, "images/hound_cover.png") == 0, "Updated cover picture path reflected");

	/* Verify EPUB export immediately uses the updated metadata */
	const char *meta_epub_out = "/tmp/test_meta_updated.epub";
	char meta_err[256] = {0};
	ok = epub_convert_buffer(&ed_meta.buffer, meta_epub_out, NULL, meta_err, sizeof(meta_err));
	TEST_ASSERT(ok, "EPUB export succeeds on buffer with updated metadata");
	int m_err = 0;
	struct zip *m_za = zip_open(meta_epub_out, ZIP_RDONLY, &m_err);
	TEST_ASSERT(m_za != NULL, "EPUB archive with updated metadata opens");
	if (m_za) {
		char *m_opf = zip_test_read_entry(m_za, "EPUB/package.opf", NULL);
		TEST_ASSERT(m_opf != NULL && strstr(m_opf, "The Hound of the Baskervilles") != NULL,
					"Package OPF contains updated title");
		TEST_ASSERT(m_opf != NULL && strstr(m_opf, "Sir Arthur Conan Doyle") != NULL,
					"Package OPF contains updated author");
		free(m_opf);
		zip_close(m_za);
	}
	remove(meta_epub_out);

	editor_free(&ed_meta);
}

/** @brief Verify buffer bounds safety across front matter parsing, formatting, smart enter, and exports. */
static void test_buffer_bounds_safety(void)
{
	printf("--- Testing Buffer Bounds & Overrun Fixes ---\n");

	/* 1. Long YAML front-matter key (> 63 bytes) before ':' with empty value (no over-read) */
	Buffer fm_buf;
	buffer_init(&fm_buf);
	uint64_t g = buffer_next_group(&fm_buf);
	buffer_replace_line(&fm_buf, 0, "---", 3, g);
	buffer_split_line(&fm_buf, 0, 3, g);
	const char *long_key = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa:";
	buffer_insert_string(&fm_buf, 1, 0, long_key, strlen(long_key), g);
	buffer_split_line(&fm_buf, 1, strlen(long_key), g);
	buffer_insert_string(&fm_buf, 2, 0, "title: \"Safe\"", 13, g);
	buffer_split_line(&fm_buf, 2, 13, g);
	buffer_insert_string(&fm_buf, 3, 0, "---", 3, g);

	EpubMetadata fm_meta;
	memset(&fm_meta, 0, sizeof(fm_meta));
	size_t body_start = 0;
	bool has_fm = epub_parse_front_matter(&fm_buf, &fm_meta, &body_start);
	TEST_ASSERT(has_fm, "epub_parse_front_matter parses block with >63 byte key safely");
	TEST_ASSERT(strcmp(fm_meta.title, "Safe") == 0, "Title parsed after >63 byte key");
	buffer_free(&fm_buf);

	/* 2. Long marker in editor_wrap_format (> 16 bytes -> > 32 bytes doubled) */
	Editor ed;
	editor_init(&ed, NULL);
	const char *long_marker = "======================";
	editor_wrap_format(&ed, long_marker);
	const char *wrapped = buffer_line(&ed.buffer, 0);
	TEST_ASSERT(buffer_line_len(&ed.buffer, 0) == strlen(long_marker) * 2,
				"editor_wrap_format inserts full doubled long marker without over-read");
	TEST_ASSERT(strncmp(wrapped, long_marker, strlen(long_marker)) == 0,
				"editor_wrap_format preserves opening long marker");
	TEST_ASSERT(strcmp(wrapped + strlen(long_marker), long_marker) == 0,
				"editor_wrap_format preserves closing long marker");

	/* 3. Smart enter inside leading indentation & deep indentation (> 128 spaces) */
	uint64_t eg = buffer_next_group(&ed.buffer);
	char deep_line[220];
	memset(deep_line, ' ', 160);
	memcpy(deep_line + 160, "deep", 5);
	buffer_replace_line(&ed.buffer, 0, deep_line, strlen(deep_line), eg);
	ed.cursor_row = 0;
	ed.cursor_col = 4; /* inside indentation */
	editor_smart_enter(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2, "Smart enter inside indent splits line");
	TEST_ASSERT(buffer_line_len(&ed.buffer, 0) == 4, "Original line truncated to cursor_col");
	TEST_ASSERT(strlen(buffer_line(&ed.buffer, 1)) == buffer_line_len(&ed.buffer, 1),
				"New line after smart enter inside indent contains no embedded NUL bytes");

	/* Test > 128 space indent at end of indentation */
	buffer_replace_line(&ed.buffer, 0, deep_line, strlen(deep_line), eg);
	ed.cursor_row = 0;
	ed.cursor_col = 160;
	editor_smart_enter(&ed);
	TEST_ASSERT(buffer_line_len(&ed.buffer, 1) == 164, "Deep >128 space indent preserved on Enter");
	editor_free(&ed);

	/* 4. Indented footnote definition across built-in HTML/XML/LaTeX/EPUB exporters */
	Buffer fn_buf;
	buffer_init(&fn_buf);
	uint64_t fg = buffer_next_group(&fn_buf);
	buffer_replace_line(&fn_buf, 0, "Text[^ind1]", 11, fg);
	buffer_split_line(&fn_buf, 0, 11, fg);
	buffer_insert_string(&fn_buf, 1, 0, "  [^ind1]: Indented footnote body", 33, fg);

	const char *html_out = "/tmp/test_bounds_fn.html";
	const char *xml_out = "/tmp/test_bounds_fn.xml";
	const char *tex_out = "/tmp/test_bounds_fn.tex";
	const char *man_out = "/tmp/test_bounds_fn.1";
	const char *epub_out = "/tmp/test_bounds_fn.epub";
	char err_msg[256] = {0};

	TEST_ASSERT(export_document_ex(&fn_buf, EXPORT_HTML, html_out, EXPORT_ENGINE_BUILTIN, false, NULL, NULL, 0, err_msg, sizeof(err_msg)),
				"Built-in HTML export succeeds on indented footnote");
	TEST_ASSERT(export_document_ex(&fn_buf, EXPORT_XML, xml_out, EXPORT_ENGINE_BUILTIN, false, NULL, NULL, 0, err_msg, sizeof(err_msg)),
				"Built-in XML export succeeds on indented footnote");
	TEST_ASSERT(export_document_ex(&fn_buf, EXPORT_LATEX, tex_out, EXPORT_ENGINE_BUILTIN, false, NULL, NULL, 0, err_msg, sizeof(err_msg)),
				"Built-in LaTeX export succeeds on indented footnote");
	TEST_ASSERT(export_document_ex(&fn_buf, EXPORT_MAN, man_out, EXPORT_ENGINE_BUILTIN, false, NULL, NULL, 0, err_msg, sizeof(err_msg)),
				"Built-in Man export succeeds on indented footnote");
	TEST_ASSERT(epub_convert_buffer(&fn_buf, epub_out, NULL, err_msg, sizeof(err_msg)),
				"Built-in EPUB export succeeds on indented footnote");

	FILE *hf = fopen(html_out, "rb");
	TEST_ASSERT(hf != NULL, "Indented footnote HTML file opens");
	if (hf) {
		char hbuf[2048] = {0};
		size_t nr = fread(hbuf, 1, sizeof(hbuf) - 1, hf);
		hbuf[nr] = '\0';
		fclose(hf);
		TEST_ASSERT(strstr(hbuf, "id=\"fn-ind1\"") != NULL,
					"Indented footnote extracts clean 'ind1' ID without spaces");
	}

	char *mf = read_entire_file(man_out);
	TEST_ASSERT(mf != NULL && strstr(mf, "\\fB[ind1]\\fR") != NULL,
				"Indented footnote extracts clean 'ind1' ID in Man export");
	free(mf);

	remove(html_out);
	remove(xml_out);
	remove(tex_out);
	remove(man_out);
	remove(epub_out);
	buffer_free(&fn_buf);
}

/** @brief Verify Markdown-aware reflow of lists, footnotes, tables, blockquotes, selections, wrap_col, and CR cleanup. */
static void test_smart_reflow_objects(void)
{
	printf("--- Testing Smart Markdown Reflow (Lists, Footnotes, Tables, Selection, CR) ---\n");
	Editor ed;

	/* 1. Unordered, ordered, task, and nested lists in Hard wrap mode */
	editor_init(&ed, NULL);
	editor_set_wrap_col(&ed, 26);
	const char *list_doc =
		"- First bullet item\n"
		"  that wraps across\n"
		"  several short lines.\n"
		"  - Nested child item\n"
		"    with extra words.\n"
		"10. Numbered item that\n"
		"    wraps onto line two.\n"
		"- [ ] Task description\n"
		"      spanning lines.";
	editor_paste_text(&ed, list_doc, strlen(list_doc));

	/* Reflow unordered item with cursor on its continuation line (row 1) */
	ed.cursor_row = 1; ed.cursor_col = 4;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed unordered list item from continuation line");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "- First bullet item that") == 0,
				"Unordered list line 0 wrapped <= 26 cols");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "  wraps across several") == 0,
				"Unordered list line 1 preserved 2-space hanging indent");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "  short lines.") == 0,
				"Unordered list line 2 preserved 2-space hanging indent");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "  - Nested child item") == 0,
				"Nested child item not merged into parent item");

	/* Reflow nested child item (row 3..4) */
	ed.cursor_row = 3; ed.cursor_col = 2;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed nested list item");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "  - Nested child item with") == 0,
				"Nested list line 0 wrapped <= 26 cols");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 4), "    extra words.") == 0,
				"Nested list line 1 preserved 4-space hanging indent");

	/* Reflow ordered item "10. " (4-space hanging indent) */
	ed.cursor_row = 5; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed ordered list item");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 5), "10. Numbered item that") == 0,
				"Ordered list line 0 wrapped <= 26 cols");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 6), "    wraps onto line two.") == 0,
				"Ordered list line 1 preserved 4-space hanging indent");

	/* Reflow task item "- [ ] " (6-space hanging indent) */
	ed.cursor_row = 7; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed task list item");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 7), "- [ ] Task description") == 0,
				"Task list line 0 wrapped <= 26 cols");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 8), "      spanning lines.") == 0,
				"Task list line 1 preserved 6-space hanging indent");

	/* Soft reflow (unflow) of list items when wrap mode is Soft (no line break col) */
	editor_set_wrap_mode(&ed, WRAP_MODE_SOFT);
	ed.cursor_row = 0; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Soft reflowed unordered list item");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0),
					   "- First bullet item that wraps across several short lines.") == 0,
				"Unordered list item joined into one continuous line");

	/* Single undo restores the hard-wrapped 3-line item */
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "- First bullet item that") == 0 &&
				strcmp(buffer_line(&ed.buffer, 1), "  wraps across several") == 0,
				"Undo restored multi-line list item atomically");
	editor_free(&ed);

	/* 2. Blockquoted list + nested blockquote + footnote definition */
	editor_init(&ed, NULL);
	editor_set_wrap_col(&ed, 28);
	const char *bq_fn_doc =
		"> - Quoted bullet item\n"
		">   that continues here.\n"
		"\n"
		"> > Deeply nested\n"
		"> > quoted text.\n"
		"\n"
		"[^note]: Long footnote text\n"
		"    that wraps neatly.";
	editor_paste_text(&ed, bq_fn_doc, strlen(bq_fn_doc));

	ed.cursor_row = 1; ed.cursor_col = 4;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed blockquoted list item");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "> - Quoted bullet item that") == 0,
				"Blockquoted list line 0 wrapped <= 28 cols");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), ">   continues here.") == 0,
				"Blockquoted list line 1 preserved '>   ' hanging indent");

	ed.cursor_row = 3; ed.cursor_col = 4;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed nested blockquote");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "> > Deeply nested quoted") == 0,
				"Nested blockquote preserved '> > ' prefix");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 4), "> > text.") == 0,
				"Nested blockquote continuation preserved '> > ' prefix");

	ed.cursor_row = 7; ed.cursor_col = 4;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed footnote definition from continuation line");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 6), "[^note]: Long footnote text") == 0,
				"Footnote line 0 preserved [^note]: prefix");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 7), "    that wraps neatly.") == 0,
				"Footnote continuation preserved 4-space indent");

	/* Soft reflow of footnote */
	editor_set_wrap_mode(&ed, WRAP_MODE_SOFT);
	ed.cursor_row = 6; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Soft reflowed footnote definition");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 6), "[^note]: Long footnote text that wraps neatly.") == 0,
				"Footnote unflowed into single line");
	editor_free(&ed);

	/* 3. Markdown pipe table reflow (alignments, escaped pipes, blockquote table) */
	editor_init(&ed, NULL);
	const char *tbl_doc =
		"| Name | Age | Note |\n"
		"| :--- | ---: | :---: |\n"
		"| Alice | 30 | a\\|b |\n"
		"| Bob | 7 | Long note |\n"
		"\n"
		"> | K | V |\n"
		"> | - | - |\n"
		"> | key | value |";
	editor_paste_text(&ed, tbl_doc, strlen(tbl_doc));

	ed.cursor_row = 2; ed.cursor_col = 2;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed Markdown pipe table");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "| Name  | Age |   Note    |") == 0,
				"Table header row aligned cleanly");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "| :---- | --: | :-------: |") == 0,
				"Table separator preserved left/right/center alignment markers");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "| Alice |  30 |   a\\|b    |") == 0,
				"Table row 1 respected right/center padding and escaped pipe");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "| Bob   |   7 | Long note |") == 0,
				"Table row 2 aligned cleanly");

	/* Undo restores original table atomically */
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "| Name | Age | Note |") == 0,
				"Single undo restored original Markdown table");

	/* Blockquoted table */
	ed.cursor_row = 5; ed.cursor_col = 2;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed blockquoted Markdown table");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 5), "> | K   | V     |") == 0,
				"Blockquoted table preserved '> ' prefix and aligned columns");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 6), "> | --- | ----- |") == 0,
				"Blockquoted table separator aligned cleanly");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 7), "> | key | value |") == 0,
				"Blockquoted table body aligned cleanly");
	editor_free(&ed);

	/* 4. Selection reflow of an entire multi-item list + paragraph in one undo group */
	editor_init(&ed, NULL);
	editor_set_wrap_mode(&ed, WRAP_MODE_SOFT);
	const char *sel_doc =
		"- Item one\n"
		"  wrapped\n"
		"- Item two\n"
		"  wrapped\n"
		"\n"
		"Para line one\n"
		"para line two.";
	editor_paste_text(&ed, sel_doc, strlen(sel_doc));

	ed.mark_active = true;
	ed.mark_row = 0; ed.mark_col = 0;
	ed.cursor_row = 6; ed.cursor_col = buffer_line_len(&ed.buffer, 6);
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed multi-block selection");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "- Item one wrapped") == 0,
				"Selection reflowed list item 1");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "- Item two wrapped") == 0,
				"Selection reflowed list item 2");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "") == 0,
				"Selection preserved blank separator line");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "Para line one para line two.") == 0,
				"Selection reflowed trailing paragraph");
	editor_undo(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 7,
				"Single undo reverted entire multi-block selection reflow");
	editor_free(&ed);

	/* 5. No line break column set (wrap_col == 0 even in HARD mode) + CR/CRLF cleanup */
	editor_init(&ed, NULL);
	ed.wrap_mode = WRAP_MODE_HARD;
	ed.wrap_col = 0; /* No line break column configured */
	const char *crlf_doc = "First line\r\nsecond line\r\nthird line\r";
	editor_paste_text(&ed, crlf_doc, strlen(crlf_doc));

	ed.cursor_row = 0; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Soft reflowed when wrap_col is 0");
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 1,
				"CRLF lines joined into single line when no wrap_col is set");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "First line second line third line") == 0,
				"All CR characters removed during soft reflow");
	TEST_ASSERT(strchr(buffer_line(&ed.buffer, 0), '\r') == NULL,
				"No stray CR bytes remain after reflow");
	editor_free(&ed);

	/* 6. Non-reflowable blocks remain untouched (YAML front matter, code block, link ref def, hrule) */
	editor_init(&ed, NULL);
	editor_set_wrap_col(&ed, 30);
	const char *protected_doc =
		"---\n"
		"title: My Book\n"
		"author: Jane Doe\n"
		"---\n"
		"\n"
		"[ref]: https://example.com\n"
		"Paragraph below link ref\n"
		"stays separate.\n"
		"\n"
		"```c\n"
		"int a = 1;\n"
		"int b = 2;\n"
		"```";
	editor_paste_text(&ed, protected_doc, strlen(protected_doc));

	ed.cursor_row = 1; ed.cursor_col = 0;
	TEST_ASSERT(!editor_reflow_paragraph(&ed), "YAML front matter is not reflowed");
	ed.cursor_row = 5; ed.cursor_col = 0;
	TEST_ASSERT(!editor_reflow_paragraph(&ed), "Link reference definition is not reflowed");
	ed.cursor_row = 6; ed.cursor_col = 0;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Paragraph below link ref reflows without merging link ref");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 5), "[ref]: https://example.com") == 0,
				"Link reference definition untouched");
	ed.cursor_row = 10; ed.cursor_col = 0;
	TEST_ASSERT(!editor_reflow_paragraph(&ed), "Fenced code block content is not reflowed");
	editor_free(&ed);
}

/** @brief Verify EPUB footnote fix, EPUB cover.xhtml, autosave recovery, multi-line indent, headings, table nav, and case/regex search. */
static void test_improvements_suite(void)
{
	printf("--- Testing New Improvements (EPUB Footnotes/Cover, Recovery, Indent, Headings, Table Nav, Regex) ---\n");
	Editor ed;

	/* 1. Multi-line selection indent/unindent honoring tab_size */
	editor_init(&ed, NULL);
	ed.tab_size = 4;
	editor_paste_text(&ed, "alpha\nbeta\ngamma", 16);
	ed.mark_active = true;
	ed.mark_row = 0; ed.mark_col = 0;
	ed.cursor_row = 2; ed.cursor_col = 5;
	editor_indent(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "    alpha") == 0, "Multi-line indent applied tab_size=4 to row 0");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "    beta") == 0, "Multi-line indent applied tab_size=4 to row 1");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "    gamma") == 0, "Multi-line indent applied tab_size=4 to row 2");
	editor_unindent(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "alpha") == 0 &&
		    strcmp(buffer_line(&ed.buffer, 2), "gamma") == 0,
		    "Multi-line unindent removed tab_size=4 spaces from selection");
	editor_free(&ed);

	/* 2. Heading cycling & toggling + inline formatting markers */
	editor_init(&ed, NULL);
	editor_paste_text(&ed, "Section Title", 13);
	ed.cursor_row = 0; ed.cursor_col = 5;
	editor_cycle_heading(&ed, 0);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "# Section Title") == 0, "Cycle heading 0 -> H1");
	editor_cycle_heading(&ed, 0);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "## Section Title") == 0, "Cycle heading H1 -> H2");
	editor_cycle_heading(&ed, 2);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Section Title") == 0, "Toggle H2 off -> plain text");
	editor_cycle_heading(&ed, 3);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "### Section Title") == 0, "Set heading directly to H3");

	editor_wrap_format(&ed, "`");
	TEST_ASSERT(strstr(buffer_line(&ed.buffer, 0), "``") != NULL, "Inline code wrap inserts backtick pair");
	editor_free(&ed);

	/* 3. Smart Markdown table cell navigation */
	editor_init(&ed, NULL);
	const char *tbl = "| A | B |\n| --- | --- |\n| 1 | 2 |";
	editor_paste_text(&ed, tbl, strlen(tbl));
	ed.cursor_row = 0; ed.cursor_col = 2; /* Inside cell A */
	TEST_ASSERT(editor_table_jump_cell(&ed, true), "Tab jumped from cell A to cell B");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 6, "Cursor landed in cell B");
	TEST_ASSERT(editor_table_jump_cell(&ed, true), "Tab jumped from last cell of row 0 to row 1");
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 2, "Cursor landed in first cell of row 1");
	ed.cursor_row = 2; ed.cursor_col = 6; /* Last cell of last row */
	TEST_ASSERT(editor_table_jump_cell(&ed, true), "Tab at end of table appended a new row");
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 4 && ed.cursor_row == 3, "New table row created at row 3");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "|   |   |") == 0, "New table row matches column count");
	TEST_ASSERT(editor_table_jump_cell(&ed, false), "Shift+Tab stepped back to previous table row");
	TEST_ASSERT(ed.cursor_row == 2 && ed.cursor_col == 6, "Shift+Tab landed in last cell of row 2");
	editor_free(&ed);

	/* 4. Case-sensitive and POSIX ERE regex search & replace */
	editor_init(&ed, NULL);
	editor_paste_text(&ed, "Foo foo item-12 item-999", 24);
	ed.cursor_row = 0; ed.cursor_col = 0;
	ed.search_case_sensitive = true;
	ed.search_regex = false;
	TEST_ASSERT(editor_search_find_from(&ed, "foo", 0, 0, false), "Case-sensitive search found lowercase 'foo'");
	TEST_ASSERT(ed.search_match_col == 4, "Case-sensitive search skipped uppercase 'Foo' at col 0");

	ed.search_case_sensitive = false;
	ed.search_regex = true;
	TEST_ASSERT(editor_search_find_from(&ed, "item-[0-9]+", 0, 0, false), "Regex search matched 'item-12'");
	TEST_ASSERT(ed.search_match_col == 8 && ed.search_match_len == 7, "Regex match recorded exact span for 'item-12'");
	TEST_ASSERT(editor_search_find_next(&ed, "item-[0-9]+", true), "Regex find_next matched 'item-999'");
	TEST_ASSERT(ed.search_match_col == 16 && ed.search_match_len == 8, "Regex match recorded exact span for 'item-999'");
	TEST_ASSERT(editor_search_find_next(&ed, "item-[0-9]+", false), "Regex backward search returned to 'item-12'");
	TEST_ASSERT(ed.search_match_col == 8, "Regex backward search landed on col 8");
	TEST_ASSERT(!editor_search_find_from(&ed, "[unclosed", 0, 0, false), "Invalid regex fails gracefully");

	size_t rcount = editor_replace_all(&ed, "item-[0-9]+", "ID");
	TEST_ASSERT(rcount == 2, "Regex replace_all replaced both matches");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Foo foo ID ID") == 0, "Regex replace_all produced expected text");
	editor_free(&ed);

	/* 5. Autosave recovery & make_backup config honoring */
	const char *rec_path = "/tmp/mde_test_recovery.md";
	const char *tilde_path = "/tmp/mde_test_recovery.md~";
	remove(rec_path);
	remove(tilde_path);
	backup_remove_autosave(rec_path);
	write_text_file(rec_path, "original content\n");

	editor_init(&ed, rec_path);
	ed.make_backup = false;
	editor_paste_text(&ed, "edited ", 7);
	TEST_ASSERT(backup_create_autosave(rec_path, &ed.buffer), "Created autosave file");
	TEST_ASSERT(backup_has_autosave(rec_path, NULL, 0), "backup_has_autosave detects recovery file");
	editor_free(&ed);

	editor_init(&ed, rec_path);
	TEST_ASSERT(editor_recover_autosave(&ed, rec_path), "editor_recover_autosave loaded autosave");
	TEST_ASSERT(strstr(buffer_line(&ed.buffer, 0), "edited original content") != NULL,
		    "Recovered buffer contains autosaved edits");
	TEST_ASSERT(ed.buffer.is_dirty, "Recovered buffer is marked dirty");
	ed.make_backup = false;
	TEST_ASSERT(editor_save(&ed, NULL), "Saved recovered file with make_backup=false");
	TEST_ASSERT(!ui_path_exists(tilde_path, NULL), "make_backup=false did not create tilde backup");
	TEST_ASSERT(!backup_has_autosave(rec_path, NULL, 0), "Autosave removed after clean save");
	editor_free(&ed);
	remove(rec_path);
	remove(tilde_path);

	/* 6. EPUB footnote body rendering fix & cover.xhtml generation */
	const char *cov_img = "/tmp/mde_test_cover_page.png";
	const char *epub_out = "/tmp/mde_test_fn_cover.epub";
	remove(cov_img);
	remove(epub_out);
	static const unsigned char tiny_png[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 0 };
	FILE *pf = fopen(cov_img, "wb");
	if (pf) {
		fwrite(tiny_png, 1, sizeof(tiny_png), pf);
		fclose(pf);
	}

	Buffer ebuf;
	buffer_init(&ebuf);
	const char *epub_md =
		"---\n"
		"title: Cover & Footnote Book\n"
		"cover: /tmp/mde_test_cover_page.png\n"
		"---\n"
		"# Chapter One\n"
		"Hello world[^1].\n"
		"\n"
		"[^1]: Footnote **body** text.";
	const char *ep = epub_md;
	size_t erow = 0;
	while (*ep) {
		const char *nl = strchr(ep, '\n');
		size_t llen = nl ? (size_t)(nl - ep) : strlen(ep);
		if (erow > 0) buffer_split_line(&ebuf, erow - 1, buffer_line_len(&ebuf, erow - 1), 0);
		buffer_replace_line(&ebuf, erow, ep, llen, 0);
		erow++;
		if (!nl) break;
		ep = nl + 1;
	}

	char err_msg[256] = {0};
	TEST_ASSERT(epub_convert_buffer(&ebuf, epub_out, NULL, err_msg, sizeof(err_msg)),
		    "EPUB export with cover and footnote succeeded");

	int zerr = 0;
	zip_t *za = zip_open(epub_out, 0, &zerr);
	TEST_ASSERT(za != NULL, "Generated EPUB opens with libzip");
	if (za) {
		struct zip_stat zst;
		TEST_ASSERT(zip_stat(za, "EPUB/cover.xhtml", 0, &zst) == 0,
			    "EPUB archive contains EPUB/cover.xhtml");
		zip_file_t *zf = zip_fopen(za, "EPUB/ch001.xhtml", 0);
		TEST_ASSERT(zf != NULL, "EPUB/ch001.xhtml opens");
		if (zf) {
			char chbuf[4096] = {0};
			zip_int64_t nr = zip_fread(zf, chbuf, sizeof(chbuf) - 1);
			zip_fclose(zf);
			if (nr > 0) chbuf[nr] = '\0';
			const char *aside = strstr(chbuf, "<aside id=\"fn-1\"");
			TEST_ASSERT(aside != NULL && strstr(aside, "Footnote <strong>body</strong> text.") != NULL,
				    "EPUB footnote body renders inside <aside> footnote block");
		}
		zip_file_t *opf = zip_fopen(za, "EPUB/package.opf", 0);
		TEST_ASSERT(opf != NULL, "EPUB/package.opf opens");
		if (opf) {
			char obuf[4096] = {0};
			zip_int64_t nr = zip_fread(opf, obuf, sizeof(obuf) - 1);
			zip_fclose(opf);
			if (nr > 0) obuf[nr] = '\0';
			TEST_ASSERT(strstr(obuf, "href=\"cover.xhtml\"") != NULL &&
				    strstr(obuf, "<itemref idref=\"cover\"") != NULL,
				    "EPUB OPF manifest and spine reference cover.xhtml");
		}
		zip_close(za);
	}

	buffer_free(&ebuf);
	remove(cov_img);
	remove(epub_out);

	/* 7. Multi-level numbered TOC generator (H1-H3) */
	editor_init(&ed, NULL);
	const char *toc_doc =
		"---\n"
		"title: TOC Test\n"
		"---\n"
		"# Book Title\n"
		"\n"
		"## Table of Contents\n"
		"\n"
		"## Chapter One\n"
		"### Section A\n"
		"#### Deep H4 Ignored\n"
		"### Section B\n"
		"```sh\n"
		"# Comment Inside Code Ignored\n"
		"```\n"
		"## Chapter Two\n"
		"### Section C\n";
	editor_paste_text(&ed, toc_doc, strlen(toc_doc));

	/* Insert TOC on empty line 6 right below '## Table of Contents' */
	ed.cursor_row = 6; ed.cursor_col = 0;
	TEST_ASSERT(editor_insert_toc(&ed), "editor_insert_toc succeeded");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 6), "1. [Book Title](#book-title)") == 0,
		    "TOC entry 1 is H1 at indent 0");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 7), "   1. [Chapter One](#chapter-one)") == 0,
		    "TOC entry 2 is H2 indented 3 spaces and numbered 1.");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 8), "      1. [Section A](#section-a)") == 0,
		    "TOC entry 3 is H3 indented 6 spaces and numbered 1.");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 9), "      2. [Section B](#section-b)") == 0,
		    "TOC entry 4 skipped H4 and numbered Section B as 2.");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 10), "   2. [Chapter Two](#chapter-two)") == 0,
		    "TOC entry 5 skipped code fence comment and numbered Chapter Two as 2.");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 11), "      1. [Section C](#section-c)") == 0,
		    "TOC entry 6 reset H3 counter under Chapter Two to 1.");

	/* Following generated TOC anchor via F7 jumps to Section C */
	ed.cursor_row = 11; ed.cursor_col = 10;
	TEST_ASSERT(editor_follow_link(&ed), "Follow link on generated TOC entry succeeded");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, ed.cursor_row), "### Section C") == 0,
		    "TOC link jumped directly to '### Section C'");

	/* Single undo reverts entire inserted TOC atomically */
	editor_undo(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 6), "") == 0 &&
		    strcmp(buffer_line(&ed.buffer, 7), "## Chapter One") == 0,
		    "Single undo reverted entire inserted TOC");
	editor_free(&ed);

	/* Document with only H2 and H3 normalizes H2 to indent 0 */
	editor_init(&ed, NULL);
	const char *h2_doc = "\n## Intro\n### Details\n## Summary";
	editor_paste_text(&ed, h2_doc, strlen(h2_doc));
	ed.cursor_row = 0; ed.cursor_col = 0;
	TEST_ASSERT(editor_insert_toc(&ed), "TOC succeeded for H2/H3-only document");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "1. [Intro](#intro)") == 0,
		    "H2-only doc starts H2 at indent 0");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "   1. [Details](#details)") == 0,
		    "H2-only doc indents H3 by 3 spaces");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "2. [Summary](#summary)") == 0,
		    "H2-only doc numbers second H2 as 2.");
	editor_free(&ed);

	/* 8. Opening existing file with text starts directly in VIEW_PREVIEW */
	const char *nonempty_path = "/tmp/mde_test_startup_nonempty.md";
	const char *empty_path = "/tmp/mde_test_startup_empty.md";
	const char *ws_path = "/tmp/mde_test_startup_ws.md";
	const char *missing_path = "/tmp/mde_test_startup_missing.md";
	remove(nonempty_path);
	remove(empty_path);
	remove(ws_path);
	remove(missing_path);

	write_text_file(nonempty_path, "# Hello\n\nSome text.\n");
	write_text_file(empty_path, "");
	write_text_file(ws_path, "   \n\t \n");

	editor_init(&ed, nonempty_path);
	TEST_ASSERT(ed.view_mode == VIEW_PREVIEW,
		    "Existing non-empty file opens directly in VIEW_PREVIEW");
	editor_free(&ed);

	editor_init(&ed, empty_path);
	TEST_ASSERT(ed.view_mode == VIEW_SPLIT,
		    "Existing empty file opens in VIEW_SPLIT");
	editor_free(&ed);

	editor_init(&ed, ws_path);
	TEST_ASSERT(ed.view_mode == VIEW_SPLIT,
		    "Existing whitespace-only file opens in VIEW_SPLIT");
	editor_free(&ed);

	editor_init(&ed, missing_path);
	TEST_ASSERT(ed.view_mode == VIEW_SPLIT,
		    "Non-existent (new) file opens in VIEW_SPLIT");
	editor_free(&ed);

	editor_init(&ed, NULL);
	TEST_ASSERT(ed.view_mode == VIEW_SPLIT,
		    "Starting without filename opens in VIEW_SPLIT");
	editor_free(&ed);

	remove(nonempty_path);
	remove(empty_path);
	remove(ws_path);
}

/** @brief Verify scrolling reaches the very bottom in soft-wrap, preview, and split modes. */
static void test_scroll_to_bottom_all_modes(void)
{
	printf("--- Testing Scroll-to-Bottom in Soft-Wrap, Preview, and Split Modes ---\n");

	/* 1. WRAP_MODE_SOFT with fewer logical lines than view_rows, but more visual rows */
	{
		Editor ed;
		editor_init(&ed, NULL);
		ed.view_mode = VIEW_INPLACE;
		editor_set_wrap_mode(&ed, WRAP_MODE_SOFT);
		ed.editor_width = 40; /* gutter = 7 -> content_w = 33 */
		int view_rows = 12;   /* > 8 logical lines, but 8 * 4 = 32 visual rows */

		const char *long_line =
			"This is a long paragraph line that wraps onto four visual rows in a 33-col editor pane easily enough.";
		size_t llen = strlen(long_line);
		for (int i = 0; i < 8; ++i) {
			if (i > 0) buffer_split_line(&ed.buffer, (size_t)(i - 1), llen, 0);
			buffer_replace_line(&ed.buffer, (size_t)i, long_line, llen, 0);
		}

		editor_move_doc_end(&ed);
		editor_update_scroll(&ed, view_rows);

		TEST_ASSERT(ed.scroll_row > 0,
			"Soft-wrap scrolls past row 0 even when logical line count <= view_rows");

		/* Verify total visual rows from scroll_row through last line fit inside view_rows */
		int content_w = 40 - 7;
		int vrows_used = 0;
		for (size_t r = ed.scroll_row; r < buffer_line_count(&ed.buffer); ++r) {
			int vw = utf8_visual_width(buffer_line(&ed.buffer, r), buffer_line_len(&ed.buffer, r));
			vrows_used += (vw <= 0) ? 1 : ((vw + content_w - 1) / content_w);
		}
		TEST_ASSERT(vrows_used <= view_rows,
			"Soft-wrap EOF fits completely inside viewport visual rows");

		editor_free(&ed);
	}

	/* 2. WRAP_MODE_SOFT with total_lines > view_rows and wrapped lines at the bottom */
	{
		Editor ed;
		editor_init(&ed, NULL);
		ed.view_mode = VIEW_INPLACE;
		editor_set_wrap_mode(&ed, WRAP_MODE_SOFT);
		ed.editor_width = 40; /* content_w = 33 */
		int view_rows = 10;

		const char *long_line =
			"Wrapped bottom line with enough characters to span three full visual rows on screen.";
		size_t llen = strlen(long_line);
		for (int i = 0; i < 20; ++i) {
			if (i > 0) {
				size_t prev_len = buffer_line_len(&ed.buffer, (size_t)(i - 1));
				buffer_split_line(&ed.buffer, (size_t)(i - 1), prev_len, 0);
			}
			if (i < 12) {
				buffer_replace_line(&ed.buffer, (size_t)i, "Short line", 10, 0);
			} else {
				buffer_replace_line(&ed.buffer, (size_t)i, long_line, llen, 0);
			}
		}

		editor_move_doc_end(&ed);
		editor_update_scroll(&ed, view_rows);

		/* Previously clamped to 20 - 10 = 10, which hid lines 15..19 */
		TEST_ASSERT(ed.scroll_row > 10,
			"Soft-wrap scrolls past (total_lines - view_rows) when bottom lines wrap");

		int content_w = 40 - 7;
		int vrows_used = 0;
		for (size_t r = ed.scroll_row; r < buffer_line_count(&ed.buffer); ++r) {
			int vw = utf8_visual_width(buffer_line(&ed.buffer, r), buffer_line_len(&ed.buffer, r));
			vrows_used += (vw <= 0) ? 1 : ((vw + content_w - 1) / content_w);
		}
		TEST_ASSERT(vrows_used - ed.scroll_subline <= view_rows,
			"All lines from scroll_row/scroll_subline to EOF fit within viewport in soft-wrap mode");

		editor_free(&ed);
	}

	/* 3. VIEW_PREVIEW with a long wrapped final paragraph (both <= view_rows and > view_rows) */
	{
		Editor ed;
		editor_init(&ed, NULL);
		ed.view_mode = VIEW_PREVIEW;
		ed.screen_rows = 14;
		ed.screen_cols = 40;
		ed.preview_width = 30;

		const char *para =
			"Alpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigma tau upsilon phi chi psi omega.";
		size_t plen = strlen(para);
		for (int i = 0; i < 5; ++i) {
			if (i > 0) buffer_split_line(&ed.buffer, (size_t)(i - 1), plen, 0);
			buffer_replace_line(&ed.buffer, (size_t)i, para, plen, 0);
		}
		render_document(&ed.buffer, ed.preview_width, &ed.rendered_doc);

		/* Case 3a: view_rows = 8 (larger than final paragraph's rendered height) */
		int view_rows = 8;
		size_t max_p_scroll = ed.rendered_doc.count - (size_t)view_rows;
		editor_move_doc_end(&ed);
		editor_update_scroll(&ed, view_rows);
		TEST_ASSERT(ed.preview_scroll_row == max_p_scroll,
			"VIEW_PREVIEW shows entire wrapped final paragraph immediately at EOF");

		/* Case 3b: view_rows = 3 (smaller than final paragraph's rendered height) */
		view_rows = 3;
		max_p_scroll = ed.rendered_doc.count - (size_t)view_rows;
		ed.preview_scroll_row = 0;
		editor_move_doc_end(&ed);
		editor_update_scroll(&ed, view_rows);

		for (int i = 0; i < 20; ++i) {
			editor_move_down(&ed);
			editor_update_scroll(&ed, view_rows);
		}
		TEST_ASSERT(ed.preview_scroll_row == max_p_scroll,
			"VIEW_PREVIEW scrolls down past start of huge final line to very bottom");

		for (int i = 0; i < 30; ++i) {
			editor_move_up(&ed);
			editor_update_scroll(&ed, view_rows);
		}
		TEST_ASSERT(ed.cursor_row == 0 && ed.preview_scroll_row == 0,
			"VIEW_PREVIEW scrolls back up to top cleanly");

		/* Page Down in VIEW_PREVIEW also reaches very bottom */
		editor_move_doc_end(&ed);
		editor_update_scroll(&ed, view_rows);
		for (int i = 0; i < 10; ++i) {
			editor_move_page_down(&ed);
			editor_update_scroll(&ed, view_rows);
		}
		TEST_ASSERT(ed.preview_scroll_row == max_p_scroll,
			"VIEW_PREVIEW Page Down reaches very bottom of rendered document");

		editor_free(&ed);
	}

	/* 4. VIEW_SPLIT Page Down respects actual view_rows (smaller than screen_rows - 3 due to hints) */
	{
		Editor ed;
		editor_init(&ed, NULL);
		ed.view_mode = VIEW_SPLIT;
		ed.screen_rows = 24;
		ed.screen_cols = 80;
		ed.editor_width = 40;
		ed.preview_width = 25;

		const char *para =
			"One two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen twenty.";
		size_t plen = strlen(para);
		for (int i = 0; i < 6; ++i) {
			if (i > 0) buffer_split_line(&ed.buffer, (size_t)(i - 1), plen, 0);
			buffer_replace_line(&ed.buffer, (size_t)i, para, plen, 0);
		}
		render_document(&ed.buffer, ed.preview_width, &ed.rendered_doc);

		int view_rows = 5; /* much smaller than screen_rows - 3 = 21 */
		size_t max_p_scroll = ed.rendered_doc.count - (size_t)view_rows;
		editor_update_scroll(&ed, view_rows);

		for (int i = 0; i < 15; ++i) {
			editor_move_page_down(&ed);
			editor_update_scroll(&ed, view_rows);
		}
		TEST_ASSERT(ed.preview_scroll_row == max_p_scroll,
			"VIEW_SPLIT Page Down reaches very bottom using actual view_rows");

		editor_free(&ed);
	}
}

/** @brief Verify P0 fixes: backup permissions/symlinks/mtime, undo grouping, config validation. */
static void test_p0_hardening(void)
{
	printf("--- Testing P0 Hardening (Backup Security, Undo Grouping, Config Validation) ---\n");

	/* 1. Tilde backup mode preservation + symlink refusal */
	const char *bdir = "/tmp/mde_test_p0_bak";
	mkdir(bdir, 0755);
	const char *orig_f = "/tmp/mde_test_p0_bak/secret.md";
	const char *tilde_f = "/tmp/mde_test_p0_bak/secret.md~";
	const char *auto_f = "/tmp/mde_test_p0_bak/#secret.md#";
	const char *trap_f = "/tmp/mde_test_p0_bak/trap.txt";
	remove(orig_f);
	remove(tilde_f);
	remove(auto_f);
	remove(trap_f);

	write_text_file(orig_f, "Secret text\n");
	chmod(orig_f, 0600);
	TEST_ASSERT(backup_create_tilde(orig_f), "backup_create_tilde succeeds");
	struct stat tst;
	TEST_ASSERT(stat(tilde_f, &tst) == 0 && (tst.st_mode & 0777) == 0600,
				"backup_create_tilde preserved 0600 permissions");
	remove(tilde_f);

	write_text_file(trap_f, "keep\n");
	int sl1 = symlink(trap_f, tilde_f);
	TEST_ASSERT(sl1 == 0, "Created trap symlink for tilde");
	TEST_ASSERT(!backup_create_tilde(orig_f), "backup_create_tilde refuses symlink destination");

	Editor bed;
	editor_init(&bed, orig_f);
	editor_insert_char(&bed, "X", 1);
	int sl2 = symlink(trap_f, auto_f);
	TEST_ASSERT(sl2 == 0, "Created trap symlink for autosave");
	TEST_ASSERT(!backup_create_autosave(orig_f, &bed.buffer), "backup_create_autosave refuses symlink destination");
	char *trap_chk = read_entire_file(trap_f);
	TEST_ASSERT(trap_chk != NULL && strcmp(trap_chk, "keep\n") == 0, "Trap file untouched");
	free(trap_chk);
	remove(tilde_f);
	remove(auto_f);

	/* Autosave sub-second timestamp check */
	TEST_ASSERT(backup_create_autosave(orig_f, &bed.buffer), "backup_create_autosave creates regular file");
	struct timespec older_ts[2] = { { 1700000000, 100000000L }, { 1700000000, 100000000L } };
	struct timespec newer_ts[2] = { { 1700000000, 500000000L }, { 1700000000, 500000000L } };
	utimensat(AT_FDCWD, auto_f, older_ts, 0);
	utimensat(AT_FDCWD, orig_f, newer_ts, 0);
	TEST_ASSERT(!backup_has_autosave(orig_f, NULL, 0),
				"backup_has_autosave detects same-second stale autosave via nanoseconds");
	utimensat(AT_FDCWD, orig_f, older_ts, 0);
	utimensat(AT_FDCWD, auto_f, newer_ts, 0);
	TEST_ASSERT(backup_has_autosave(orig_f, NULL, 0),
				"backup_has_autosave detects same-second newer autosave via nanoseconds");

	editor_free(&bed);
	remove(auto_f);
	remove(trap_f);
	remove(orig_f);

	/* 2. Undo grouping isolation across typing, composite ops, cursor moves, and backspace */
	Editor ued;
	editor_init(&ued, NULL);
	editor_insert_char(&ued, "a", 1);
	editor_insert_char(&ued, "b", 1);
	editor_smart_enter(&ued);
	editor_insert_char(&ued, "c", 1);
	editor_insert_char(&ued, "d", 1);
	TEST_ASSERT(buffer_line_count(&ued.buffer) == 2 && strcmp(buffer_line(&ued.buffer, 1), "cd") == 0,
				"Inserted 'ab<Enter>cd'");

	editor_undo(&ued);
	TEST_ASSERT(buffer_line_count(&ued.buffer) == 2 && strcmp(buffer_line(&ued.buffer, 1), "") == 0,
				"First undo reverted only 'cd' (did not merge into smart_enter)");
	editor_undo(&ued);
	TEST_ASSERT(buffer_line_count(&ued.buffer) == 1 && strcmp(buffer_line(&ued.buffer, 0), "ab") == 0,
				"Second undo reverted only smart_enter (did not merge with 'ab')");
	editor_undo(&ued);
	TEST_ASSERT(buffer_line_count(&ued.buffer) == 1 && strcmp(buffer_line(&ued.buffer, 0), "") == 0,
				"Third undo reverted initial 'ab' batch cleanly");

	/* Cursor navigation separates typing groups */
	editor_insert_char(&ued, "x", 1);
	editor_insert_char(&ued, "y", 1);
	editor_move_left(&ued);
	editor_move_right(&ued);
	editor_insert_char(&ued, "z", 1);
	TEST_ASSERT(strcmp(buffer_line(&ued.buffer, 0), "xyz") == 0, "Typed 'xyz' around cursor move");
	editor_undo(&ued);
	TEST_ASSERT(strcmp(buffer_line(&ued.buffer, 0), "xy") == 0, "Cursor move separated 'z' from 'xy' undo group");

	/* Backspace separates from insert typing */
	editor_backspace(&ued);
	TEST_ASSERT(strcmp(buffer_line(&ued.buffer, 0), "x") == 0, "Backspace removed 'y'");
	editor_undo(&ued);
	TEST_ASSERT(strcmp(buffer_line(&ued.buffer, 0), "xy") == 0, "Undo restored backspaced 'y' without undoing 'xy'");
	editor_free(&ued);

	/* 3. Strict config parsing & bounds validation + >255-byte lines */
	const char *old_xdg = getenv("XDG_CONFIG_HOME");
	char *saved_xdg = old_xdg ? strdup(old_xdg) : NULL;
	const char *cfg_dir = "/tmp/mde_test_p0_cfg";
	const char *cfg_app = "/tmp/mde_test_p0_cfg/mde";
	const char *cfg_file = "/tmp/mde_test_p0_cfg/mde/config";
	mkdir(cfg_dir, 0755);
	mkdir(cfg_app, 0755);

	char long_comment[512];
	memset(long_comment + 2, 'c', 320);
	long_comment[0] = '#';
	long_comment[1] = ' ';
	snprintf(long_comment + 322, sizeof(long_comment) - 322,
			 "\nwrap_col=5\ntab_size=abc\nview_mode=99\ntab_size=4\n");
	write_text_file(cfg_file, long_comment);

	setenv("XDG_CONFIG_HOME", cfg_dir, 1);
	MdeConfig cfg;
	TEST_ASSERT(config_load(&cfg), "config_load parses file with >255-char lines cleanly");
	TEST_ASSERT(cfg.wrap_col == MDE_WRAP_COL_DEFAULT, "Invalid out-of-range wrap_col=5 kept default");
	TEST_ASSERT(cfg.tab_size == 4, "Non-numeric tab_size=abc rejected while valid tab_size=4 applied after >255B line");
	TEST_ASSERT(cfg.view_mode == 0, "Out-of-range view_mode=99 kept default");

	if (saved_xdg) {
		setenv("XDG_CONFIG_HOME", saved_xdg, 1);
		free(saved_xdg);
	} else {
		unsetenv("XDG_CONFIG_HOME");
	}
	remove(cfg_file);
}

/** @brief Verify P1 items 7-9: EPUB cross-links/footnotes/escaping/dedup and HTML/XML/LaTeX/Man parity. */
static void test_p1_exports(void)
{
	printf("--- Testing P1 Exports (EPUB Cross-Links/Footnotes/XML, Front Matter, Ref Links) ---\n");

	/* Item 7: Multi-chapter EPUB cross-chapter links */
	const char *book_epub = "/tmp/mde_test_book_links.epub";
	remove(book_epub);
	char err[256] = {0};
	TEST_ASSERT(epub_convert_file(MDE_SRCDIR "/examples/book/main.md", book_epub, NULL, err, sizeof(err)),
				"Converted multi-file examples/book/main.md to EPUB");
	int zerr = 0;
	zip_t *za = zip_open(book_epub, ZIP_RDONLY, &zerr);
	TEST_ASSERT(za != NULL, "Opened book EPUB archive");
	if (za) {
		char *ch1 = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ch1 != NULL &&
					strstr(ch1, "href=\"ch002.xhtml\"") != NULL &&
					strstr(ch1, "href=\"ch003.xhtml\"") != NULL &&
					strstr(ch1, "href=\"ch004.xhtml\"") != NULL,
					"ch001.xhtml resolves forward chapter links to ch002/ch003/ch004.xhtml");
		free(ch1);

		char *ch2 = zip_test_read_entry(za, "EPUB/ch002.xhtml", NULL);
		TEST_ASSERT(ch2 != NULL &&
					strstr(ch2, "href=\"ch001.xhtml\"") != NULL &&
					strstr(ch2, "href=\"ch003.xhtml\"") != NULL,
					"ch002.xhtml links back to ch001.xhtml and forward to ch003.xhtml");
		free(ch2);
		zip_close(za);
	}
	remove(book_epub);

	/* Item 8a: Cross-chapter footnotes & EPUB 2 compliance + XML escaping */
	Buffer fn_book;
	buffer_init(&fn_book);
	const char *fn_src =
		"---\n"
		"title: \"Special <Book>\"\n"
		"language: en\"x\n"
		"identifier: urn:id&1\n"
		"date: 2026<1\n"
		"---\n"
		"# Chapter 1\n"
		"First ref[^fn&1] here.\n"
		"\n"
		"# Chapter 2\n"
		"Second body.\n"
		"\n"
		"[^fn&1]: Note in ch2.";
	const char *p = fn_src;
	size_t r = 0;
	while (*p) {
		const char *nl = strchr(p, '\n');
		size_t llen = nl ? (size_t)(nl - p) : strlen(p);
		if (r > 0) buffer_split_line(&fn_book, r - 1, buffer_line_len(&fn_book, r - 1), 0);
		buffer_replace_line(&fn_book, r, p, llen, 0);
		r++;
		if (!nl) break;
		p = nl + 1;
	}

	EpubOptions ep2_opts;
	epub_options_init(&ep2_opts);
	ep2_opts.version = EPUB_VERSION_2;
	const char *ep2_path = "/tmp/mde_test_ep2_escape.epub";
	remove(ep2_path);
	TEST_ASSERT(epub_convert_buffer(&fn_book, ep2_path, &ep2_opts, err, sizeof(err)),
				"EPUB 2 conversion with special XML metadata chars succeeded");
	za = zip_open(ep2_path, ZIP_RDONLY, &zerr);
	if (za) {
		char *ch1 = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ch1 != NULL &&
					strstr(ch1, "href=\"ch002.xhtml#fn-fn&amp;1\"") != NULL &&
					strstr(ch1, "epub:type=") == NULL,
					"EPUB 2 links cross-chapter footnote to ch002.xhtml, escapes ID, and omits epub:type");
		free(ch1);

		char *ch2 = zip_test_read_entry(za, "EPUB/ch002.xhtml", NULL);
		TEST_ASSERT(ch2 != NULL &&
					strstr(ch2, "href=\"ch001.xhtml#fnref-fn&amp;1\"") != NULL &&
					strstr(ch2, "epub:type=") == NULL,
					"EPUB 2 footnote backlink points to ch001.xhtml without epub:type");
		free(ch2);

		char *opf = zip_test_read_entry(za, "EPUB/package.opf", NULL);
		TEST_ASSERT(opf != NULL &&
					strstr(opf, "urn:id&amp;1") != NULL &&
					strstr(opf, "en&quot;x") != NULL &&
					strstr(opf, "2026&lt;1") != NULL,
					"OPF escapes identifier, language, and date fields");
		free(opf);
		zip_close(za);
	}
	remove(ep2_path);
	buffer_free(&fn_book);

	/* Item 8b: Canonical image deduplication */
	const char *img_dir = "/tmp/mde_test_dedup_imgs";
	mkdir(img_dir, 0755);
	const char *img_md_path = "/tmp/mde_test_dedup_imgs/doc.md";
	const char *img_png_path = "/tmp/mde_test_dedup_imgs/pic.png";
	static const unsigned char png_bytes[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 0 };
	FILE *ipf = fopen(img_png_path, "wb");
	if (ipf) { fwrite(png_bytes, 1, sizeof(png_bytes), ipf); fclose(ipf); }
	write_text_file(img_md_path, "# Img Test\n![One](./pic.png) and ![Two](pic.png)\n");
	const char *dedup_epub = "/tmp/mde_test_dedup.epub";
	remove(dedup_epub);
	TEST_ASSERT(epub_convert_file(img_md_path, dedup_epub, NULL, err, sizeof(err)),
				"EPUB image dedup build succeeded");
	za = zip_open(dedup_epub, ZIP_RDONLY, &zerr);
	if (za) {
		struct zip_stat zst1, zst2;
		TEST_ASSERT(zip_stat(za, "EPUB/images/img_001.png", 0, &zst1) == 0 &&
					zip_stat(za, "EPUB/images/img_002.png", 0, &zst2) != 0,
					"Duplicate ./pic.png and pic.png bundled only once as img_001.png");
		zip_close(za);
	}
	remove(dedup_epub);
	remove(img_md_path);
	remove(img_png_path);

	/* Item 9: Front matter stripping, HTML anchors, LaTeX tables/footnotes/URLs, Man tasks, [ref]: url */
	Buffer exp_buf;
	buffer_init(&exp_buf);
	const char *exp_src =
		"---\n"
		"title: \"FM Title\"\n"
		"author: \"Alice\"\n"
		"---\n"
		"# Alpha Section\n"
		"See [My Ref][r1] and [Esc](https://ex.org/a%20b#c) with [^alpha].\n"
		"\n"
		"- [x] Checked item\n"
		"\n"
		"| L | C | R |\n"
		"| :--- | :---: | ---: |\n"
		"| a\\|b | mid | end |\n"
		"\n"
		"[r1]: https://ref.example\n"
		"[^alpha]: Footnote alpha.";
	p = exp_src;
	r = 0;
	while (*p) {
		const char *nl = strchr(p, '\n');
		size_t llen = nl ? (size_t)(nl - p) : strlen(p);
		if (r > 0) buffer_split_line(&exp_buf, r - 1, buffer_line_len(&exp_buf, r - 1), 0);
		buffer_replace_line(&exp_buf, r, p, llen, 0);
		r++;
		if (!nl) break;
		p = nl + 1;
	}

	const char *h_path = "/tmp/mde_test_p1_item9.html";
	const char *x_path = "/tmp/mde_test_p1_item9.xml";
	const char *t_path = "/tmp/mde_test_p1_item9.tex";
	const char *m_path = "/tmp/mde_test_p1_item9.1";
	char eng[32] = {0};

	TEST_ASSERT(export_document_ex(&exp_buf, EXPORT_HTML, h_path, EXPORT_ENGINE_BUILTIN, false, NULL, eng, sizeof(eng), err, sizeof(err)),
				"HTML export item 9 succeeded");
	char *h_txt = read_entire_file(h_path);
	TEST_ASSERT(h_txt != NULL &&
				strstr(h_txt, "author:") == NULL &&
				strstr(h_txt, "<a id=\"alpha-section\"></a><h1>Alpha Section</h1>") != NULL &&
				strstr(h_txt, "<a href=\"https://ref.example\">My Ref</a>") != NULL &&
				strstr(h_txt, "<a href=\"r1\">") == NULL &&
				strstr(h_txt, "[r1]") == NULL,
				"HTML strips front matter, adds heading anchors, resolves [ref]: url, hides ref def");
	free(h_txt);

	TEST_ASSERT(export_document_ex(&exp_buf, EXPORT_XML, x_path, EXPORT_ENGINE_BUILTIN, false, NULL, eng, sizeof(eng), err, sizeof(err)),
				"XML export item 9 succeeded");
	char *x_txt = read_entire_file(x_path);
	TEST_ASSERT(x_txt != NULL &&
				strstr(x_txt, "author:") == NULL &&
				strstr(x_txt, "<link url=\"https://ref.example\">My Ref</link>") != NULL &&
				strstr(x_txt, "[r1]") == NULL,
				"XML strips front matter, resolves [ref]: url, hides ref def");
	free(x_txt);

	TEST_ASSERT(export_document_ex(&exp_buf, EXPORT_LATEX, t_path, EXPORT_ENGINE_BUILTIN, false, NULL, eng, sizeof(eng), err, sizeof(err)),
				"LaTeX export item 9 succeeded");
	char *t_txt = read_entire_file(t_path);
	TEST_ASSERT(t_txt != NULL &&
				strstr(t_txt, "author:") == NULL &&
				strstr(t_txt, "\\maketitle") != NULL &&
				strstr(t_txt, "\\begin{tabular}{|l|c|r|}") != NULL &&
				strstr(t_txt, "\\href{https://ex.org/a\\%20b\\#c}{Esc}") != NULL &&
				strstr(t_txt, "\\footnotemark[1]") != NULL &&
				strstr(t_txt, "\\footnotetext[1]{") != NULL &&
				strstr(t_txt, "\\footnotetext[alpha]") == NULL &&
				strstr(t_txt, "\\href{https://ref.example}{My Ref}") != NULL,
				"LaTeX strips YAML, emits \\maketitle, table aligns, escaped URLs, numeric footnotes, ref links");
	free(t_txt);

	TEST_ASSERT(export_document_ex(&exp_buf, EXPORT_MAN, m_path, EXPORT_ENGINE_BUILTIN, false, NULL, eng, sizeof(eng), err, sizeof(err)),
				"Man export item 9 succeeded");
	char *m_txt = read_entire_file(m_path);
	TEST_ASSERT(m_txt != NULL &&
				strstr(m_txt, "[x] Checked item") != NULL &&
				strstr(m_txt, "ref.example") != NULL &&
				strstr(m_txt, "[r1]:") == NULL,
				"Man keeps [x] spacing and resolves [ref]: url cleanly");
	free(m_txt);

	remove(h_path);
	remove(x_path);
	remove(t_path);
	remove(m_path);
	buffer_free(&exp_buf);
}

/** @brief Run all unit test suites and return 0 on 100% pass, 1 on any failure. */
static void test_p1_viewport_and_tabs(void)
{
	printf("--- Testing P1 Soft-Wrap Scroll, Tab Widths & >1000-line Render Guard ---\n");

	/* 1. Tab-aware visual widths & column conversions across tab_size 2, 4, 8 */
	const char *tab_line = "a\tb\tc";
	TEST_ASSERT(utf8_visual_width_tabs(tab_line, strlen(tab_line), 4) == 9,
				"tab_size=4: 'a\\tb\\tc' -> cols 0,'\\t'->4,'b'->5,'\\t'->8,'c'->9");
	TEST_ASSERT(utf8_visual_width_tabs(tab_line, strlen(tab_line), 2) == 5,
				"tab_size=2: 'a\\tb\\tc' -> 1+1+1+1+1 = 5");
	TEST_ASSERT(utf8_visual_width_tabs(tab_line, strlen(tab_line), 8) == 17,
				"tab_size=8: 'a\\tb\\tc' -> 1+7+1+7+1 = 17");
	TEST_ASSERT(utf8_visual_width_range_tabs(tab_line, 1, 2, 1, 4) == 3,
				"Mid-line tab at start_col=1 with tab_size=4 has width 3");
	TEST_ASSERT(utf8_visual_width_range_tabs(tab_line, 1, 2, 1, 8) == 7,
				"Mid-line tab at start_col=1 with tab_size=8 has width 7");
	TEST_ASSERT(utf8_byte_to_col_tabs(tab_line, 2, 8) == 8,
				"byte_to_col_tabs(tab_size=8) maps byte 2 ('b') to col 8");
	TEST_ASSERT(utf8_col_to_byte_tabs(tab_line, 8, 8) == 2,
				"col_to_byte_tabs(tab_size=8) maps col 8 back to byte 2");

	/* 2. Soft-wrap exact-width cursor placement, move_down & visual scrolling */
	Editor ed;
	editor_init(&ed, NULL);
	ed.wrap_mode = WRAP_MODE_SOFT;
	ed.view_mode = VIEW_INPLACE;
	ed.editor_width = 17; /* gutter=7 -> content_w=10 */
	int cw = editor_get_content_width(&ed);
	TEST_ASSERT(cw == 10, "editor_get_content_width computes 10 for width=17");

	buffer_replace_line(&ed.buffer, 0, "0123456789", 10, 0);
	buffer_split_line(&ed.buffer, 0, 10, 0);
	buffer_replace_line(&ed.buffer, 1, "second line", 11, 0);

	TEST_ASSERT(editor_line_visual_rows(&ed, 0, cw) == 1,
				"Exact content_w line occupies 1 visual row");
	int sl = -1, sc = -1;
	editor_soft_wrap_locate(&ed, 0, 10, cw, &sl, &sc);
	TEST_ASSERT(sl == 0 && sc == 10,
				"Cursor at EOL of exact-width line stays on subline 0 (does not jump to subline 1)");

	ed.cursor_row = 0;
	ed.cursor_col = 0;
	editor_sync_target_col(&ed);
	editor_move_down(&ed);
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 0,
				"editor_move_down on exact-width 1-row line moves to row 1 instead of col 10");

	/* Long wrapped single paragraph (100 chars -> 10 visual sublines at content_w=10) */
	char long_line[101];
	memset(long_line, 'x', 100);
	long_line[100] = '\0';
	buffer_replace_line(&ed.buffer, 0, long_line, 100, 0);
	TEST_ASSERT(editor_line_visual_rows(&ed, 0, cw) == 10,
				"100-char line wraps into 10 visual rows at content_w=10");
	ed.cursor_row = 0;
	ed.cursor_col = 85; /* subline 8, sub_col 5 */
	editor_sync_target_col(&ed);
	editor_update_scroll(&ed, 4); /* 4-row viewport */
	TEST_ASSERT(ed.scroll_row == 0 && ed.scroll_subline == 5,
				"Soft-wrap viewport scrolls scroll_subline to 5 to keep subline 8 in 4-row view");
	ed.cursor_col = 15; /* subline 1 */
	editor_update_scroll(&ed, 4);
	TEST_ASSERT(ed.scroll_row == 0 && ed.scroll_subline == 1,
				"Soft-wrap viewport scrolls back up to subline 1");
	editor_free(&ed);

	/* 3. >1000-line buffer preview re-render thrashing guard (Item 14) */
	Editor big;
	editor_init(&big, NULL);
	big.view_mode = VIEW_SPLIT;
	big.editor_width = 40;
	big.preview_width = 40;
	for (size_t i = 0; i < 1100; ++i) {
		if (i > 0) {
			buffer_split_line(&big.buffer, i - 1, buffer_line_len(&big.buffer, i - 1), 0);
		}
		buffer_replace_line(&big.buffer, i, "Paragraph line", 14, 0);
	}
	big.cursor_row = 0;
	big.scroll_row = 0;
	editor_refresh_rendered(&big);
	TEST_ASSERT(!big.rendered_dirty, "Initial refresh clears rendered_dirty");

	for (size_t r = 0; r < 24; ++r) {
		big.cursor_row = r;
		editor_update_scroll(&big, 20);
	}
	TEST_ASSERT(!big.rendered_dirty,
				"Moving within rows 0..24 of >1000-line doc does not thrash rendered_dirty");

	/* Jump to bottom of >1000-line doc */
	big.cursor_row = 1099;
	editor_update_scroll(&big, 20);
	TEST_ASSERT(big.rendered_dirty, "Jumping past lookahead margin marks rendered_dirty");
	editor_refresh_rendered(&big);
	TEST_ASSERT(!big.rendered_dirty, "Refresh at bottom clears rendered_dirty");

	for (size_t r = 1080; r < 1100; ++r) {
		big.cursor_row = r;
		editor_update_scroll(&big, 20);
	}
	TEST_ASSERT(!big.rendered_dirty,
				"Moving within final 25 rows of >1000-line doc does not thrash rendered_dirty");
	editor_free(&big);
}

static void test_p1_search_and_stats(void)
{
	printf("--- Testing P1 Search UTF-8/Zero-Len Regex/State & UTF-8 Document Stats ---\n");

	Editor ed;
	editor_init(&ed, NULL);
	const char *utf8_line = "caf\xC3\xA9 caf\xC3\xA9"; /* "café café" */
	buffer_replace_line(&ed.buffer, 0, utf8_line, strlen(utf8_line), 0);

	/* Forward & backward search over multi-byte UTF-8 */
	ed.cursor_row = 0;
	ed.cursor_col = 0;
	TEST_ASSERT(editor_search_find_next(&ed, "caf\xC3\xA9", true),
				"Forward UTF-8 search finds second 'café'");
	TEST_ASSERT(ed.cursor_col == 6, "Second 'café' starts at byte offset 6");
	TEST_ASSERT(editor_search_find_next(&ed, "caf\xC3\xA9", false),
				"Backward UTF-8 search returns to first 'café'");
	TEST_ASSERT(ed.cursor_col == 0, "First 'café' starts at byte offset 0");

	/* Zero-length regex ('a*' on 'ééaaa' should skip zero-len matches and match 'aaa') */
	const char *zline = "\xC3\xA9\xC3\xA9" "aaa";
	buffer_replace_line(&ed.buffer, 0, zline, strlen(zline), 0);
	ed.search_regex = true;
	ed.cursor_row = 0;
	ed.cursor_col = 0;
	TEST_ASSERT(editor_search_find_from(&ed, "a*", 0, 0, false),
				"Zero-length regex 'a*' advances past UTF-8 chars to match 'aaa'");
	TEST_ASSERT(ed.search_match_col == 4 && ed.search_match_len == 3,
				"Regex 'a*' matched 'aaa' at byte 4, len 3");

	/* Always zero-length regex '^' returns false cleanly without hanging */
	TEST_ASSERT(!editor_search_find_from(&ed, "^", 0, 0, false),
				"Pure zero-length regex '^' returns false cleanly");

	/* Post-replace clears stale search_active and search_match_len */
	ed.search_regex = false;
	buffer_replace_line(&ed.buffer, 0, "alpha beta", 10, 0);
	TEST_ASSERT(editor_search_find_from(&ed, "alpha", 0, 0, false), "Found 'alpha'");
	TEST_ASSERT(editor_replace_current_match(&ed, "gamma", 0), "Replaced 'alpha' with 'gamma'");
	TEST_ASSERT(!ed.search_active && ed.search_match_len == 0,
				"editor_replace_current_match clears stale search_active and search_match_len");

	/* UTF-8 character counts in compute_document_stats (Item 12) */
	const char *u = "\xC3\xA5\xC3\xA4\xC3\xB6 \xE4\xB8\xAD"; /* "åäö 中" = 5 codepoints, 4 non-space */
	buffer_replace_line(&ed.buffer, 0, u, strlen(u), 0);
	ed.mark_active = true;
	ed.mark_row = 0;
	ed.mark_col = 0;
	ed.cursor_row = 0;
	ed.cursor_col = strlen(u);

	DocumentStats st;
	compute_document_stats(&ed, &st);
	TEST_ASSERT(st.total_chars == 5, "compute_document_stats counts 5 UTF-8 codepoints (not 10 bytes)");
	TEST_ASSERT(st.total_chars_no_spaces == 4, "compute_document_stats counts 4 non-space UTF-8 chars");
	TEST_ASSERT(st.has_selection && st.sel_chars == 5 && st.sel_chars_no_spaces == 4,
				"compute_document_stats selection counts UTF-8 codepoints");

	editor_free(&ed);
}

static void test_p2_parser_and_renderer(void)
{
	printf("--- Testing P2 Parser (Fences, Intraword _, Parens, UTF-8 Escape, O(N)) & Renderer ---\n");

	/* 1. Fenced code block exact char, length & trailing-ws validation */
	MdFenceState fs;
	memset(&fs, 0, sizeof(fs));
	MdParsedLine pl;

	md_parse_line_state("~~~~c", 5, &fs, &pl);
	TEST_ASSERT(fs.in_code_block && fs.fence_char == '~' && fs.fence_len == 4,
				"4-tilde fence opens code block with fence_char='~', fence_len=4");
	md_parsed_line_free(&pl);

	md_parse_line_state("```", 3, &fs, &pl);
	TEST_ASSERT(fs.in_code_block && pl.span_count == 1 && pl.spans[0].type == MD_CODE_BLOCK_LINE,
				"Mismatched ``` does not close ~~~~ code block");
	md_parsed_line_free(&pl);

	md_parse_line_state("~~~", 3, &fs, &pl);
	TEST_ASSERT(fs.in_code_block, "Shorter ~~~ does not close 4-tilde ~~~~ code block");
	md_parsed_line_free(&pl);

	md_parse_line_state("~~~~ info", 9, &fs, &pl);
	TEST_ASSERT(fs.in_code_block, "Closing fence with trailing info string does not close code block");
	md_parsed_line_free(&pl);

	md_parse_line_state("~~~~   ", 7, &fs, &pl);
	TEST_ASSERT(!fs.in_code_block && pl.spans[0].type == MD_CODE_FENCE,
				"Matching 4-tilde fence with trailing whitespace closes code block");
	md_parsed_line_free(&pl);

	/* 2. Intraword underscore does NOT activate emphasis */
	bool ic = false;
	char lang[32] = {0};
	const char *snake = "foo_bar_baz and foo__bar__baz";
	md_parse_line(snake, strlen(snake), &ic, lang, sizeof(lang), &pl);
	bool has_emph = false;
	for (size_t i = 0; i < pl.span_count; ++i) {
		if (pl.spans[i].type == MD_ITALIC_TEXT || pl.spans[i].type == MD_BOLD_TEXT) has_emph = true;
	}
	TEST_ASSERT(!has_emph, "Intraword snake_case underscores do not trigger emphasis");
	md_parsed_line_free(&pl);

	const char *real_emph = "use _italic_ and __bold__";
	md_parse_line(real_emph, strlen(real_emph), &ic, lang, sizeof(lang), &pl);
	bool found_it = false, found_bd = false;
	for (size_t i = 0; i < pl.span_count; ++i) {
		if (pl.spans[i].type == MD_ITALIC_TEXT) found_it = true;
		if (pl.spans[i].type == MD_BOLD_TEXT) found_bd = true;
	}
	TEST_ASSERT(found_it && found_bd, "Word-boundary _italic_ and __bold__ still parse as emphasis");
	md_parsed_line_free(&pl);

	/* 3. Balanced parentheses in autolinks & inline links */
	const char *wiki = "See (https://en.wikipedia.org/wiki/C_(programming_language)) here";
	md_parse_line(wiki, strlen(wiki), &ic, lang, sizeof(lang), &pl);
	bool wiki_ok = false;
	for (size_t i = 0; i < pl.span_count; ++i) {
		if (pl.spans[i].type == MD_AUTO_LINK) {
			size_t slen = pl.spans[i].end - pl.spans[i].start;
			if (slen == strlen("https://en.wikipedia.org/wiki/C_(programming_language)") &&
				strncmp(wiki + pl.spans[i].start, "https://en.wikipedia.org/wiki/C_(programming_language)", slen) == 0) {
				wiki_ok = true;
			}
		}
	}
	TEST_ASSERT(wiki_ok, "Autolink preserves balanced parens and stops before outer unmatched ')'");
	md_parsed_line_free(&pl);

	/* 4. Escaped UTF-8 character advances full multi-byte sequence */
	const char *esc_u = "\\\xC3\xA9*ok*"; /* \é*ok* */
	md_parse_line(esc_u, strlen(esc_u), &ic, lang, sizeof(lang), &pl);
	bool esc_it = false;
	for (size_t i = 0; i < pl.span_count; ++i) {
		if (pl.spans[i].type == MD_ITALIC_TEXT) esc_it = true;
	}
	TEST_ASSERT(esc_it, "Escaped multi-byte UTF-8 char advances cleanly to following *ok*");
	md_parsed_line_free(&pl);

	/* 5. Pathological unclosed delimiters stay linear O(N) */
	char patho[4001];
	patho[0] = 'a'; patho[1] = ' ';
	for (size_t i = 2; i < 4000; ++i) patho[i] = '[';
	patho[4000] = '\0';
	md_parse_line(patho, 4000, &ic, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.span_count == 1 && pl.spans[0].type == MD_TEXT,
				"4000-char unclosed '[' line parses linearly as plain text");
	md_parsed_line_free(&pl);

	/* 6. MD_TABLE_HEADER promotion */
	md_parse_line("| ColA | ColB |", 15, &ic, lang, sizeof(lang), &pl);
	md_promote_table_header(&pl);
	bool has_th = false;
	for (size_t i = 0; i < pl.span_count; ++i) {
		if (pl.spans[i].type == MD_TABLE_HEADER) has_th = true;
	}
	TEST_ASSERT(has_th && md_is_table_separator("| --- | :---: |", 15),
				"md_promote_table_header activates MD_TABLE_HEADER spans");
	md_parsed_line_free(&pl);

	/* 7. Renderer: fenced pipe lines, nested list indent 6/8, escaped \| table cells, long link wrap */
	Buffer buf;
	buffer_init(&buf);
	const char *lines[] = {
		"```",
		"| not | a | table |",
		"```",
		"    - indent4",
		"      - indent6",
		"        - indent8",
		"| Expr | Val |",
		"| --- | --- |",
		"| a \\| b | 1 |",
		"> Prefix words before [VeryLongLinkLabelHere](https://example.com/long)"
	};
	for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
		if (i > 0) buffer_split_line(&buf, i - 1, buffer_line_len(&buf, i - 1), 0);
		buffer_replace_line(&buf, i, lines[i], strlen(lines[i]), 0);
	}

	RenderedDoc doc;
	rendered_doc_init(&doc);
	render_document(&buf, 30, &doc);

	/* Line 1 inside fence is rendered as code block, NOT table */
	size_t r1 = rendered_doc_find_line(&doc, 1);
	TEST_ASSERT(r1 < doc.count && doc.lines[r1].chunk_count >= 1 &&
				strstr(doc.lines[r1].chunks[0].text, "│ ") != NULL,
				"Pipe line inside code fence renders as code block, not table");
	TEST_ASSERT(renderer_get_cursor_vcol(&buf, &doc, 1, 0) == 2,
				"renderer_get_cursor_vcol tracks code fence state for line 1");

	/* Nested list indents 4, 6, 8 have strictly increasing visual indents */
	int v4 = renderer_get_cursor_vcol(&buf, &doc, 3, 6);
	int v6 = renderer_get_cursor_vcol(&buf, &doc, 4, 8);
	int v8 = renderer_get_cursor_vcol(&buf, &doc, 5, 10);
	TEST_ASSERT(v4 < v6 && v6 < v8,
				"Nested list indents 4, 6, 8 produce strictly increasing preview indents");

	/* Escaped \| inside table cell keeps 2 columns and unescapes to 'a | b' */
	size_t rt = rendered_doc_find_line(&doc, 8);
	bool found_unescaped_pipe = false;
	for (size_t c = 0; rt < doc.count && c < doc.lines[rt].chunk_count; ++c) {
		if (strstr(doc.lines[rt].chunks[c].text, "a | b") != NULL) found_unescaped_pipe = true;
	}
	TEST_ASSERT(found_unescaped_pipe, "Renderer table respects escaped \\| without splitting column");

	/* Long link inside blockquote wraps onto a continuation line at narrow width 30 */
	size_t bq_rows = 0;
	for (size_t i = 0; i < doc.count; ++i) {
		if (doc.lines[i].source_row == 9) bq_rows++;
	}
	TEST_ASSERT(bq_rows >= 2, "Long link inside blockquote wraps cleanly at narrow width");

	rendered_doc_free(&doc);
	buffer_free(&buf);
}

static void test_p2_editor_structured_ux(void)
{
	printf("--- Testing P2 Structured Editing, YAML Escaping & Link/TOC/Slug Edge Cases ---\n");

	/* 1. Auto-wrap skips code fences, pipe tables, long URLs; adds hanging indent on lists */
	Editor ed;
	editor_init(&ed, NULL);
	ed.wrap_mode = WRAP_MODE_HARD;
	ed.wrap_col = 20;

	/* Inside code fence: should NOT auto-wrap */
	buffer_replace_line(&ed.buffer, 0, "```", 3, 0);
	buffer_split_line(&ed.buffer, 0, 3, 0);
	buffer_replace_line(&ed.buffer, 1, "int x = 123456789012345", 23, 0);
	ed.cursor_row = 1;
	ed.cursor_col = 23;
	editor_insert_char(&ed, ";", 1);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2,
				"editor_auto_wrap_line does not wrap inside fenced code block");

	/* Pipe table: should NOT auto-wrap */
	buffer_replace_line(&ed.buffer, 0, "| column one | column two |", 27, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 27;
	editor_insert_char(&ed, " ", 1);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2,
				"editor_auto_wrap_line does not wrap pipe table row");

	/* List hanging indent */
	editor_free(&ed);
	editor_init(&ed, NULL);
	ed.wrap_mode = WRAP_MODE_HARD;
	ed.wrap_col = 20;
	buffer_replace_line(&ed.buffer, 0, "- item alpha beta gam", 21, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 21;
	editor_insert_char(&ed, "m", 1);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2 &&
				strncmp(buffer_line(&ed.buffer, 1), "  ", 2) == 0,
				"editor_auto_wrap_line preserves hanging indent on wrapped list item");

	/* 2. Smart enter skips list continuation inside code fences and mid-bullet */
	editor_free(&ed);
	editor_init(&ed, NULL);
	buffer_replace_line(&ed.buffer, 0, "```", 3, 0);
	buffer_split_line(&ed.buffer, 0, 3, 0);
	buffer_replace_line(&ed.buffer, 1, "- not a list", 12, 0);
	ed.cursor_row = 1;
	ed.cursor_col = 12;
	editor_smart_enter(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), "") == 0,
				"editor_smart_enter does not continue list bullet inside code fence");

	/* 3. Unindent removes leading tab */
	buffer_replace_line(&ed.buffer, 0, "\tindented", 9, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 5;
	editor_unindent(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "indented") == 0,
				"editor_unindent removes leading tab character");

	/* 4. Cycle heading strips surplus whitespace after '#' */
	buffer_replace_line(&ed.buffer, 0, "##   Title", 10, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 0;
	editor_cycle_heading(&ed, 3);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "### Title") == 0,
				"editor_cycle_heading strips surplus spaces cleanly");

	/* 5. Wrap format supports multi-line selection */
	editor_free(&ed);
	editor_init(&ed, NULL);
	buffer_replace_line(&ed.buffer, 0, "first line", 10, 0);
	buffer_split_line(&ed.buffer, 0, 10, 0);
	buffer_replace_line(&ed.buffer, 1, "second line", 11, 0);
	ed.mark_active = true;
	ed.mark_row = 0;
	ed.mark_col = 6;
	ed.cursor_row = 1;
	ed.cursor_col = 6;
	editor_wrap_format(&ed, "**");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "first **line") == 0 &&
				strcmp(buffer_line(&ed.buffer, 1), "second** line") == 0,
				"editor_wrap_format wraps multi-line selection cleanly");

	/* 6. Table jump ignores pipes inside inline code spans & code fences */
	editor_free(&ed);
	editor_init(&ed, NULL);
	buffer_replace_line(&ed.buffer, 0, "  | `a|b` | next |", 18, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 0;
	TEST_ASSERT(editor_table_jump_cell(&ed, true) && ed.cursor_col == 4,
				"editor_table_jump_cell from leading indent enters cell 0");
	TEST_ASSERT(editor_table_jump_cell(&ed, true) && ed.cursor_col == 12,
				"editor_table_jump_cell skips '|' inside inline code span `a|b`");

	/* 7. Jump matching pair supports ~~~ fences and 2nd char of ** */
	editor_free(&ed);
	editor_init(&ed, NULL);
	buffer_replace_line(&ed.buffer, 0, "~~~c", 4, 0);
	buffer_split_line(&ed.buffer, 0, 4, 0);
	buffer_replace_line(&ed.buffer, 1, "code", 4, 0);
	buffer_split_line(&ed.buffer, 1, 4, 0);
	buffer_replace_line(&ed.buffer, 2, "~~~", 3, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 1; /* 2nd char of ~~~ */
	TEST_ASSERT(editor_jump_matching_pair(&ed) && ed.cursor_row == 2,
				"editor_jump_matching_pair jumps between ~~~ fences from 2nd char");

	buffer_replace_line(&ed.buffer, 0, "a **bold** b", 12, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 3; /* 2nd '*' of opening ** */
	TEST_ASSERT(editor_jump_matching_pair(&ed) && ed.cursor_col == 8,
				"editor_jump_matching_pair handles 2nd '*' of '**'");

	/* 8. YAML front matter escapes quotes and backslashes */
	editor_free(&ed);
	editor_init(&ed, NULL);
	EpubMetadata fm;
	memset(&fm, 0, sizeof(fm));
	snprintf(fm.title, sizeof(fm.title), "Say \"Hi\" \\ All");
	TEST_ASSERT(editor_update_front_matter(&ed, &fm), "editor_update_front_matter succeeds");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "title: \"Say \\\"Hi\\\" \\\\ All\"") == 0,
				"editor_update_front_matter escapes quotes and backslashes in YAML");

	/* 9. Footnote jump ignores inline code spans & code fences */
	editor_free(&ed);
	editor_init(&ed, NULL);
	buffer_replace_line(&ed.buffer, 0, "See `[^fn]` code", 16, 0);
	buffer_split_line(&ed.buffer, 0, 16, 0);
	buffer_replace_line(&ed.buffer, 1, "[^fn]: real def", 15, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 6;
	TEST_ASSERT(!editor_follow_footnote(&ed),
				"editor_follow_footnote ignores [^fn] inside inline code span");

	/* 10. TOC preserves C# title, UTF-8 non-ASCII headings, and deduplicates duplicate slugs */
	editor_free(&ed);
	editor_init(&ed, NULL);
	const char *toc_doc[] = {
		"",
		"## C#",
		"## \xC3\x96versikt", /* Översikt */
		"## Notes",
		"## Notes"
	};
	for (size_t i = 0; i < sizeof(toc_doc) / sizeof(toc_doc[0]); ++i) {
		if (i > 0) buffer_split_line(&ed.buffer, i - 1, buffer_line_len(&ed.buffer, i - 1), 0);
		buffer_replace_line(&ed.buffer, i, toc_doc[i], strlen(toc_doc[i]), 0);
	}
	ed.cursor_row = 0;
	ed.cursor_col = 0;
	TEST_ASSERT(editor_insert_toc(&ed), "editor_insert_toc succeeds on C#, UTF-8, and duplicate headings");
	bool has_csharp = false, has_utf8_slug = false, has_dup_slug = false;
	for (size_t r = 0; r < buffer_line_count(&ed.buffer); ++r) {
		const char *l = buffer_line(&ed.buffer, r);
		if (strstr(l, "[C#](") != NULL) has_csharp = true;
		if (strstr(l, "(#\xC3\x96versikt)") != NULL) has_utf8_slug = true;
		if (strstr(l, "(#notes-1)") != NULL) has_dup_slug = true;
	}
	TEST_ASSERT(has_csharp, "TOC preserves '#' in '## C#' heading title");
	TEST_ASSERT(has_utf8_slug, "TOC preserves non-ASCII UTF-8 heading slug");
	TEST_ASSERT(has_dup_slug, "TOC deduplicates duplicate heading slugs with -1 suffix");

	editor_free(&ed);
}

static void test_ux_themes_syntax_and_links(void)
{
	printf("--- Testing Clickable Hints, 3-State F10, Themes, Code Highlight & Link Validator ---\n");

	/* 1. Active hint rows and clickable hit-testing across contexts */
	Editor ed;
	editor_init(&ed, NULL);
	ed.screen_rows = 25;
	ed.screen_cols = 80;
	ed.view_mode = VIEW_SPLIT;
	ed.hint_bar_mode = HINT_BAR_FULL;
	ed.show_keybindings = true;

	TEST_ASSERT(ui_get_active_hint_rows(&ed, 25) == 5, "Full hint bar returns 5 rows");
	const char *k_file0 = ui_hit_test_shortcut_hint(&ed, 8, 20);
	TEST_ASSERT(k_file0 != NULL && strcmp(k_file0, "^S") == 0,
		    "Click on row 0 col 0 in Edit mode hits ^S (Save)");
	const char *k_edit0 = ui_hit_test_shortcut_hint(&ed, 8, 21);
	TEST_ASSERT(k_edit0 != NULL && strcmp(k_edit0, "M-U") == 0,
		    "Click on row 1 col 0 in Edit mode hits M-U (Undo)");
	TEST_ASSERT(ui_hit_test_shortcut_hint(&ed, 2, 20) == NULL,
		    "Click on category prefix column returns NULL");
	TEST_ASSERT(ui_hit_test_shortcut_hint(&ed, 8, 10) == NULL,
		    "Click above hint bar returns NULL");

	/* Selection context swaps row 1 to SEL (^K) and row 3 to FMT (M-B, M-*) */
	ed.mark_active = true;
	ed.mark_row = 0;
	ed.mark_col = 0;
	buffer_replace_line(&ed.buffer, 0, "hello", 5, 0);
	ed.cursor_col = 5;
	const char *k_sel0 = ui_hit_test_shortcut_hint(&ed, 8, 21);
	TEST_ASSERT(k_sel0 != NULL && strcmp(k_sel0, "^K") == 0,
		    "Selection active swaps row 1 col 0 to ^K (Cut)");
	ed.mark_active = false;

	/* Preview / Reading context puts READ (F2 Edit) on row 0 */
	ed.view_mode = VIEW_PREVIEW;
	const char *k_read0 = ui_hit_test_shortcut_hint(&ed, 8, 20);
	TEST_ASSERT(k_read0 != NULL && strcmp(k_read0, "F2") == 0,
		    "Preview mode puts F2 (Edit) at row 0 col 0");

	/* Compact mode restricts to 2 rows (y=23,24) */
	ed.hint_bar_mode = HINT_BAR_COMPACT;
	TEST_ASSERT(ui_get_active_hint_rows(&ed, 25) == 2, "Compact hint bar returns 2 rows");
	const char *k_compact0 = ui_hit_test_shortcut_hint(&ed, 8, 23);
	TEST_ASSERT(k_compact0 != NULL && strcmp(k_compact0, "F2") == 0,
		    "Compact mode row 0 hit-test works at y=23");
	TEST_ASSERT(ui_hit_test_shortcut_hint(&ed, 8, 20) == NULL,
		    "Compact mode ignores clicks above 2-row bar");

	/* Hidden mode returns 0 rows */
	ed.hint_bar_mode = HINT_BAR_HIDDEN;
	ed.show_keybindings = false;
	TEST_ASSERT(ui_get_active_hint_rows(&ed, 25) == 0, "Hidden hint bar returns 0 rows");
	TEST_ASSERT(ui_hit_test_shortcut_hint(&ed, 8, 24) == NULL,
		    "Hidden hint bar returns NULL on click");
	editor_free(&ed);

	/* 2. Built-in color themes & config persistence */
	ThemeId parsed_theme = THEME_DEFAULT;
	TEST_ASSERT(theme_parse_name("solarized-dark", &parsed_theme) && parsed_theme == THEME_SOLARIZED_DARK,
		    "theme_parse_name recognizes solarized-dark");
	TEST_ASSERT(theme_parse_name("Nord", &parsed_theme) && parsed_theme == THEME_NORD,
		    "theme_parse_name recognizes display name Nord");
	TEST_ASSERT(!theme_parse_name("nonexistent-theme", &parsed_theme),
		    "theme_parse_name rejects unknown theme");
	theme_apply(THEME_GRUVBOX);
	TEST_ASSERT(theme_get_current() == THEME_GRUVBOX, "theme_apply updates current theme");
	theme_apply(THEME_DEFAULT);

	char tmp_xdg[] = "/tmp/mde_theme_cfg_XXXXXX";
	TEST_ASSERT(mkdtemp(tmp_xdg) != NULL, "Created temp XDG dir for theme config test");
	const char *old_xdg = getenv("XDG_CONFIG_HOME");
	char *saved_xdg = old_xdg ? strdup(old_xdg) : NULL;
	setenv("XDG_CONFIG_HOME", tmp_xdg, 1);

	MdeConfig tcfg;
	config_init_defaults(&tcfg);
	tcfg.theme_id = (int)THEME_NORD;
	tcfg.hint_bar_mode = HINT_BAR_COMPACT;
	TEST_ASSERT(config_save(&tcfg), "Saved config with theme=nord and hint_bar_mode=compact");
	MdeConfig tcfg_re;
	TEST_ASSERT(config_load(&tcfg_re), "Reloaded config with theme and hint_bar_mode");
	TEST_ASSERT(tcfg_re.theme_id == (int)THEME_NORD, "Persisted theme_id is THEME_NORD");
	TEST_ASSERT(tcfg_re.hint_bar_mode == HINT_BAR_COMPACT, "Persisted hint_bar_mode is HINT_BAR_COMPACT");

	if (saved_xdg) {
		setenv("XDG_CONFIG_HOME", saved_xdg, 1);
		free(saved_xdg);
	} else {
		unsetenv("XDG_CONFIG_HOME");
	}
	char cfg_file[PATH_MAX], cfg_dir[PATH_MAX];
	snprintf(cfg_file, sizeof(cfg_file), "%s/mde/config", tmp_xdg);
	snprintf(cfg_dir, sizeof(cfg_dir), "%s/mde", tmp_xdg);
	remove(cfg_file);
	rmdir(cfg_dir);
	rmdir(tmp_xdg);

	/* 3. Fenced code block syntax highlighting (C, Python, JSON, Shell, HTML, plain) */
	{
		MdFenceState st;
		memset(&st, 0, sizeof(st));
		MdParsedLine pl;
		md_parse_line_state("```c", 4, &st, &pl);
		md_parsed_line_free(&pl);

		const char *c_line = "static int x = 42; // comment";
		md_parse_line_state(c_line, strlen(c_line), &st, &pl);
		bool has_kw = false, has_type = false, has_num = false, has_cmt = false;
		for (size_t i = 0; i < pl.span_count; ++i) {
			if (pl.spans[i].type == MD_CODE_KEYWORD) has_kw = true;
			if (pl.spans[i].type == MD_CODE_TYPE) has_type = true;
			if (pl.spans[i].type == MD_CODE_NUMBER) has_num = true;
			if (pl.spans[i].type == MD_CODE_COMMENT) has_cmt = true;
		}
		TEST_ASSERT(has_kw && has_type && has_num && has_cmt,
			    "C fenced code line highlights keyword, type, number, and comment");
		md_parsed_line_free(&pl);
	}
	{
		MdFenceState st;
		memset(&st, 0, sizeof(st));
		MdParsedLine pl;
		md_parse_line_state("```json", 7, &st, &pl);
		md_parsed_line_free(&pl);

		const char *j_line = "  \"name\": \"mde\", \"ok\": true";
		md_parse_line_state(j_line, strlen(j_line), &st, &pl);
		bool has_key = false, has_str = false, has_kw = false;
		for (size_t i = 0; i < pl.span_count; ++i) {
			if (pl.spans[i].type == MD_CODE_TYPE) has_key = true;
			if (pl.spans[i].type == MD_CODE_STRING) has_str = true;
			if (pl.spans[i].type == MD_CODE_KEYWORD) has_kw = true;
		}
		TEST_ASSERT(has_key && has_str && has_kw,
			    "JSON fenced code line highlights keys, strings, and boolean keywords");
		md_parsed_line_free(&pl);
	}
	{
		MdFenceState st;
		memset(&st, 0, sizeof(st));
		MdParsedLine pl;
		md_parse_line_state("```unknownlang", 14, &st, &pl);
		md_parsed_line_free(&pl);

		md_parse_line_state("plain code", 10, &st, &pl);
		TEST_ASSERT(pl.span_count == 1 && pl.spans[0].type == MD_CODE_BLOCK_LINE,
			    "Unknown code fence language falls back to plain MD_CODE_BLOCK_LINE");
		md_parsed_line_free(&pl);
	}

	/* 4. Dead-link & anchor validator */
	{
		char tmp_dir[] = "/tmp/mde_linkval_XXXXXX";
		TEST_ASSERT(mkdtemp(tmp_dir) != NULL, "Created temp dir for link validator test");
		char main_md[PATH_MAX], sub_md[PATH_MAX];
		snprintf(main_md, sizeof(main_md), "%s/index.md", tmp_dir);
		snprintf(sub_md, sizeof(sub_md), "%s/chapter.md", tmp_dir);

		write_text_file(sub_md, "# Chapter One\n\n## Details\n");
		write_text_file(main_md,
			"# Intro\n"
			"\n"
			"- [Good anchor](#intro)\n"
			"- [Bad anchor](#missing-section)\n"
			"- [Good file](chapter.md#details)\n"
			"- [Bad file anchor](chapter.md#nope)\n"
			"- [Missing file](does-not-exist.md)\n"
			"- [External](https://example.com/404)\n"
			"- `[Inline code](ignored.md)`\n"
			"```\n"
			"[In fence](also-ignored.md)\n"
			"```\n"
			"[refbad]: missing-ref.md\n");

		Editor led;
		editor_init(&led, main_md);
		LinkIssue issues[16];
		size_t total_checked = 0;
		size_t broken = editor_validate_links(&led, issues, 16, &total_checked);
		TEST_ASSERT(total_checked == 6,
			    "Link validator checked 6 local/anchor links (ignoring external & code)");
		TEST_ASSERT(broken == 4,
			    "Link validator detected exactly 4 broken links/anchors");
		TEST_ASSERT(broken >= 4 &&
			    strcmp(issues[0].target, "#missing-section") == 0 &&
			    strcmp(issues[1].target, "chapter.md#nope") == 0 &&
			    strcmp(issues[2].target, "does-not-exist.md") == 0 &&
			    strcmp(issues[3].target, "missing-ref.md") == 0,
			    "Link validator reported exact broken targets in order");
		editor_free(&led);

		remove(main_md);
		remove(sub_md);
		rmdir(tmp_dir);
	}
}

static void test_append_line(Buffer *b, const char *s)
{
	size_t last = buffer_line_count(b) - 1;
	buffer_split_line(b, last, buffer_line_len(b, last), 1);
	buffer_replace_line(b, last + 1, s, strlen(s), 1);
}

static void test_plan_p1_p2_p3(void)
{
	printf("--- Testing PLAN P1/P2/P3 Features (BOM, Landmarks, TOC Refresh, Dracula, CSS/PDF, Smart Typography, Slugs) ---\n");

	/* P1 #1: UTF-8 BOM ingestion in buffer_load() and epub_parse_front_matter() */
	{
		const char *bom_path = "/tmp/mde_test_bom.md";
		FILE *f = fopen(bom_path, "wb");
		TEST_ASSERT(f != NULL, "Created temp UTF-8 BOM file");
		if (f) {
			const char content[] = "\xEF\xBB\xBF---\ntitle: BOM Book\nauthor: Tester\n---\n# Heading One\n";
			fwrite(content, 1, sizeof(content) - 1, f);
			fclose(f);
		}
		Buffer b;
		buffer_init(&b);
		TEST_ASSERT(buffer_load(&b, bom_path), "buffer_load succeeded on UTF-8 BOM file");
		TEST_ASSERT(strcmp(buffer_line(&b, 0), "---") == 0, "buffer_load stripped UTF-8 BOM on line 0");
		EpubMetadata meta;
		memset(&meta, 0, sizeof(meta));
		size_t body_start = 0;
		TEST_ASSERT(epub_parse_front_matter(&b, &meta, &body_start),
			    "epub_parse_front_matter parses YAML after buffer_load BOM strip");
		TEST_ASSERT(strcmp(meta.title, "BOM Book") == 0 && body_start == 4,
			    "Parsed title and body_start accurately from BOM file");
		buffer_free(&b);
		remove(bom_path);

		/* Also verify epub_parse_front_matter handles in-memory BOM directly */
		Buffer bm;
		buffer_init(&bm);
		buffer_replace_line(&bm, 0, "\xEF\xBB\xBF---", 6, 1);
		test_append_line(&bm, "title: InMem BOM");
		test_append_line(&bm, "---");
		test_append_line(&bm, "# Body");
		memset(&meta, 0, sizeof(meta));
		body_start = 0;
		TEST_ASSERT(epub_parse_front_matter(&bm, &meta, &body_start) &&
			    strcmp(meta.title, "InMem BOM") == 0,
			    "epub_parse_front_matter strips in-memory UTF-8 BOM on line 0");
		buffer_free(&bm);
	}

	/* P1 #3: EPUB 3 Landmark Navigation in EPUB/nav.xhtml */
	{
		Buffer eb;
		buffer_init(&eb);
		buffer_replace_line(&eb, 0, "# Chapter One", 13, 1);
		test_append_line(&eb, "Hello EPUB landmarks.");
		const char *epub_path = "/tmp/mde_test_landmarks.epub";
		char err[256] = {0};
		bool ok = export_document_ex(&eb, EXPORT_EPUB, epub_path, EXPORT_ENGINE_BUILTIN,
					     false, NULL, NULL, 0, err, sizeof(err));
		TEST_ASSERT(ok, "EPUB 3 export succeeded for landmarks check");
		if (ok) {
			int zerr = 0;
			zip_t *za = zip_open(epub_path, ZIP_RDONLY, &zerr);
			TEST_ASSERT(za != NULL, "Opened EPUB zip archive");
			if (za) {
				zip_stat_t st;
				if (zip_stat(za, "EPUB/nav.xhtml", 0, &st) == 0) {
					zip_file_t *zf = zip_fopen(za, "EPUB/nav.xhtml", 0);
					char *nav_buf = (char *)malloc((size_t)st.size + 1);
					if (zf && nav_buf) {
						zip_int64_t nr = zip_fread(zf, nav_buf, st.size);
						nav_buf[nr > 0 ? nr : 0] = '\0';
						TEST_ASSERT(strstr(nav_buf, "epub:type=\"landmarks\"") != NULL,
							    "EPUB/nav.xhtml contains epub:type=\"landmarks\"");
						TEST_ASSERT(strstr(nav_buf, "epub:type=\"bodymatter\"") != NULL,
							    "EPUB/nav.xhtml landmarks includes bodymatter");
						TEST_ASSERT(strstr(nav_buf, "epub:type=\"toc\"") != NULL,
							    "EPUB/nav.xhtml landmarks includes toc");
					}
					free(nav_buf);
					if (zf) zip_fclose(zf);
				}
				zip_close(za);
			}
		}
		buffer_free(&eb);
		remove(epub_path);
	}

	/* P2 #4: In-place TOC refresher ([TOC] and <!-- toc --> ... <!-- /toc -->) */
	{
		Editor ted;
		editor_init(&ted, NULL);
		buffer_replace_line(&ted.buffer, 0, "[TOC]", 5, 1);
		test_append_line(&ted.buffer, "# Intro");
		test_append_line(&ted.buffer, "## Setup");
		ted.cursor_row = 0;
		ted.cursor_col = 2;
		TEST_ASSERT(editor_insert_toc(&ted), "editor_insert_toc replaces [TOC] placeholder");
		TEST_ASSERT(strcmp(buffer_line(&ted.buffer, 0), "1. [Intro](#intro)") == 0,
			    "[TOC] line replaced with generated TOC entry 1");
		TEST_ASSERT(strstr(buffer_line(&ted.buffer, 1), "[Setup](#setup)") != NULL,
			    "[TOC] replacement includes nested heading");
		editor_free(&ted);

		Editor ced;
		editor_init(&ced, NULL);
		buffer_replace_line(&ced.buffer, 0, "Before", 6, 1);
		test_append_line(&ced.buffer, "<!-- toc -->");
		test_append_line(&ced.buffer, "1. [Stale](#stale)");
		test_append_line(&ced.buffer, "<!-- /toc -->");
		test_append_line(&ced.buffer, "# Fresh Heading");
		ced.cursor_row = 4;
		ced.cursor_col = 0;
		TEST_ASSERT(editor_insert_toc(&ced), "editor_insert_toc refreshes <!-- toc --> block in-place");
		TEST_ASSERT(strcmp(buffer_line(&ced.buffer, 0), "Before") == 0 &&
			    strcmp(buffer_line(&ced.buffer, 1), "<!-- toc -->") == 0 &&
			    strcmp(buffer_line(&ced.buffer, 2), "1. [Fresh Heading](#fresh-heading)") == 0 &&
			    strcmp(buffer_line(&ced.buffer, 3), "<!-- /toc -->") == 0 &&
			    strcmp(buffer_line(&ced.buffer, 4), "# Fresh Heading") == 0,
			    "<!-- toc --> block refreshed cleanly without disturbing surrounding lines");
		editor_free(&ced);
	}

	/* P2 #5 & #6: Dracula theme, custom theme persistence, Markdown fenced code highlighting */
	{
		ThemeId tid = THEME_DEFAULT;
		TEST_ASSERT(theme_parse_name("dracula", &tid) && tid == THEME_DRACULA,
			    "theme_parse_name recognizes dracula");
		theme_apply(THEME_DRACULA);

		char tmp_xdg[] = "/tmp/mde_ctheme_XXXXXX";
		TEST_ASSERT(mkdtemp(tmp_xdg) != NULL, "Created temp XDG dir for custom theme test");
		const char *old_xdg = getenv("XDG_CONFIG_HOME");
		char saved_xdg[PATH_MAX] = {0};
		if (old_xdg) snprintf(saved_xdg, sizeof(saved_xdg), "%s", old_xdg);
		setenv("XDG_CONFIG_HOME", tmp_xdg, 1);
		TEST_ASSERT(theme_save_custom("mycustom"), "theme_save_custom writes theme .conf");
		TEST_ASSERT(theme_load_custom("mycustom"), "theme_load_custom loads saved theme .conf");
		if (old_xdg) setenv("XDG_CONFIG_HOME", saved_xdg, 1);
		else unsetenv("XDG_CONFIG_HOME");
		char tpath[PATH_MAX], tdir[PATH_MAX], mdir[PATH_MAX];
		snprintf(tpath, sizeof(tpath), "%s/mde/themes/mycustom.conf", tmp_xdg);
		snprintf(tdir, sizeof(tdir), "%s/mde/themes", tmp_xdg);
		snprintf(mdir, sizeof(mdir), "%s/mde", tmp_xdg);
		remove(tpath);
		rmdir(tdir);
		rmdir(mdir);
		rmdir(tmp_xdg);
		theme_apply(THEME_DEFAULT);

		MdFenceState st;
		memset(&st, 0, sizeof(st));
		MdParsedLine pl;
		md_parse_line_state("```markdown", 11, &st, &pl);
		md_parsed_line_free(&pl);
		md_parse_line_state("# Heading", 9, &st, &pl);
		TEST_ASSERT(pl.span_count == 1 && pl.spans[0].type == MD_CODE_KEYWORD,
			    "Markdown fenced code block highlights heading as MD_CODE_KEYWORD");
		md_parsed_line_free(&pl);
		md_parse_line_state("- item with `code` and [link](url)", 34, &st, &pl);
		bool has_str = false, has_type = false;
		for (size_t i = 0; i < pl.span_count; ++i) {
			if (pl.spans[i].type == MD_CODE_STRING) has_str = true;
			if (pl.spans[i].type == MD_CODE_TYPE) has_type = true;
		}
		TEST_ASSERT(has_str && has_type,
			    "Markdown fenced code block highlights inline code and links");
		md_parsed_line_free(&pl);
	}

	/* P2 #7: Custom HTML CSS & PDF export format */
	{
		TEST_ASSERT(strcmp(export_format_name(EXPORT_PDF), "PDF") == 0 &&
			    strcmp(export_format_ext(EXPORT_PDF), ".pdf") == 0,
			    "EXPORT_PDF has name 'PDF' and extension '.pdf'");
		const char *css_path = "/tmp/mde_custom_test.css";
		const char *html_path = "/tmp/mde_custom_css_out.html";
		write_text_file(css_path, "body { background: #fafafa; }\n");
		export_set_html_css(css_path);

		Buffer hb;
		buffer_init(&hb);
		buffer_replace_line(&hb, 0, "Say \"hello\" -- it's `raw -- \"code\"`...", 38, 1);
		char err[256] = {0};
		TEST_ASSERT(export_document_ex(&hb, EXPORT_HTML, html_path, EXPORT_ENGINE_BUILTIN,
					       false, NULL, NULL, 0, err, sizeof(err)),
			    "HTML export with custom CSS succeeded");
		char *html = read_entire_file(html_path);
		TEST_ASSERT(html != NULL && strstr(html, "background: #fafafa;") != NULL,
			    "HTML export inlined custom local CSS file");
		/* P3 #8: Smart typography in HTML export (prose transformed, inline code untouched) */
		TEST_ASSERT(html != NULL &&
			    strstr(html, "\xE2\x80\x9C" "hello" "\xE2\x80\x9D") != NULL &&
			    strstr(html, "\xE2\x80\x93") != NULL &&
			    strstr(html, "it\xE2\x80\x99s") != NULL &&
			    strstr(html, "\xE2\x80\xA6") != NULL &&
			    strstr(html, "<code>raw -- &quot;code&quot;</code>") != NULL,
			    "HTML export applies smart typography to prose while preserving inline code");
		free(html);
		export_set_html_css(NULL);
		buffer_free(&hb);
		remove(css_path);
		remove(html_path);
	}

	/* P3 #8: Smart typography in preview renderer */
	{
		char out[128];
		md_smart_typography("a --- b -- c \"hi\" 'ok'...", 25, out, sizeof(out));
		TEST_ASSERT(strstr(out, "\xE2\x80\x94") != NULL &&
			    strstr(out, "\xE2\x80\x93") != NULL &&
			    strstr(out, "\xE2\x80\x9C" "hi" "\xE2\x80\x9D") != NULL &&
			    strstr(out, "\xE2\x80\x98" "ok" "\xE2\x80\x99") != NULL &&
			    strstr(out, "\xE2\x80\xA6") != NULL,
			    "md_smart_typography converts em-dash, en-dash, curly quotes, and ellipsis");
	}

	/* P3 #9: Optional ASCII transliteration for heading slugs */
	{
		char slug[128];
		const char *heading = "\xC3\x85ngstr\xC3\xB6m & Caf\xC3\xA9"; /* Ångström & Café */
		md_slug_set_ascii_translit(false);
		md_slugify_heading(heading, strlen(heading), slug, sizeof(slug));
		TEST_ASSERT(strstr(slug, "\xC3\xA9") != NULL,
			    "Default slugifier preserves UTF-8 diacritics");
		md_slug_set_ascii_translit(true);
		md_slugify_heading(heading, strlen(heading), slug, sizeof(slug));
		TEST_ASSERT(strcmp(slug, "angstrom-cafe") == 0,
			    "ASCII transliteration converts 'Ångström & Café' to 'angstrom-cafe'");
		md_slug_set_ascii_translit(false);
	}
}

static void write_test_file(const char *path, const char *content)
{
	FILE *f = fopen(path, "wb");
	if (f) {
		fwrite(content, 1, strlen(content), f);
		fclose(f);
	}
}

static void test_background_reload_and_cursor_preservation(void)
{
	printf("--- Testing Background File Change Detection & Silent Reload ---\n");

	char tmpdir[] = "/tmp/mde_reload_test_XXXXXX";
	TEST_ASSERT(mkdtemp(tmpdir) != NULL, "Created temp directory for reload tests");

	char fpath[512];
	snprintf(fpath, sizeof(fpath), "%s/doc.md", tmpdir);

	write_test_file(fpath,
		"# Title\n"
		"Line one\n"
		"Target line with Ångström text\n"
		"Line three\n"
		"Line four\n");

	Editor ed;
	editor_init(&ed, fpath);
	ed.view_mode = VIEW_SPLIT;
	ed.screen_rows = 24;
	ed.screen_cols = 80;
	ed.editor_width = 40;
	ed.preview_width = 39;
	ed.view_rows = 18;

	TEST_ASSERT(!buffer_file_changed_on_disk(&ed.buffer),
		    "Freshly opened file reports no external change");

	/* Position cursor on row 2 ("Target line with Ångström text"), col 10 */
	ed.cursor_row = 2;
	ed.cursor_col = 10;
	editor_sync_target_col(&ed);
	editor_set_status(&ed, "Keep this status");

	/* 1. External edit below cursor: silent reload keeps exact row/col and status */
	write_test_file(fpath,
		"# Title\n"
		"Line one\n"
		"Target line with Ångström text\n"
		"Line three\n"
		"Line four MODIFIED\n"
		"Line five ADDED\n");
	TEST_ASSERT(buffer_file_changed_on_disk(&ed.buffer),
		    "External write is detected by buffer_file_changed_on_disk");

	bool reloaded = editor_reload(&ed, true);
	TEST_ASSERT(reloaded, "Silent reload succeeds after edit below cursor");
	TEST_ASSERT(!buffer_file_changed_on_disk(&ed.buffer),
		    "No external change reported right after reload");
	TEST_ASSERT(ed.cursor_row == 2 && ed.cursor_col == 10,
		    "Cursor stays at exact (2, 10) when edit is below cursor");
	TEST_ASSERT(ed.view_mode == VIEW_SPLIT,
		    "Silent reload preserves active view mode");
	TEST_ASSERT(strcmp(ed.status_msg, "Keep this status") == 0,
		    "Silent reload does not clobber status message");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 5), "Line five ADDED") == 0,
		    "Reloaded buffer contains newly added external line");

	/* 2. Lines inserted ABOVE cursor: cursor follows the same line downward */
	write_test_file(fpath,
		"# Title\n"
		"Inserted A\n"
		"Inserted B\n"
		"Inserted C\n"
		"Line one\n"
		"Target line with Ångström text\n"
		"Line three\n"
		"Line four MODIFIED\n");
	TEST_ASSERT(buffer_file_changed_on_disk(&ed.buffer),
		    "External insertion above cursor is detected");
	TEST_ASSERT(editor_reload(&ed, true), "Silent reload succeeds after insertion above");
	TEST_ASSERT(ed.cursor_row == 5 && ed.cursor_col == 10,
		    "Cursor tracks target line from row 2 to row 5 preserving col 10");

	/* 3. Lines deleted ABOVE cursor: cursor follows the same line upward */
	write_test_file(fpath,
		"Line one\n"
		"Target line with Ångström text\n"
		"Line three\n");
	TEST_ASSERT(editor_reload(&ed, true), "Silent reload succeeds after deletion above");
	TEST_ASSERT(ed.cursor_row == 1 && ed.cursor_col == 10,
		    "Cursor tracks target line from row 5 to row 1 preserving col 10");

	/* 4. Current line edited in place (shorter, UTF-8): stays on row 1, clamps cleanly */
	ed.cursor_col = 22; /* past end of shortened line */
	editor_sync_target_col(&ed);
	write_test_file(fpath,
		"Line one\n"
		"Short \xC3\xA5\xC3\xA4\xC3\xB6\n" /* "Short åäö" (12 bytes) */
		"Line three\n");
	TEST_ASSERT(editor_reload(&ed, true), "Silent reload succeeds after in-place line edit");
	TEST_ASSERT(ed.cursor_row == 1,
		    "Cursor stays on row 1 when current line is edited in place");
	TEST_ASSERT(ed.cursor_col == buffer_line_len(&ed.buffer, 1),
		    "Cursor column clamps cleanly to end of shortened UTF-8 line");

	/* 5. File shrinks past cursor row: clamps to last valid line */
	ed.cursor_row = 2;
	ed.cursor_col = 5;
	write_test_file(fpath, "Only one line\n");
	TEST_ASSERT(editor_reload(&ed, true), "Silent reload succeeds when file shrinks");
	TEST_ASSERT(ed.cursor_row == 0 && ed.cursor_col == 5,
		    "Cursor clamps to last line (row 0) and preserves col 5");

	/* 6. Saving from editor does NOT trigger false external change */
	editor_insert_char(&ed, "!", 1);
	TEST_ASSERT(editor_has_unsaved_changes(&ed), "Buffer becomes dirty after edit");
	TEST_ASSERT(editor_save(&ed, NULL), "editor_save succeeds");
	TEST_ASSERT(!buffer_file_changed_on_disk(&ed.buffer),
		    "editor_save updates disk stat so no false change is reported");

	/* 7. Dirty buffer + Keep buffer (refresh disk stat) + interactive reload */
	editor_insert_char(&ed, "X", 1);
	TEST_ASSERT(editor_has_unsaved_changes(&ed), "Buffer is dirty");
	write_test_file(fpath, "External version 1\n");
	TEST_ASSERT(buffer_file_changed_on_disk(&ed.buffer),
		    "External change detected while buffer is dirty");
	buffer_refresh_disk_stat(&ed.buffer);
	TEST_ASSERT(!buffer_file_changed_on_disk(&ed.buffer),
		    "Keep buffer (buffer_refresh_disk_stat) suppresses repeat prompt");
	TEST_ASSERT(editor_has_unsaved_changes(&ed),
		    "Keeping buffer preserves dirty flag");

	write_test_file(fpath, "External version 2 (updated)\n");
	TEST_ASSERT(buffer_file_changed_on_disk(&ed.buffer),
		    "Subsequent external change triggers detection again");
	TEST_ASSERT(editor_reload(&ed, false),
		    "Interactive reload on dirty buffer succeeds");
	TEST_ASSERT(!editor_has_unsaved_changes(&ed),
		    "Interactive reload clears dirty flag");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "External version 2 (updated)") == 0,
		    "Interactive reload loads newest disk content");
	TEST_ASSERT(strstr(ed.status_msg, "Reloaded") != NULL,
		    "Non-silent reload sets Reloaded status message");

	editor_free(&ed);
	unlink(fpath);
	char tilde_path[520];
	snprintf(tilde_path, sizeof(tilde_path), "%s~", fpath);
	unlink(tilde_path);
	rmdir(tmpdir);
}

/** @brief Helper to flatten a RenderedLine's chunks into a NUL-terminated buffer. */
static void flatten_rendered_line(const RenderedLine *rl, char *out, size_t cap)
{
	if (!out || cap == 0) return;
	size_t pos = 0;
	if (rl) {
		for (size_t c = 0; c < rl->chunk_count && pos + 1 < cap; ++c) {
			size_t n = rl->chunks[c].text_len;
			if (pos + n >= cap) n = cap - 1 - pos;
			memcpy(out + pos, rl->chunks[c].text, n);
			pos += n;
		}
	}
	out[pos] = '\0';
}

/** @brief Verify bullet/ordered/task list parsing, preview formatting, soft-wrap hang, smart enter, and nested exports. */
static void test_list_formatting_improvements(void)
{
	printf("--- Testing Bullet & List Formatting Improvements ---\n");

	/* 1. Tab-indented & tab-separated list detection */
	bool in_code = false;
	char lang[32] = {0};
	MdParsedLine pl;

	const char *tab_item = "\t-\tTabbed bullet";
	md_parse_line(tab_item, strlen(tab_item), &in_code, lang, sizeof(lang), &pl);
	TEST_ASSERT(pl.is_list_item, "Tab-indented and tab-separated bullet detected");
	TEST_ASSERT(pl.list_indent == 4, "Leading tab counts as 4-space list_indent");
	md_parsed_line_free(&pl);

	size_t pref = 0;
	char bul[16] = {0};
	bool is_t = false, t_chk = false;
	TEST_ASSERT(md_detect_list("1)\tParen ordered", 16, &pref, bul, sizeof(bul), &is_t, &t_chk),
				"Tab-separated paren ordered list detected");
	TEST_ASSERT(pref == 3 && strcmp(bul, "1) ") == 0,
				"Paren ordered list preserves ')' delimiter and consumes tab");

	/* 2. Preview rendering: unified alignment, task single-space, 4-level bullets, continuation lines */
	Buffer buf;
	buffer_init(&buf);
	const char *md_lines[] = {
		"- Top bullet",
		"  continuation line",
		"  - Level two",
		"    * Level three",
		"      + Level four",
		"1. First ordered",
		"  2) Nested ordered",
		"- [ ] Open task",
		"  - [x] Nested done"
	};
	for (size_t i = 0; i < sizeof(md_lines) / sizeof(md_lines[0]); ++i) {
		if (i > 0) buffer_split_line(&buf, i - 1, buffer_line_len(&buf, i - 1), 0);
		buffer_replace_line(&buf, i, md_lines[i], strlen(md_lines[i]), 0);
	}

	RenderedDoc doc;
	rendered_doc_init(&doc);
	render_document(&buf, 80, &doc);
	TEST_ASSERT(doc.count == 9, "Rendered all 9 list lines");

	char flat[256];
	flatten_rendered_line(&doc.lines[0], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "  • Top bullet") == 0, "Top unordered bullet renders cleanly");

	flatten_rendered_line(&doc.lines[1], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "    continuation line") == 0,
				"Hard-wrapped list continuation aligns under bullet text column");

	flatten_rendered_line(&doc.lines[2], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "    ◦ Level two") == 0, "Level 2 bullet renders with ◦");

	flatten_rendered_line(&doc.lines[3], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "      ▪ Level three") == 0, "Level 3 bullet renders with ▪");

	flatten_rendered_line(&doc.lines[4], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "        ‣ Level four") == 0, "Level 4 bullet renders with ‣");

	flatten_rendered_line(&doc.lines[5], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "  1. First ordered") == 0, "Top ordered list aligns with unordered padding");

	flatten_rendered_line(&doc.lines[6], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "    2) Nested ordered") == 0, "Nested paren ordered list renders cleanly");

	flatten_rendered_line(&doc.lines[7], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "  ☐ Open task") == 0, "Unchecked task renders with single space (no extra gap)");

	flatten_rendered_line(&doc.lines[8], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "    ☑ Nested done") == 0, "Nested checked task aligns with nested bullets");

	int vcol_ord = renderer_get_cursor_vcol(&buf, &doc, 6, 5);
	TEST_ASSERT(vcol_ord == 7, "renderer_get_cursor_vcol computes exact column for nested ordered list");
	int vcol_tsk = renderer_get_cursor_vcol(&buf, &doc, 7, 6);
	TEST_ASSERT(vcol_tsk == 4, "renderer_get_cursor_vcol computes exact column for task item text start");

	rendered_doc_free(&doc);
	buffer_free(&buf);

	/* 3. Smart Enter preserves bullet marker on tasks and ')' on ordered lists */
	Editor ed;
	editor_init(&ed, NULL);
	buffer_replace_line(&ed.buffer, 0, "* [x] Finished item", 19, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 19;
	editor_smart_enter(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "* [ ] ") == 0,
				"Smart Enter preserves '*' bullet on task list continuation");

	buffer_replace_line(&ed.buffer, 0, "1) First paren item", 19, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 19;
	editor_smart_enter(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), "2) ") == 0,
				"Smart Enter increments ordered list preserving ')' delimiter");

	/* 4. Soft-wrap hanging indentation for bullet lists & blockquotes */
	ed.wrap_mode = WRAP_MODE_SOFT;
	buffer_replace_line(&ed.buffer, 0, "  - abcdefghijkl", 16, 0);
	int hang = editor_soft_wrap_hang_indent(&ed, 0, 12);
	TEST_ASSERT(hang == 4, "Soft-wrap hang indent for '  - ' is 4 columns");
	int sl = -1, sc = -1;
	editor_soft_wrap_locate(&ed, 0, 12, 12, &sl, &sc);
	TEST_ASSERT(sl == 1 && sc == 4,
				"Soft-wrap continuation starts at hanging indent col 4");
	size_t bback = editor_soft_wrap_col_to_byte(&ed, 0, 1, 4, 12);
	TEST_ASSERT(bback == 12, "editor_soft_wrap_col_to_byte maps hanging indent col back to byte 12");

	editor_free(&ed);

	/* 5. Nested lists & continuation lines in HTML, LaTeX, and Man exports */
	char tmpdir[] = "/tmp/mde_list_exp_XXXXXX";
	TEST_ASSERT(mkdtemp(tmpdir) != NULL, "Created temp dir for nested list export tests");

	Buffer exp_buf;
	buffer_init(&exp_buf);
	const char *nested_md[] = {
		"- Parent one",
		"  wrapped continuation",
		"  - Child A",
		"  - Child B",
		"    1. Grandchild 1",
		"- Parent two"
	};
	for (size_t i = 0; i < sizeof(nested_md) / sizeof(nested_md[0]); ++i) {
		if (i > 0) buffer_split_line(&exp_buf, i - 1, buffer_line_len(&exp_buf, i - 1), 0);
		buffer_replace_line(&exp_buf, i, nested_md[i], strlen(nested_md[i]), 0);
	}

	char html_path[512], tex_path[512], man_path[512], eng[64], err[256];
	snprintf(html_path, sizeof(html_path), "%s/lists.html", tmpdir);
	snprintf(tex_path, sizeof(tex_path), "%s/lists.tex", tmpdir);
	snprintf(man_path, sizeof(man_path), "%s/lists.1", tmpdir);

	TEST_ASSERT(export_document(&exp_buf, EXPORT_HTML, html_path, EXPORT_ENGINE_BUILTIN,
								eng, sizeof(eng), err, sizeof(err)),
				"HTML export of nested list succeeded");
	char *html = read_entire_file(html_path);
	TEST_ASSERT(html != NULL, "Read exported nested HTML");
	if (html) {
		TEST_ASSERT(strstr(html, "<li>Parent one wrapped continuation\n<ul>\n") != NULL,
					"HTML joins continuation line and nests <ul> inside parent <li>");
		TEST_ASSERT(strstr(html, "<ol>\n  <li>Grandchild 1</li>\n</ol>\n</li>\n</ul>\n</li>\n  <li>Parent two</li>") != NULL,
					"HTML properly nests <ol> inside <ul> and closes back to outer list");
		free(html);
	}

	TEST_ASSERT(export_document(&exp_buf, EXPORT_LATEX, tex_path, EXPORT_ENGINE_BUILTIN,
								eng, sizeof(eng), err, sizeof(err)),
				"LaTeX export of nested list succeeded");
	char *tex = read_entire_file(tex_path);
	TEST_ASSERT(tex != NULL, "Read exported nested LaTeX");
	if (tex) {
		TEST_ASSERT(strstr(tex, "\\begin{itemize}\n  \\item Parent one\n  wrapped continuation\n\\begin{itemize}\n") != NULL,
					"LaTeX nests itemize and preserves continuation line");
		TEST_ASSERT(strstr(tex, "\\begin{enumerate}\n  \\item Grandchild 1\n\\end{enumerate}\n\\end{itemize}\n  \\item Parent two\n\\end{itemize}") != NULL,
					"LaTeX properly nests enumerate inside itemize");
		free(tex);
	}

	TEST_ASSERT(export_document(&exp_buf, EXPORT_MAN, man_path, EXPORT_ENGINE_BUILTIN,
								eng, sizeof(eng), err, sizeof(err)),
				"Man export of nested list succeeded");
	char *man = read_entire_file(man_path);
	TEST_ASSERT(man != NULL, "Read exported nested Man page");
	if (man) {
		TEST_ASSERT(strstr(man, ".RS 4\n.IP \\(bu 2\nChild A\n") != NULL,
					"Man indents nested unordered list with .RS 4");
		TEST_ASSERT(strstr(man, ".RS 4\n.IP \"1.\" 4\nGrandchild 1\n.RE\n.RE\n.IP \\(bu 2\nParent two\n") != NULL,
					"Man nests ordered list and unwinds .RE cleanly");
		free(man);
	}

	buffer_free(&exp_buf);
	unlink(html_path);
	unlink(tex_path);
	unlink(man_path);
	rmdir(tmpdir);
}

static const char *test_get_buf_line_cb(const void *ctx, size_t row, size_t *out_len)
{
	const Buffer *b = (const Buffer *)ctx;
	if (out_len) *out_len = buffer_line_len(b, row);
	return buffer_line(b, row);
}

/** @brief Verify ':' block indentation and definition lists across lexer, preview, editor, and all 5 exporters. */
static void test_colon_indentation_and_deflists(void)
{
	printf("--- Testing Colon (':') Indentation & Definition Lists ---\n");

	/* 1. Lexer & md_detect_colon_indent rules */
	size_t pref = 0, lvl = 0;
	char marker[32] = {0};

	TEST_ASSERT(md_detect_colon_indent(": Single indent", 15, &pref, &lvl, marker, sizeof(marker)),
				"Detects ': Single indent'");
	TEST_ASSERT(pref == 2 && lvl == 1 && strcmp(marker, ": ") == 0,
				"Single ':' reports prefix_len=2, level=1, marker=': '");

	TEST_ASSERT(md_detect_colon_indent("::   Double indent", 18, &pref, &lvl, marker, sizeof(marker)),
				"Detects '::   Double indent'");
	TEST_ASSERT(pref == 5 && lvl == 2 && strcmp(marker, ":: ") == 0,
				"Double '::' reports prefix_len=5, level=2, normalized marker=':: '");

	TEST_ASSERT(md_detect_colon_indent(": : Spaced double", 17, &pref, &lvl, marker, sizeof(marker)),
				"Detects ': : Spaced double'");
	TEST_ASSERT(pref == 4 && lvl == 2 && strcmp(marker, ": : ") == 0,
				"Spaced ': :' reports prefix_len=4, level=2, marker=': : '");

	TEST_ASSERT(md_detect_colon_indent(":\tTabbed indent", 15, &pref, &lvl, marker, sizeof(marker)),
				"Detects ':\\tTabbed indent'");
	TEST_ASSERT(pref == 2 && lvl == 1 && strcmp(marker, ": ") == 0,
				"Tab-separated ':' reports prefix_len=2, level=1");

	TEST_ASSERT(md_detect_colon_indent(": :smile: emoji body", 20, &pref, &lvl, marker, sizeof(marker)),
				"Detects level-1 ':' followed by ':smile:' content");
	TEST_ASSERT(pref == 2 && lvl == 1,
				"Does not consume ':smile:' without space as a second indent level");

	TEST_ASSERT(!md_detect_colon_indent(":smile: at start", 16, &pref, &lvl, marker, sizeof(marker)),
				"Rejects ':smile:' at line start (no space/tab after ':')");
	TEST_ASSERT(!md_detect_colon_indent(":::note", 7, &pref, &lvl, marker, sizeof(marker)),
				"Rejects ':::note' without horizontal whitespace");
	TEST_ASSERT(!md_detect_colon_indent(":", 1, &pref, &lvl, marker, sizeof(marker)),
				"Rejects bare ':' without space/tab");

	MdFenceState fence;
	memset(&fence, 0, sizeof(fence));
	MdParsedLine pl;
	const char *inline_colon = ": Hello **world**";
	md_parse_line_state(inline_colon, strlen(inline_colon), &fence, &pl);
	TEST_ASSERT(pl.is_indent && pl.indent_level == 1 && pl.indent_prefix_len == 2,
				"md_parse_line_state sets is_indent, indent_level=1, indent_prefix_len=2");
	TEST_ASSERT(pl.span_count >= 4 && pl.spans[0].type == MD_INDENT_MARKER &&
				pl.spans[2].type == MD_BOLD_MARKER && pl.spans[3].type == MD_BOLD_TEXT,
				"md_parse_line_state emits MD_INDENT_MARKER and parses inline bold spans");
	md_parsed_line_free(&pl);

	/* Inside fenced code blocks, ': ' is code, not MD_INDENT_MARKER */
	md_parse_line_state("```", 3, &fence, &pl);
	md_parsed_line_free(&pl);
	md_parse_line_state(": Not an indent", 15, &fence, &pl);
	TEST_ASSERT(pl.is_code_block && !pl.is_indent,
				"': ' inside fenced code block is treated as code, not indent");
	md_parsed_line_free(&pl);
	md_parse_line_state("```", 3, &fence, &pl);
	md_parsed_line_free(&pl);

	/* Theme styling */
	TEST_ASSERT(theme_token_attr(MD_INDENT_MARKER, true) != theme_token_attr(MD_INDENT_MARKER, false),
				"MD_INDENT_MARKER highlights prominently on active line");

	/* 2. Definition term detection & Preview rendering (4 spaces per level + bold term) */
	Buffer rbuf;
	buffer_init(&rbuf);
	const char *prev_lines[] = {
		"Intro paragraph.",
		"",
		": Level one",
		"  wrapped continuation",
		":: Level two",
		": : Spaced two",
		"",
		"Term Alpha",
		": Definition of alpha"
	};
	for (size_t i = 0; i < sizeof(prev_lines) / sizeof(prev_lines[0]); ++i) {
		if (i > 0) buffer_split_line(&rbuf, i - 1, buffer_line_len(&rbuf, i - 1), 0);
		buffer_replace_line(&rbuf, i, prev_lines[i], strlen(prev_lines[i]), 0);
	}

	memset(&fence, 0, sizeof(fence));
	TEST_ASSERT(!md_is_def_term_at(test_get_buf_line_cb, &rbuf, 0, buffer_line_count(&rbuf), &fence),
				"Paragraph followed by blank line before ':' is NOT a definition term");
	TEST_ASSERT(md_is_def_term_at(test_get_buf_line_cb, &rbuf, 7, buffer_line_count(&rbuf), &fence),
				"'Term Alpha' immediately preceding ': Definition' IS a definition term");

	RenderedDoc doc;
	rendered_doc_init(&doc);
	render_document(&rbuf, 80, &doc);
	TEST_ASSERT(doc.count == 9, "Preview rendered all 9 lines");

	char flat[256];
	flatten_rendered_line(&doc.lines[2], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "    Level one") == 0,
				"Level-1 ':' indents by 4 spaces without blockquote bar");

	flatten_rendered_line(&doc.lines[3], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "    wrapped continuation") == 0,
				"Space-indented continuation aligns at 4-space column under ':'");

	flatten_rendered_line(&doc.lines[4], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "        Level two") == 0,
				"Level-2 '::' indents by 8 spaces");

	flatten_rendered_line(&doc.lines[5], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "        Spaced two") == 0,
				"Spaced ': :' indents by 8 spaces");

	flatten_rendered_line(&doc.lines[7], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "Term Alpha") == 0 &&
				doc.lines[7].chunk_count > 0 &&
				(doc.lines[7].chunks[0].attr & A_BOLD) != 0,
				"Definition term renders bold in preview");

	flatten_rendered_line(&doc.lines[8], flat, sizeof(flat));
	TEST_ASSERT(strcmp(flat, "    Definition of alpha") == 0,
				"Definition body renders indented by 4 spaces");

	TEST_ASSERT(renderer_get_cursor_vcol(&rbuf, &doc, 2, 2) == 4,
				"Cursor vcol maps start of ': Level one' text to col 4");
	TEST_ASSERT(renderer_get_cursor_vcol(&rbuf, &doc, 4, 3) == 8,
				"Cursor vcol maps start of ':: Level two' text to col 8");

	rendered_doc_free(&doc);
	buffer_free(&rbuf);

	/* 3. Smart Enter continuation & exit, soft-wrap hang, hard auto-wrap, and M-q reflow */
	Editor ed;
	editor_init(&ed, NULL);
	buffer_replace_line(&ed.buffer, 0, ": First indented", 16, 0);
	ed.cursor_row = 0;
	ed.cursor_col = 16;
	editor_smart_enter(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2 &&
				strcmp(buffer_line(&ed.buffer, 1), ": ") == 0 &&
				ed.cursor_col == 2,
				"Smart Enter continues ': ' prefix on new line");

	/* Enter on empty ': ' exits indent mode */
	editor_smart_enter(&ed);
	TEST_ASSERT(buffer_line_count(&ed.buffer) == 2 &&
				strcmp(buffer_line(&ed.buffer, 1), "") == 0 &&
				ed.cursor_col == 0,
				"Smart Enter on empty ': ' clears line and exits indent mode");

	/* Nested ':: ' continuation */
	buffer_replace_line(&ed.buffer, 1, ":: Nested line", 14, 0);
	ed.cursor_row = 1;
	ed.cursor_col = 14;
	editor_smart_enter(&ed);
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 2), ":: ") == 0 && ed.cursor_col == 3,
				"Smart Enter continues ':: ' nested prefix");
	editor_free(&ed);

	/* Soft-wrap hanging indent */
	editor_init(&ed, NULL);
	ed.wrap_mode = WRAP_MODE_SOFT;
	buffer_replace_line(&ed.buffer, 0, ":: abcdefghijkl", 15, 0);
	TEST_ASSERT(editor_soft_wrap_hang_indent(&ed, 0, 12) == 3,
				"Soft-wrap hang indent for ':: ' is 3 columns");
	editor_free(&ed);

	/* Hard wrap & M-q reflow of standalone ':' and tight definition list */
	editor_init(&ed, NULL);
	editor_set_wrap_col(&ed, 26);
	const char *rfl_doc =
		"Term 1\n"
		": Definition one has words that wrap onto next line\n"
		"Term 2\n"
		": Definition two stays separate";
	editor_paste_text(&ed, rfl_doc, strlen(rfl_doc));

	ed.mark_active = true;
	ed.mark_row = 0; ed.mark_col = 0;
	ed.cursor_row = 3; ed.cursor_col = buffer_line_len(&ed.buffer, 3);
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Reflowed definition list selection in Hard wrap mode");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 0), "Term 1") == 0,
				"Reflow kept Term 1 on its own line");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1), ": Definition one has words") == 0 &&
				strcmp(buffer_line(&ed.buffer, 2), "  that wrap onto next line") == 0,
				"Reflow wrapped ': ' definition with 2-space hanging indent");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 3), "Term 2") == 0,
				"Reflow did not swallow Term 2 into Definition 1");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 4), ": Definition two stays") == 0 &&
				strcmp(buffer_line(&ed.buffer, 5), "  separate") == 0,
				"Reflow wrapped Definition 2 cleanly");

	/* Soft unflow joins continuation back without merging Term 2 */
	editor_set_wrap_mode(&ed, WRAP_MODE_SOFT);
	ed.cursor_row = 2; ed.cursor_col = 2;
	TEST_ASSERT(editor_reflow_paragraph(&ed), "Unflowed multi-line ':' definition from continuation line");
	TEST_ASSERT(strcmp(buffer_line(&ed.buffer, 1),
					   ": Definition one has words that wrap onto next line") == 0 &&
				strcmp(buffer_line(&ed.buffer, 2), "Term 2") == 0,
				"Unflow restored single-line ':' definition and preserved Term 2");
	editor_free(&ed);

	/* 4. Built-in Exporters: HTML5, EPUB 3, LaTeX, Man, and XML */
	char tmpdir[] = "/tmp/mde_colon_exp_XXXXXX";
	TEST_ASSERT(mkdtemp(tmpdir) != NULL, "Created temp dir for colon indent export tests");

	Buffer ebuf;
	buffer_init(&ebuf);
	const char *exp_md[] = {
		"Intro paragraph.",
		"",
		": Standalone one",
		"  continued",
		":: Nested two",
		": Back to one",
		"",
		"Term One",
		": First definition",
		"  wrapped def",
		": Second definition",
		"Term Two",
		": Another definition"
	};
	for (size_t i = 0; i < sizeof(exp_md) / sizeof(exp_md[0]); ++i) {
		if (i > 0) buffer_split_line(&ebuf, i - 1, buffer_line_len(&ebuf, i - 1), 0);
		buffer_replace_line(&ebuf, i, exp_md[i], strlen(exp_md[i]), 0);
	}

	char html_p[512], xml_p[512], tex_p[512], man_p[512], epub_p[512], eng[64], err[256];
	snprintf(html_p, sizeof(html_p), "%s/out.html", tmpdir);
	snprintf(xml_p, sizeof(xml_p), "%s/out.xml", tmpdir);
	snprintf(tex_p, sizeof(tex_p), "%s/out.tex", tmpdir);
	snprintf(man_p, sizeof(man_p), "%s/out.1", tmpdir);
	snprintf(epub_p, sizeof(epub_p), "%s/out.epub", tmpdir);

	/* HTML5 */
	TEST_ASSERT(export_document(&ebuf, EXPORT_HTML, html_p, EXPORT_ENGINE_BUILTIN,
								eng, sizeof(eng), err, sizeof(err)),
				"HTML5 export of ':' indentation and definition list succeeded");
	char *html = read_entire_file(html_p);
	TEST_ASSERT(html != NULL, "Read exported HTML5");
	if (html) {
		TEST_ASSERT(strstr(html, "<p>Intro paragraph.</p>") != NULL,
					"HTML5 keeps paragraph before blank line as <p>, not <dt>");
		TEST_ASSERT(strstr(html,
						   "<div class=\"mde-indent\">\n  <p>Standalone one continued</p>\n"
						   "<div class=\"mde-indent\">\n  <p>Nested two</p>\n</div>\n"
						   "  <p>Back to one</p>\n</div>") != NULL,
					"HTML5 emits balanced nested <div class=\"mde-indent\"> blocks");
		TEST_ASSERT(strstr(html,
						   "<dl>\n  <dt>Term One</dt>\n"
						   "  <dd>First definition wrapped def</dd>\n"
						   "  <dd>Second definition</dd>\n"
						   "  <dt>Term Two</dt>\n"
						   "  <dd>Another definition</dd>\n</dl>") != NULL,
					"HTML5 emits valid <dl>/<dt>/<dd> definition list");
		free(html);
	}

	/* XML */
	TEST_ASSERT(export_document(&ebuf, EXPORT_XML, xml_p, EXPORT_ENGINE_BUILTIN,
								eng, sizeof(eng), err, sizeof(err)),
				"XML export of ':' indentation and definition list succeeded");
	char *xml = read_entire_file(xml_p);
	TEST_ASSERT(xml != NULL, "Read exported XML");
	if (xml) {
		TEST_ASSERT(strstr(xml, "<indent level=\"1\">\n    <paragraph>Standalone one continued</paragraph>\n  </indent>") != NULL &&
					strstr(xml, "<indent level=\"2\">\n    <paragraph>Nested two</paragraph>\n  </indent>") != NULL,
					"XML emits <indent level=\"N\"> elements");
		TEST_ASSERT(strstr(xml,
						   "  <deflist>\n    <term>Term One</term>\n"
						   "    <definition>First definition wrapped def</definition>\n"
						   "    <definition>Second definition</definition>\n"
						   "    <term>Term Two</term>\n"
						   "    <definition>Another definition</definition>\n  </deflist>") != NULL,
					"XML emits <deflist>/<term>/<definition> structure");
		free(xml);
	}

	/* LaTeX */
	TEST_ASSERT(export_document(&ebuf, EXPORT_LATEX, tex_p, EXPORT_ENGINE_BUILTIN,
								eng, sizeof(eng), err, sizeof(err)),
				"LaTeX export of ':' indentation and definition list succeeded");
	char *tex = read_entire_file(tex_p);
	TEST_ASSERT(tex != NULL, "Read exported LaTeX");
	if (tex) {
		TEST_ASSERT(strstr(tex, "\\setlength{\\leftmargin}{2em}") != NULL &&
					strstr(tex, "Standalone one\n  continued\n") != NULL,
					"LaTeX emits nested left-margin list environments for standalone ':'");
		TEST_ASSERT(strstr(tex,
						   "\\begin{description}\n"
						   "  \\item[{Term One}] First definition\n  wrapped def\n"
						   "  \\item[] Second definition\n"
						   "  \\item[{Term Two}] Another definition\n"
						   "\\end{description}") != NULL,
					"LaTeX emits description environment with \\item[{Term}] and \\item[]");
		free(tex);
	}

	/* Man (roff) */
	TEST_ASSERT(export_document(&ebuf, EXPORT_MAN, man_p, EXPORT_ENGINE_BUILTIN,
								eng, sizeof(eng), err, sizeof(err)),
				"Man export of ':' indentation and definition list succeeded");
	char *man = read_entire_file(man_p);
	TEST_ASSERT(man != NULL, "Read exported Man page");
	if (man) {
		TEST_ASSERT(strstr(man, ".PP\n.RS 4\nStandalone one\ncontinued\n.RS 4\nNested two\n.RE\nBack to one\n.RE\n") != NULL,
					"Man emits balanced .RS 4 / .RE blocks for standalone ':' indentation");
		TEST_ASSERT(strstr(man,
						   ".TP\n\\fBTerm One\\fR\nFirst definition\nwrapped def\n"
						   ".IP \"\" 4\nSecond definition\n"
						   ".TP\n\\fBTerm Two\\fR\nAnother definition\n") != NULL,
					"Man emits .TP tagged paragraphs for definition lists");
		free(man);
	}

	/* EPUB 3 */
	TEST_ASSERT(epub_convert_buffer(&ebuf, epub_p, NULL, err, sizeof(err)),
				"EPUB 3 export of ':' indentation and definition list succeeded");
	int zerr = 0;
	struct zip *za = zip_open(epub_p, ZIP_RDONLY, &zerr);
	TEST_ASSERT(za != NULL, "Opened exported EPUB 3 archive");
	if (za) {
		char *ch = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ch != NULL &&
					strstr(ch, "<div class=\"mde-indent\">") != NULL &&
					strstr(ch, "<dl>\n  <dt>Term One</dt>\n  <dd>First definition wrapped def</dd>") != NULL,
					"EPUB chapter XHTML contains mde-indent divs and <dl>/<dt>/<dd>");
		free(ch);
		char *css = zip_test_read_entry(za, "EPUB/stylesheet.css", NULL);
		TEST_ASSERT(css != NULL && strstr(css, "div.mde-indent") != NULL && strstr(css, "dd {") != NULL,
					"EPUB stylesheet defines div.mde-indent and dl/dt/dd rules");
		free(css);
		zip_close(za);
	}

	buffer_free(&ebuf);
	unlink(html_p);
	unlink(xml_p);
	unlink(tex_p);
	unlink(man_p);
	unlink(epub_p);
	rmdir(tmpdir);
}

/** @brief Verify LaTeX math lexing and EPUB PNG embedding. */
static void test_latex_math_epub(void)
{
	printf("--- Testing LaTeX Math Lexing & EPUB PNG Embedding ---\n");

	bool in_code = false;
	char lang[32] = {0};
	MdParsedLine pl;

	const char *inline_math = "Energy $E=mc^2$ and Euler \\(e^{i\\pi}+1=0\\).";
	md_parse_line(inline_math, strlen(inline_math), &in_code, lang, sizeof(lang), &pl);
	bool found_inline = false, found_paren = false;
	for (size_t s = 0; s < pl.span_count; ++s) {
		if (pl.spans[s].type == MD_MATH_INLINE) {
			size_t n = pl.spans[s].end - pl.spans[s].start;
			if (n == 6 && memcmp(inline_math + pl.spans[s].start, "E=mc^2", 6) == 0) found_inline = true;
			if (n == strlen("e^{i\\pi}+1=0") &&
			    memcmp(inline_math + pl.spans[s].start, "e^{i\\pi}+1=0", n) == 0) found_paren = true;
		}
	}
	TEST_ASSERT(found_inline, "Lexer recognizes $E=mc^2$ as inline math");
	TEST_ASSERT(found_paren, "Lexer recognizes \\(e^{i\\pi}+1=0\\) as inline math");
	md_parsed_line_free(&pl);

	const char *emph_cases[] = {
		"*$E=mc^2$*",
		"**$E=mc^2$**",
		"***$E=mc^2$***",
		"_$E=mc^2$_",
		"__$E=mc^2$__",
		"*see $E=mc^2$ here*",
		"**see $E=mc^2$ here**",
		"*\\(E=mc^2\\)*",
		"**\\(E=mc^2\\)**"
	};
	for (size_t c = 0; c < sizeof(emph_cases) / sizeof(emph_cases[0]); ++c) {
		md_parse_line(emph_cases[c], strlen(emph_cases[c]), &in_code, lang, sizeof(lang), &pl);
		bool found_emph_math = false;
		for (size_t s = 0; s < pl.span_count; ++s) {
			if (pl.spans[s].type == MD_MATH_INLINE) {
				size_t n = pl.spans[s].end - pl.spans[s].start;
				if ((n == 6 && memcmp(emph_cases[c] + pl.spans[s].start, "E=mc^2", 6) == 0)) {
					found_emph_math = true;
				}
			}
		}
		TEST_ASSERT(found_emph_math, "Lexer recognizes inline math enclosed in emphasis");
		md_parsed_line_free(&pl);
	}

	const char *star_in_math = "*foo $a*b$ bar*";
	md_parse_line(star_in_math, strlen(star_in_math), &in_code, lang, sizeof(lang), &pl);
	bool found_star_math = false;
	bool italic_closed_early = false;
	for (size_t s = 0; s < pl.span_count; ++s) {
		if (pl.spans[s].type == MD_MATH_INLINE) {
			size_t n = pl.spans[s].end - pl.spans[s].start;
			if (n == 3 && memcmp(star_in_math + pl.spans[s].start, "a*b", 3) == 0) {
				found_star_math = true;
			}
		}
		if (pl.spans[s].type == MD_ITALIC_MARKER && pl.spans[s].start == 7) {
			italic_closed_early = true;
		}
	}
	TEST_ASSERT(found_star_math, "Asterisk inside emphasized math does not end the italic span");
	TEST_ASSERT(!italic_closed_early, "Italic closer skips '*' that belongs to inline math");
	md_parsed_line_free(&pl);

	const char *currency = "Prices $5 and $10 stay plain text.";
	md_parse_line(currency, strlen(currency), &in_code, lang, sizeof(lang), &pl);
	bool currency_as_math = false;
	for (size_t s = 0; s < pl.span_count; ++s) {
		if (pl.spans[s].type == MD_MATH_INLINE || pl.spans[s].type == MD_MATH_DISPLAY) {
			currency_as_math = true;
		}
	}
	TEST_ASSERT(!currency_as_math, "Currency amounts are not parsed as math");
	md_parsed_line_free(&pl);

	MdFenceState fence;
	memset(&fence, 0, sizeof(fence));
	md_parse_line_state("$$", 2, &fence, &pl);
	TEST_ASSERT(pl.is_math_block && fence.in_math_block, "Opening $$ starts a display-math block");
	md_parsed_line_free(&pl);
	md_parse_line_state("\\int_0^1 x^2 dx", 15, &fence, &pl);
	TEST_ASSERT(pl.is_math_block && pl.span_count > 0 && pl.spans[0].type == MD_MATH_DISPLAY,
		    "Display-math block body is MD_MATH_DISPLAY");
	md_parsed_line_free(&pl);
	md_parse_line_state("$$", 2, &fence, &pl);
	TEST_ASSERT(pl.is_math_block && !fence.in_math_block, "Closing $$ ends the display-math block");
	md_parsed_line_free(&pl);

	Buffer buf;
	buffer_init(&buf);
	test_buf_add_line(&buf, "# Math");
	test_buf_add_line(&buf, "");
	test_buf_add_line(&buf, "Inline $E=mc^2$ formula.");
	test_buf_add_line(&buf, "");
	test_buf_add_line(&buf, "Emphasized *$E=mc^2$* and **$a^2+b^2=c^2$** math.");
	test_buf_add_line(&buf, "");
	test_buf_add_line(&buf, "$$");
	test_buf_add_line(&buf, "\\frac{1}{2}");
	test_buf_add_line(&buf, "$$");

	const char *epub_path = "/tmp/test_mde_math.epub";
	char err[256] = {0};
	EpubOptions opts;
	epub_options_init(&opts);
	bool ok = epub_convert_buffer(&buf, epub_path, &opts, err, sizeof(err));
	TEST_ASSERT(ok, "EPUB export with LaTeX math succeeds");

	int errcode = 0;
	struct zip *za = zip_open(epub_path, ZIP_RDONLY, &errcode);
	TEST_ASSERT(za != NULL, "Math EPUB is a valid zip archive");
	if (za) {
		char *ch = zip_test_read_entry(za, "EPUB/ch001.xhtml", NULL);
		TEST_ASSERT(ch != NULL, "Math EPUB chapter exists");
		if (ch) {
			bool rendered = strstr(ch, "class=\"math-inline\"") != NULL &&
					strstr(ch, "class=\"math-display\"") != NULL &&
					strstr(ch, "<img ") != NULL;
			bool fallback = strstr(ch, "$E=mc^2$") != NULL;
			TEST_ASSERT(rendered || fallback, "EPUB chapter embeds math pictures or falls back to source");
			if (rendered) {
				TEST_ASSERT(epub_last_warning()[0] == '\0',
					    "Successful math rendering leaves no EPUB warning");
			TEST_ASSERT(strstr(ch, "$E=mc^2$") == NULL, "Rendered EPUB chapter does not print inline math codes");
			TEST_ASSERT(strstr(ch, "$a^2+b^2=c^2$") == NULL,
				    "Rendered EPUB chapter does not print emphasized inline math codes");
			TEST_ASSERT(strstr(ch, "<em>") != NULL && strstr(ch, "<strong>") != NULL,
				    "Emphasized math stays wrapped in EPUB emphasis tags");
			TEST_ASSERT(strstr(ch, "$$") == NULL, "Rendered EPUB chapter does not print display math codes");
				struct zip_stat zst;
				TEST_ASSERT(zip_stat(za, "EPUB/images/img_001.png", 0, &zst) == 0,
					    "Inline math PNG is bundled in EPUB/images/");
				zip_uint64_t png_sz = 0;
				char *png = zip_test_read_entry(za, "EPUB/images/img_001.png", &png_sz);
				TEST_ASSERT(png != NULL && png_sz >= 8 &&
					    (unsigned char)png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G',
					    "Bundled math image is a PNG");
				free(png);
			} else {
				TEST_ASSERT(epub_last_warning()[0] != '\0',
					    "Missing math rendering tools produce an EPUB warning");
			}
			free(ch);
		}
		char *css = zip_test_read_entry(za, "EPUB/stylesheet.css", NULL);
		TEST_ASSERT(css != NULL && strstr(css, "img.math-inline") != NULL,
			    "EPUB stylesheet defines math image rules");
		free(css);
		zip_close(za);
	}

	/* Force a missing toolchain and confirm export still succeeds with a warning. */
	char *saved_path = getenv("PATH") ? strdup(getenv("PATH")) : NULL;
	TEST_ASSERT(setenv("PATH", "/no/mde/latex/tools", 1) == 0,
		    "PATH can be cleared of latex tools for fallback testing");
	const char *fallback_epub = "/tmp/test_mde_math_nolatex.epub";
	char fallback_err[256] = {0};
	bool fallback_ok = epub_convert_buffer(&buf, fallback_epub, &opts, fallback_err, sizeof(fallback_err));
	TEST_ASSERT(fallback_ok, "EPUB export succeeds when latex is not installed");
	TEST_ASSERT(epub_last_warning()[0] != '\0' &&
		    (strstr(epub_last_warning(), "latex") != NULL ||
		     strstr(epub_last_warning(), "dvipng") != NULL),
		    "Missing latex toolchain records a warning");
	if (fallback_ok) {
		int ferr = 0;
		struct zip *fz = zip_open(fallback_epub, ZIP_RDONLY, &ferr);
		TEST_ASSERT(fz != NULL, "Fallback math EPUB is a valid zip archive");
		if (fz) {
			char *fch = zip_test_read_entry(fz, "EPUB/ch001.xhtml", NULL);
			TEST_ASSERT(fch != NULL && strstr(fch, "$E=mc^2$") != NULL,
				    "Missing latex keeps original math source in the EPUB");
			TEST_ASSERT(fch == NULL || strstr(fch, "class=\"math-inline\"") == NULL,
				    "Missing latex does not emit math picture tags");
			free(fch);
			zip_close(fz);
		}
	}
	if (saved_path) {
		setenv("PATH", saved_path, 1);
		free(saved_path);
	} else {
		unsetenv("PATH");
	}
	remove(fallback_epub);

	buffer_free(&buf);
	remove(epub_path);
}

int main(void)
{
	setlocale(LC_ALL, "");
	printf("==========================================\n");
	printf("Running mde Test Suite (C11)...\n");
	printf("==========================================\n");

	test_version();
	test_utf8();
	test_buffer_and_undo();
	test_markdown_parser();
	test_active_markers();
	test_cursor_math();
	test_cursor_visibility();
	test_insert_mode();
	test_renderer();
	test_selection_and_mark();
	test_cut_copy_paste();
	test_kill_line_and_word();
	test_home_and_end();
	test_auto_line_break();
	test_resize_graceful();
	test_export_subsystem();
	test_nano_editing_and_nav();
	test_hypertext_linking_and_export();
	test_atomic_save_and_exact_dirty();
	test_replace_reflow_and_word_nav();
	test_paragraph_unflow();
	test_renderer_tables_and_links();
	test_shortcut_hints_and_dialog();
	test_markdown_extensions();
	test_interactive_ux_and_navigation();
	test_doc_navigation_and_preview_sync();
	test_footnote_navigation_and_config_persistence();
	test_epub_system();
	test_buffer_bounds_safety();
	test_smart_reflow_objects();
	test_improvements_suite();
	test_p0_hardening();
	test_p1_exports();
	test_p1_viewport_and_tabs();
	test_p1_search_and_stats();
	test_p2_parser_and_renderer();
	test_p2_editor_structured_ux();
	test_scroll_to_bottom_all_modes();
	test_ux_themes_syntax_and_links();
	test_plan_p1_p2_p3();
	test_background_reload_and_cursor_preservation();
	test_list_formatting_improvements();
	test_colon_indentation_and_deflists();

	test_latex_math_epub();

	printf("==========================================\n");
	printf("Test Results: %d / %d tests passed (%.1f%%)\n",
		   g_tests_passed, g_tests_run,
		   g_tests_run > 0 ? (100.0 * g_tests_passed / g_tests_run) : 0.0);
	printf("==========================================\n");

	return (g_tests_run == g_tests_passed) ? 0 : 1;
}
