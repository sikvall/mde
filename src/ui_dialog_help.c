/**
 * @file ui_dialog_help.c
 * @brief Modal help dialog showing keyboard shortcuts and Markdown cheatsheet.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "ui_internal.h"
#include "utf8.h"
#include "version.h"
#include <stdlib.h>
#include <string.h>

typedef enum {
	HELP_LINE_SECTION,
	HELP_LINE_ITEM,
	HELP_LINE_NOTE,
	HELP_LINE_TEXT,
	HELP_LINE_BLANK
} HelpLineType;

typedef struct {
	HelpLineType type;
	const char *col1;
	const char *col2;
} HelpEntry;

static const HelpEntry s_editor_help[] = {
	{ HELP_LINE_SECTION, "FILE & SESSION (NANO-COMPATIBLE)", NULL },
	{ HELP_LINE_ITEM, "Ctrl+S", "Save current document to disk" },
	{ HELP_LINE_ITEM, "Ctrl+O", "Open file dialogue to browse & open" },
	{ HELP_LINE_ITEM, "Ctrl+W", "Write Out (Save As file dialogue)" },
	{ HELP_LINE_ITEM, "F5 / Alt+X", "Open Export Menu (HTML, XML, EPUB, LaTeX, Man, PDF)" },
	{ HELP_LINE_ITEM, "Ctrl+X", "Exit editor (prompts if unsaved changes)" },
	{ HELP_LINE_ITEM, "Alt+D", "Document & selection statistics popover" },
	{ HELP_LINE_ITEM, "Ctrl+G / F1", "Open / close this Help & Reference overlay" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "HYPERTEXT FILE LINKING & EXPORT", NULL },
	{ HELP_LINE_ITEM, "F6 / Alt+H", "Insert hyperlink [Label](file.md) via file picker" },
	{ HELP_LINE_ITEM, "F7 / Alt+O", "Follow link or jump between footnote & definition" },
	{ HELP_LINE_ITEM, "F8 / Alt+-", "Navigate back in link & footnote history" },
	{ HELP_LINE_ITEM, "Alt+I", "Document Metadata editor (Title, Author, Cover, etc.)" },
	{ HELP_LINE_ITEM, "Alt+.", "Settings & Preferences (wrap, tab, theme, hints)" },
	{ HELP_LINE_ITEM, "F5 / Alt+X", "Export (HTML/XML/EPUB/LaTeX/Man/PDF + linked .md)" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "VIEW MODES & DISPLAY", NULL },
	{ HELP_LINE_ITEM, "F2 / Alt+P", "Cycle view: Split -> In-Place -> Preview" },
	{ HELP_LINE_ITEM, "F10 / F12 / M-K", "Cycle bottom shortcut hints (Full / Compact / Hidden)" },
	{ HELP_LINE_ITEM, "F4 / Alt+L", "Cycle line wrap mode (Hard / Off / Soft)" },
	{ HELP_LINE_ITEM, "Ctrl+L", "Refresh / redraw screen" },
	{ HELP_LINE_ITEM, "Ins", "Toggle mode: Insert (steady █) / Overwrite (steady _)" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "SELECTION, CUT, COPY & PASTE", NULL },
	{ HELP_LINE_ITEM, "Alt+A / ^6 / ^Space", "Set or unset selection mark anchor" },
	{ HELP_LINE_ITEM, "Ctrl+K", "Cut selection, or cut entire line (OSC 52)" },
	{ HELP_LINE_ITEM, "Alt+6", "Copy selection, or copy entire line (OSC 52)" },
	{ HELP_LINE_ITEM, "Ctrl+U", "Paste (Uncut) text from clipboard" },
	{ HELP_LINE_ITEM, "Esc", "Clear active selection mark (Cancel in prompts)" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "EDITING & MARKDOWN", NULL },
	{ HELP_LINE_ITEM, "Alt+U / Alt+E", "Undo / Redo last editing operation" },
	{ HELP_LINE_ITEM, "M-Q / Alt+J", "Reflow paragraph/list/indent/table (unflow if no wrap)" },
	{ HELP_LINE_ITEM, "Ctrl+H / Bksp", "Delete character before cursor" },
	{ HELP_LINE_ITEM, "Ctrl+D / Del", "Delete character under cursor" },
	{ HELP_LINE_ITEM, "Ctrl+T", "Toggle task checkbox: - [ ] <-> - [x]" },
	{ HELP_LINE_ITEM, "Alt+B", "Insert Bold markers (**) or wrap selection" },
	{ HELP_LINE_ITEM, "Alt+* / Alt+_", "Insert Italic markers (*) or wrap selection" },
	{ HELP_LINE_ITEM, "Alt+C / Alt+`", "Insert Inline Code markers (`) or wrap selection" },
	{ HELP_LINE_ITEM, "Alt+S / Alt+~", "Insert Strikethrough markers (~~) or wrap selection" },
	{ HELP_LINE_ITEM, "Alt+# / Alt+0-5", "Cycle or toggle ATX heading level (H1-H6)" },
	{ HELP_LINE_ITEM, "Alt+N", "Insert/refresh TOC (replaces [TOC] & <!-- toc -->)" },
	{ HELP_LINE_ITEM, "Enter", "Smart Enter: auto-continues lists, tasks, ':' & indents" },
	{ HELP_LINE_ITEM, "Tab / Alt+}", "Indent line/selection (or next cell inside tables)" },
	{ HELP_LINE_ITEM, "Shift+Tab / Alt+{", "Unindent line/selection (or prev cell inside tables)" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "SEARCH & NAVIGATION", NULL },
	{ HELP_LINE_ITEM, "Ctrl+F / Ctrl+Q", "Find forward / Search backward (M-C:Case, M-X:Regex)" },
	{ HELP_LINE_ITEM, "Ctrl+R / Alt+R", "Search and Replace (Yes / No / All; also Ctrl+\\)" },
	{ HELP_LINE_ITEM, "Alt+W / F3 / S-F3", "Repeat search (forward / last dir / backward)" },
	{ HELP_LINE_ITEM, "F9 / Alt+T", "Open Document Outline (jump to H1-H6 heading)" },
	{ HELP_LINE_ITEM, "Alt+V", "Validate local file links & #heading anchors" },
	{ HELP_LINE_ITEM, "M-G / Alt+: / ^_", "Go to line number (and optional column)" },
	{ HELP_LINE_ITEM, "M-M / F11 / ^]", "Jump matching brackets () [] {} and Markdown markers" },
	{ HELP_LINE_ITEM, "Ctrl+C", "Display cursor location (Cancel in prompts)" },
	{ HELP_LINE_ITEM, "Ctrl+A / Home", "Jump to beginning of current line" },
	{ HELP_LINE_ITEM, "Ctrl+E / End", "Jump to end of current line" },
	{ HELP_LINE_ITEM, "Ctrl+← / Ctrl+→", "Jump backward / forward by one word" },
	{ HELP_LINE_ITEM, "Ctrl+Y / PgUp", "Previous Page (scroll up)" },
	{ HELP_LINE_ITEM, "Ctrl+V / PgDn", "Next Page (scroll down)" },
	{ HELP_LINE_ITEM, "Ctrl+Home / End", "Jump to first / last line of document (also Alt+\\ / Alt+/)" },
	{ HELP_LINE_ITEM, "^B / ^P / ^N", "Move Left / Up / Down (or Arrow keys)" }
};

static const HelpEntry s_markdown_help[] = {
	{ HELP_LINE_SECTION, "HEADINGS & THEMATIC BREAKS", NULL },
	{ HELP_LINE_ITEM, "# H1 Heading", "Top-level title (bold, cyan accent)" },
	{ HELP_LINE_ITEM, "## H2 Heading", "Section header (yellow accent)" },
	{ HELP_LINE_ITEM, "### H3 Heading", "Subsection header (green accent)" },
	{ HELP_LINE_ITEM, "####..######", "Sub-levels 4 to 6 (magenta, blue, white)" },
	{ HELP_LINE_ITEM, "--- or ***", "Thematic break / horizontal divider line" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "TEXT EMPHASIS & STYLING", NULL },
	{ HELP_LINE_ITEM, "**text** / __text__", "Bold / strong emphasis" },
	{ HELP_LINE_ITEM, "*text* / _text_", "Italic emphasis" },
	{ HELP_LINE_ITEM, "***text***", "Combined bold and italic emphasis" },
	{ HELP_LINE_ITEM, "~~text~~", "Strikethrough text" },
	{ HELP_LINE_ITEM, "`code`", "Inline monospaced code span" },
	{ HELP_LINE_ITEM, "$...$ / $$...$$", "LaTeX math (EPUB export renders PNG pictures)" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "LISTS & TASK CHECKBOXES", NULL },
	{ HELP_LINE_ITEM, "- item / * item", "Unordered bullet list (nest with 2 spaces)" },
	{ HELP_LINE_ITEM, "1. item", "Ordered numbered list (auto-numbers on Enter)" },
	{ HELP_LINE_ITEM, "- [ ] Task", "Unchecked to-do item" },
	{ HELP_LINE_ITEM, "- [x] Done", "Completed task (press Ctrl+T to toggle)" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "BLOCKS, INDENTATION & CODE FENCES", NULL },
	{ HELP_LINE_ITEM, "> Quote text", "Blockquote with visual vertical bar" },
	{ HELP_LINE_ITEM, ": Indented / ::", "Block indentation (4 spaces per ':' level, no bar)" },
	{ HELP_LINE_ITEM, "Term / : Def", "Definition list (bold term + indented definition)" },
	{ HELP_LINE_ITEM, "```lang", "Fenced code block opening (c, py, js, sh, etc.)" },
	{ HELP_LINE_ITEM, "```", "Closing code block fence" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "LINKS, IMAGES & TABLES", NULL },
	{ HELP_LINE_ITEM, "[Label](url)", "Hyperlink to web URL, local file, or #anchor" },
	{ HELP_LINE_ITEM, "![Alt text](path)", "Embedded image reference" },
	{ HELP_LINE_ITEM, "[^1] / [^1]: text", "Footnote reference and footnote definition" },
	{ HELP_LINE_ITEM, "| Col 1 | Col 2 |", "Table header column delimiters" },
	{ HELP_LINE_ITEM, "|:---|:---:|---:|", "Table alignment row (left, center, right)" },
	{ HELP_LINE_ITEM, "| Val 1 | Val 2 |", "Table content cell row (Tab jumps cells, M-q aligns)" },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "SMART SYNTAX & RENDERING", NULL },
	{ HELP_LINE_NOTE, "Active Markers", "Syntax markers (#, **) glow when editing line" },
	{ HELP_LINE_NOTE, "Live Preview", "Press F2 or Alt+P to toggle live rendered preview" },
	{ HELP_LINE_NOTE, "Smart Lists", "Enter on empty list item automatically exits list" },
	{ HELP_LINE_NOTE, "Hypertext Links", "Link local .md files (F6/Alt+H) & follow (F7/Alt+O)" },
	{ HELP_LINE_NOTE, "Multi-File Export", "Export (F5): HTML/XML/EPUB/LaTeX/Man/PDF (+linked)" }
};

static const HelpEntry s_user_guide[] = {
	{ HELP_LINE_SECTION, "1. GETTING STARTED & WORKSPACE", NULL },
	{ HELP_LINE_TEXT, "Start mde with 'mde [file.md]' (default soft wrap; use '-w hard' or '-w 68' for hard wrap).", NULL },
	{ HELP_LINE_TEXT, "Press F2 (Alt+P) to cycle Split, In-Place, and Fullscreen Preview views.", NULL },
	{ HELP_LINE_TEXT, "The status bar shows file name, [*] dirty flag, line/col, and wrap mode.", NULL },
	{ HELP_LINE_TEXT, "Press F10 (F12 / Alt+K) to cycle Full (5-row), Compact (2-row), or Hidden bottom shortcut hints. Click any hint badge with the mouse to trigger it.", NULL },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "2. WRITING & FORMATTING MARKDOWN", NULL },
	{ HELP_LINE_TEXT, "Type normally; Enter auto-continues lists, numbered items, tasks, and ':' indents. Press Enter on an empty bullet or ':' to exit cleanly.", NULL },
	{ HELP_LINE_TEXT, "Toggle task checkboxes (- [ ] <-> - [x]) on any line with Ctrl+T.", NULL },
	{ HELP_LINE_TEXT, "Format text or selections: Alt+B bold, Alt+* italic, Alt+C inline code, Alt+S strikethrough. Cycle headings with Alt+# or toggle H1-H5 via Alt+1-5. Press Alt+N to insert a numbered Table of Contents (H1-H3), replace a [TOC] line, or refresh <!-- toc -->...<!-- /toc --> blocks in-place.", NULL },
	{ HELP_LINE_TEXT, "Select text with Alt+A (or Ctrl+Space), then press Tab / Shift+Tab to indent or unindent all selected lines.", NULL },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "3. LINE WRAPPING & SMART REFLOW (M-q)", NULL },
	{ HELP_LINE_TEXT, "Press F4 (Alt+L) to cycle Hard (column), Off, and Soft (visual) wrap.", NULL },
	{ HELP_LINE_TEXT, "Press Alt+. to open Settings and set a custom wrap column (20-255 or 0).", NULL },
	{ HELP_LINE_TEXT, "Press M-q (Alt+Q or Alt+J) to reflow the paragraph, list item, ':' indent, quote, footnote, pipe table, or selected blocks under the cursor.", NULL },
	{ HELP_LINE_TEXT, "When a Hard wrap column is active, lines wrap with hanging indentation. Otherwise (Soft/Off/0), M-q unflows lines and strips unnecessary CR/CRLF.", NULL },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "4. WORKING WITH MARKDOWN TABLES", NULL },
	{ HELP_LINE_TEXT, "Create pipe tables with '| Col 1 | Col 2 |' and '| --- | ---: |'.", NULL },
	{ HELP_LINE_TEXT, "Inside a table row, Tab and Shift+Tab jump between cells and rows. Pressing Tab in the last cell of the last row appends a new empty row.", NULL },
	{ HELP_LINE_TEXT, "Press M-q anywhere inside a table to realign all columns and markers.", NULL },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "5. SEARCH, REPLACE & NAVIGATION", NULL },
	{ HELP_LINE_TEXT, "Ctrl+F searches forward; Ctrl+Q searches backward; Ctrl+R (Alt+R / Ctrl+\\) opens interactive Search and Replace.", NULL },
	{ HELP_LINE_TEXT, "Inside any Search prompt, press Alt+C for Case-Sensitive and Alt+X for POSIX Extended Regex. Repeat matches with F3, Alt+W, or Shift+F3 (backward).", NULL },
	{ HELP_LINE_TEXT, "Use F9 (Alt+T) for the Document Outline, Alt+V to validate broken links/anchors, Alt+G to jump to line[,col], and Alt+M (F11 / ^]) to jump between matching brackets or markers.", NULL },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "6. HYPERTEXT LINKS, FOOTNOTES & MULTI-FILE BOOKS", NULL },
	{ HELP_LINE_TEXT, "Press F6 (Alt+H) to pick a local .md file and insert a relative link.", NULL },
	{ HELP_LINE_TEXT, "Press F7 (Alt+O) on a link, #anchor, or [^note] to follow or jump.", NULL },
	{ HELP_LINE_TEXT, "Press F8 (Alt+-) to return to your previous file and cursor position.", NULL },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "7. METADATA & EXPORTING", NULL },
	{ HELP_LINE_TEXT, "Press Alt+I to edit Title, Author, Cover image, CSS, and YAML front matter.", NULL },
	{ HELP_LINE_TEXT, "Press F5 (Alt+X) to export to HTML, XML, EPUB 2/3, LaTeX, Man (.1), or PDF (via Pandoc). Pass --css <file> or set export_css in config for custom HTML stylesheets.", NULL },
	{ HELP_LINE_TEXT, "In the Export Menu, press L to bundle linked .md files and E to switch between built-in C11 exporters and Pandoc. Use 'md2epub' from the CLI.", NULL },
	{ HELP_LINE_BLANK, NULL, NULL },
	{ HELP_LINE_SECTION, "8. SETTINGS, BACKUPS & RECOVERY", NULL },
	{ HELP_LINE_TEXT, "Press Alt+. to adjust wrap, tab size, backups, hints, color theme, and search modes; saving writes ~/.config/mde/config automatically.", NULL },
	{ HELP_LINE_TEXT, "Dirty files autosave to #filename# every 15s; reopening offers recovery.", NULL },
	{ HELP_LINE_TEXT, "External disk changes silently reload clean buffers (keeping cursor position); modified buffers prompt to Reload (r/y) or Keep (k/n).", NULL },
	{ HELP_LINE_TEXT, "Terminal bracketed paste inserts multi-line text as one undoable step.", NULL }
};

typedef struct {
	HelpLineType type;
	const char *col1;
	char text[256];
	bool is_cont;
	bool stacked;
} WrappedHelpLine;

typedef struct {
	WrappedHelpLine *items;
	size_t count;
	size_t cap;
} WrappedHelpList;

static void wrapped_help_push(WrappedHelpList *list, HelpLineType type,
			      const char *col1, const char *text, size_t text_len,
			      bool is_cont, bool stacked)
{
	if (list->count >= list->cap) {
		size_t new_cap = list->cap == 0 ? 64 : list->cap * 2;
		WrappedHelpLine *ni = (WrappedHelpLine *)realloc(list->items,
								 new_cap * sizeof(WrappedHelpLine));
		if (!ni)
			return;
		list->items = ni;
		list->cap = new_cap;
	}
	WrappedHelpLine *wl = &list->items[list->count++];
	wl->type = type;
	wl->col1 = col1;
	wl->is_cont = is_cont;
	wl->stacked = stacked;
	size_t copy = text_len < sizeof(wl->text) - 1 ? text_len : sizeof(wl->text) - 1;
	if (text && copy > 0)
		memcpy(wl->text, text, copy);
	wl->text[copy] = '\0';
}

/** @brief Word-wrap text into WrappedHelpList lines fitting within max_w visual columns. */
static void wrap_help_text(WrappedHelpList *list, HelpLineType type,
			   const char *col1, const char *text, int max_w, bool stacked)
{
	if (!text || !*text || max_w <= 0) {
		wrapped_help_push(list, type, col1, "", 0, false, stacked);
		return;
	}

	size_t len = strlen(text);
	size_t pos = 0;
	bool first = true;

	while (pos < len) {
		while (pos < len && text[pos] == ' ' && !first)
			pos++;
		if (pos >= len)
			break;

		size_t line_start = pos;
		size_t cur = pos;
		size_t last_space = 0;
		bool has_space = false;
		int vcol = 0;

		while (cur < len) {
			size_t clen = utf8_char_len((unsigned char)text[cur]);
			if (cur + clen > len)
				clen = len - cur;
			int cw = utf8_visual_width(text + cur, clen);
			if (cw < 0)
				cw = 1;

			if (vcol + cw > max_w && cur > line_start) {
				if (has_space)
					cur = last_space;
				break;
			}

			if (text[cur] == ' ') {
				last_space = cur;
				has_space = true;
			}
			vcol += cw;
			cur += clen;
		}

		size_t seg_end = cur;
		while (seg_end > line_start && text[seg_end - 1] == ' ')
			seg_end--;

		wrapped_help_push(list, type, first ? col1 : NULL,
				  text + line_start, seg_end - line_start,
				  !first, stacked);

		pos = cur;
		if (pos < len && text[pos] == ' ')
			pos++;
		first = false;
	}
}

/** @brief Build dynamically word-wrapped display rows for an array of HelpEntry items. */
static void build_wrapped_help(const HelpEntry *entries, size_t count,
			       int box_w, WrappedHelpList *out)
{
	out->count = 0;
	int text_w = box_w - 7;
	if (text_w < 10)
		text_w = 10;
	int sec_w = box_w - 7;
	if (sec_w < 10)
		sec_w = 10;
	int col2_w = (box_w - 2) - 26;
	bool stacked = (col2_w < 18);

	for (size_t i = 0; i < count; ++i) {
		const HelpEntry *e = &entries[i];
		switch (e->type) {
		case HELP_LINE_BLANK:
			wrapped_help_push(out, HELP_LINE_BLANK, NULL, "", 0, false, false);
			break;
		case HELP_LINE_SECTION:
			wrap_help_text(out, HELP_LINE_SECTION, NULL, e->col1, sec_w, false);
			break;
		case HELP_LINE_TEXT:
			wrap_help_text(out, HELP_LINE_TEXT, NULL, e->col1, text_w, false);
			break;
		case HELP_LINE_ITEM:
		case HELP_LINE_NOTE:
			if (stacked) {
				wrapped_help_push(out, e->type, e->col1, "", 0, false, true);
				wrap_help_text(out, e->type, NULL, e->col2, box_w - 9, true);
			} else {
				wrap_help_text(out, e->type, e->col1, e->col2, col2_w, false);
			}
			break;
		default:
			break;
		}
	}
}

/** @brief Draw UTF-8 string clipped strictly to max_cols visual screen columns. */
static void mvwadd_utf8_clipped(WINDOW *win, int y, int x, const char *str, int max_cols)
{
	if (!win || !str || max_cols <= 0)
		return;
	size_t len = strlen(str);
	size_t pos = 0;
	int vcol = 0;

	while (pos < len) {
		size_t clen = utf8_char_len((unsigned char)str[pos]);
		if (pos + clen > len)
			clen = len - pos;
		int cw = utf8_visual_width(str + pos, clen);
		if (cw < 0)
			cw = 1;
		if (vcol + cw > max_cols)
			break;
		vcol += cw;
		pos += clen;
	}

	if (pos > 0)
		mvwaddnstr(win, y, x, str, (int)pos);
}

/**
 * @brief Compute centered geometry for the three-tab Help overlay modal.
 */
static void calc_help_win_geom(int rows, int cols,
			       int *out_h, int *out_w, int *out_y, int *out_x)
{
	int h = rows - 4;
	int w = cols - 6;
	if (h > 34) h = 34;
	if (w > 96) w = 96;
	if (h > rows - 2) h = rows - 2;
	if (w > cols - 2) w = cols - 2;
	if (h < 12) h = 12;
	if (w < 50) w = 50;
	if (h > rows) h = rows;
	if (w > cols) w = cols;
	if (h < 6) h = rows > 0 ? rows : 6;
	if (w < 16) w = cols > 0 ? cols : 16;

	int y = (rows - h) / 2;
	int x = (cols - w) / 2;
	if (y < 0) y = 0;
	if (x < 0) x = 0;

	*out_h = h;
	*out_w = w;
	*out_y = y;
	*out_x = x;
}

/** @brief Display the scrollable three-tab Help overlay (Cheat Sheet, Markdown Guide, User Guide). */
void ui_show_help(Editor *ed)
{
	int rows, cols, box_h, box_w, start_y, start_x;
	getmaxyx(stdscr, rows, cols);
	calc_help_win_geom(rows, cols, &box_h, &box_w, &start_y, &start_x);

	WINDOW *win = newwin(box_h, box_w, start_y, start_x);
	if (!win) return;
	keypad(win, TRUE);
	wbkgd(win, COLOR_PAIR(CP_HELP_BOX));
	curs_set(0);

	int active_tab = 0; /* 0 = Cheat Sheet, 1 = Markdown Guide, 2 = User Guide */
	int scroll_y[3] = {0, 0, 0};
	WrappedHelpList wrapped = { NULL, 0, 0 };
	int cached_tab = -1;
	int cached_w = -1;

	while (1) {
		werase(win);
		box(win, 0, 0);

		/* Header Title */
		wattron(win, COLOR_PAIR(CP_HEADER1) | A_BOLD);
		char title_buf[80];
		snprintf(title_buf, sizeof(title_buf), "%s v%s - Help & User Guide", MDE_APP_NAME, MDE_VERSION_STRING);
		int title_w = utf8_visual_width(title_buf, strlen(title_buf));
		int title_x = (box_w - title_w) / 2;
		if (title_x < 2) title_x = 2;
		if (box_w > 4) mvwadd_utf8_clipped(win, 1, title_x, title_buf, box_w - 4);
		wattroff(win, COLOR_PAIR(CP_HEADER1) | A_BOLD);

		/* Tab Bar on row 2 */
		static const char *const tab_labels[3] = {
			" 1: Cheat Sheet ",
			" 2: Markdown Guide ",
			" 3: User Guide "
		};
		int tab_x = (box_w >= 64) ? 6 : 2;
		for (int t = 0; t < 3; ++t) {
			int avail = (box_w - 2) - tab_x;
			if (avail <= 0)
				break;
			if (active_tab == t) {
				wattron(win, COLOR_PAIR(CP_STATUS_BAR) | A_BOLD);
				mvwadd_utf8_clipped(win, 2, tab_x, tab_labels[t], avail);
				wattroff(win, COLOR_PAIR(CP_STATUS_BAR) | A_BOLD);
			} else {
				wattron(win, COLOR_PAIR(CP_HELP_BOX) | A_DIM);
				mvwadd_utf8_clipped(win, 2, tab_x, tab_labels[t], avail);
				wattroff(win, COLOR_PAIR(CP_HELP_BOX) | A_DIM);
			}
			tab_x += utf8_visual_width(tab_labels[t], strlen(tab_labels[t])) + 2;
		}

		/* Horizontal divider under tab bar on row 3 */
		draw_box_hrule(win, 3, box_w);

		/* Content area between row 4 and row box_h - 4 */
		int visible_lines = box_h - 7;
		if (visible_lines < 1) visible_lines = 1;

		const HelpEntry *entries = s_editor_help;
		size_t total_entries = sizeof(s_editor_help) / sizeof(s_editor_help[0]);
		if (active_tab == 1) {
			entries = s_markdown_help;
			total_entries = sizeof(s_markdown_help) / sizeof(s_markdown_help[0]);
		} else if (active_tab == 2) {
			entries = s_user_guide;
			total_entries = sizeof(s_user_guide) / sizeof(s_user_guide[0]);
		}

		if (cached_tab != active_tab || cached_w != box_w) {
			build_wrapped_help(entries, total_entries, box_w, &wrapped);
			cached_tab = active_tab;
			cached_w = box_w;
		}

		size_t total_visual = wrapped.count;
		int max_scroll = (int)total_visual - visible_lines;
		if (max_scroll < 0) max_scroll = 0;
		if (scroll_y[active_tab] > max_scroll) scroll_y[active_tab] = max_scroll;

		for (int i = 0; i < visible_lines; ++i) {
			int cur_y = 4 + i;
			int entry_idx = scroll_y[active_tab] + i;

			if (entry_idx < (int)total_visual) {
				const WrappedHelpLine *wl = &wrapped.items[entry_idx];
				switch (wl->type) {
				case HELP_LINE_SECTION:
					wattron(win, COLOR_PAIR(CP_HEADER2) | A_BOLD);
					if (!wl->is_cont) {
						if (box_w > 6) {
							mvwaddstr(win, cur_y, 3, "▸ ");
							mvwadd_utf8_clipped(win, cur_y, 5, wl->text, box_w - 7);
						}
					} else if (box_w > 7) {
						mvwadd_utf8_clipped(win, cur_y, 5, wl->text, box_w - 7);
					}
					wattroff(win, COLOR_PAIR(CP_HEADER2) | A_BOLD);
					break;
				case HELP_LINE_ITEM:
					if (wl->col1) {
						int max_c1 = wl->stacked ? (box_w - 7) : 20;
						if (max_c1 > box_w - 7)
							max_c1 = box_w - 7;
						wattron(win, COLOR_PAIR(CP_HELP_KEY) | A_BOLD);
						mvwadd_utf8_clipped(win, cur_y, 5, wl->col1, max_c1);
						wattroff(win, COLOR_PAIR(CP_HELP_KEY) | A_BOLD);
					}
					if (wl->text[0]) {
						wattron(win, COLOR_PAIR(CP_HELP_BOX));
						int tx = wl->stacked ? 7 : 26;
						int max_tx = (box_w - 2) - tx;
						if (max_tx > 0)
							mvwadd_utf8_clipped(win, cur_y, tx, wl->text, max_tx);
						wattroff(win, COLOR_PAIR(CP_HELP_BOX));
					}
					break;
				case HELP_LINE_NOTE:
					if (wl->col1) {
						int max_c1 = wl->stacked ? (box_w - 7) : 20;
						if (max_c1 > box_w - 7)
							max_c1 = box_w - 7;
						wattron(win, COLOR_PAIR(CP_HEADER3) | A_BOLD);
						mvwadd_utf8_clipped(win, cur_y, 5, wl->col1, max_c1);
						wattroff(win, COLOR_PAIR(CP_HEADER3) | A_BOLD);
					}
					if (wl->text[0]) {
						wattron(win, COLOR_PAIR(CP_HELP_BOX));
						int tx = wl->stacked ? 7 : 26;
						int max_tx = (box_w - 2) - tx;
						if (max_tx > 0)
							mvwadd_utf8_clipped(win, cur_y, tx, wl->text, max_tx);
						wattroff(win, COLOR_PAIR(CP_HELP_BOX));
					}
					break;
				case HELP_LINE_TEXT:
					wattron(win, COLOR_PAIR(CP_HELP_BOX));
					if (box_w > 7)
						mvwadd_utf8_clipped(win, cur_y, 5, wl->text, box_w - 7);
					wattroff(win, COLOR_PAIR(CP_HELP_BOX));
					break;
				case HELP_LINE_BLANK:
				default:
					break;
				}
			}
		}

		/* Horizontal divider above footer on row box_h - 3 */
		draw_box_hrule(win, box_h - 3, box_w);

		/* Scroll indicator if content overflows */
		if (total_visual > (size_t)visible_lines) {
			char scroll_info[96];
			int end_line = scroll_y[active_tab] + visible_lines;
			if (end_line > (int)total_visual) end_line = (int)total_visual;
			snprintf(scroll_info, sizeof(scroll_info), " [ %sLine %d-%d of %zu%s ] ",
					 scroll_y[active_tab] > 0 ? "▲ " : "",
					 scroll_y[active_tab] + 1,
					 end_line,
					 total_visual,
					 (scroll_y[active_tab] + visible_lines < (int)total_visual) ? " ▼" : "");
			int info_w = utf8_visual_width(scroll_info, strlen(scroll_info));
			int info_x = (box_w - info_w) / 2;
			if (info_x > 1 && box_w > 4) {
				wattron(win, COLOR_PAIR(CP_MARKER) | A_BOLD);
				mvwadd_utf8_clipped(win, box_h - 3, info_x, scroll_info, box_w - 4);
				wattroff(win, COLOR_PAIR(CP_MARKER) | A_BOLD);
			}
		}

		/* Footer hint on row box_h - 2 */
		wattron(win, COLOR_PAIR(CP_MARKER) | A_DIM);
		const char *footer = "Tab/1-3/←→: Switch Tab │ ↑/↓/PgUp/PgDn: Scroll │ Esc/q: Close";
		int footer_w = utf8_visual_width(footer, strlen(footer));
		int footer_x = (box_w - footer_w) / 2;
		if (footer_x < 2) footer_x = 2;
		if (box_w > 4) mvwadd_utf8_clipped(win, box_h - 2, footer_x, footer, box_w - 4);
		wattroff(win, COLOR_PAIR(CP_MARKER) | A_DIM);

		wrefresh(win);

		int ch = wgetch(win);
		if (ch == ERR) continue;

		if (ch == KEY_RESIZE) {
			delwin(win);
			ed->rendered_dirty = true;
			erase();
			ui_draw(ed);

			getmaxyx(stdscr, rows, cols);
			calc_help_win_geom(rows, cols, &box_h, &box_w, &start_y, &start_x);

			win = newwin(box_h, box_w, start_y, start_x);
			if (!win) {
				free(wrapped.items);
				touchwin(stdscr);
				ui_draw(ed);
				return;
			}
			keypad(win, TRUE);
			wbkgd(win, COLOR_PAIR(CP_HELP_BOX));
			curs_set(0);
			continue;
		}

		if (ch == 27 || ch == 'q' || ch == 'Q' || ch == KEY_F(1) || ch == CTRL_KEY('g') || ch == CTRL_KEY('x')) {
			break;
		} else if (ch == '\n' || ch == '\r') {
			break;
		} else if (ch == '\t' || ch == KEY_RIGHT) {
			active_tab = (active_tab + 1) % 3;
		} else if (ch == KEY_BTAB || ch == KEY_LEFT) {
			active_tab = (active_tab + 2) % 3;
		} else if (ch == '1') {
			active_tab = 0;
		} else if (ch == '2') {
			active_tab = 1;
		} else if (ch == '3') {
			active_tab = 2;
		} else if (ch == KEY_UP || ch == 'k' || ch == 'K') {
			if (scroll_y[active_tab] > 0) {
				scroll_y[active_tab]--;
			}
		} else if (ch == KEY_DOWN || ch == 'j' || ch == 'J') {
			if (scroll_y[active_tab] < max_scroll) {
				scroll_y[active_tab]++;
			}
		} else if (ch == KEY_PPAGE) {
			scroll_y[active_tab] -= visible_lines;
			if (scroll_y[active_tab] < 0) scroll_y[active_tab] = 0;
		} else if (ch == KEY_NPAGE) {
			scroll_y[active_tab] += visible_lines;
			if (scroll_y[active_tab] > max_scroll) scroll_y[active_tab] = max_scroll;
		} else if (ch == KEY_HOME) {
			scroll_y[active_tab] = 0;
		} else if (ch == KEY_END) {
			scroll_y[active_tab] = max_scroll;
		}
	}

	free(wrapped.items);
	delwin(win);
	touchwin(stdscr);
	ui_draw(ed);
}
