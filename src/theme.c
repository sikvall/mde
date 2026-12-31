/**
 * @file theme.c
 * @brief Implementation of color themes, syntax highlighting palettes, and visual styles.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _XOPEN_SOURCE_EXTENDED 1
#include "theme.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static ThemeId g_current_theme = THEME_DEFAULT;
static bool g_colors_initialized = false;

static const char *const s_theme_names[THEME_COUNT] = {
	"default",
	"solarized-dark",
	"solarized-light",
	"nord",
	"dracula",
	"gruvbox",
	"high-contrast"
};

static const char *const s_theme_display[THEME_COUNT] = {
	"Default",
	"Solarized Dark",
	"Solarized Light",
	"Nord",
	"Dracula",
	"Gruvbox Dark",
	"High Contrast"
};

const char *theme_name(ThemeId id)
{
	if (id < 0 || id >= THEME_COUNT) return s_theme_names[THEME_DEFAULT];
	return s_theme_names[id];
}

const char *theme_display_name(ThemeId id)
{
	if (id < 0 || id >= THEME_COUNT) return s_theme_display[THEME_DEFAULT];
	return s_theme_display[id];
}

bool theme_parse_name(const char *name, ThemeId *out_id)
{
	if (!name || !name[0] || !out_id) return false;
	for (int i = 0; i < THEME_COUNT; ++i) {
		if (strcasecmp(name, s_theme_names[i]) == 0 ||
		    strcasecmp(name, s_theme_display[i]) == 0) {
			*out_id = (ThemeId)i;
			return true;
		}
	}
	return false;
}

ThemeId theme_get_current(void)
{
	return g_current_theme;
}

typedef struct {
	short def_fg, def_bg;
	short h1, h2, h3, h4, h5, h6;
	short marker, marker_act;
	short bold, italic, bold_italic, strike;
	short code_fg, code_bg, cblk_fg, cblk_bg;
	short quote, link, url;
	short task_u, task_c, hrule;
	short lnum, lnum_cur, gutter;
	short ruler_fg, ruler_bg, ruler_cur_fg, ruler_cur_bg, ruler_lim;
	short bar_fg, bar_bg, bar_acc, bar_dirty;
	short smatch_fg, smatch_bg, scur_fg, scur_bg;
	short divider;
	short help_fg, help_bg, help_key;
	short dlg_fg, dlg_bg;
	short kw, str, cmt, num, typ;
} ThemePalette256;

static const ThemePalette256 s_palettes[THEME_COUNT] = {
	/* THEME_DEFAULT */
	{
		-1, -1,
		81, 221, 114, 211, 141, 180,
		244, 81,
		255, 223, 229, 242,
		115, 236, 250, 235,
		247, 75, 242,
		214, 48, 67,
		240, 220, 220,
		241, 234, 220, 236, 203,
		254, 237, 81, 203,
		16, 221, 16, 48,
		239,
		253, 236, 81,
		255, 238,
		81, 114, 244, 214, 141
	},
	/* THEME_SOLARIZED_DARK */
	{
		246, -1,
		33, 136, 64, 166, 125, 37,
		240, 37,
		254, 136, 166, 240,
		37, 235, 246, 235,
		244, 33, 241,
		136, 64, 240,
		239, 136, 136,
		241, 234, 136, 235, 160,
		254, 235, 37, 160,
		16, 136, 16, 64,
		238,
		252, 235, 37,
		254, 236,
		64, 37, 240, 125, 136
	},
	/* THEME_SOLARIZED_LIGHT */
	{
		240, -1,
		33, 136, 64, 166, 125, 37,
		245, 33,
		235, 136, 166, 246,
		37, 254, 238, 254,
		244, 33, 246,
		166, 64, 246,
		246, 166, 166,
		244, 254, 166, 253, 160,
		235, 253, 33, 160,
		16, 221, 16, 114,
		250,
		235, 254, 33,
		235, 253,
		64, 37, 245, 125, 136
	},
	/* THEME_NORD */
	{
		253, -1,
		110, 109, 108, 174, 139, 179,
		243, 110,
		255, 179, 223, 243,
		109, 236, 252, 236,
		248, 110, 243,
		179, 108, 67,
		241, 110, 110,
		243, 235, 110, 237, 174,
		255, 237, 110, 174,
		16, 179, 16, 108,
		239,
		254, 236, 110,
		255, 237,
		110, 108, 243, 139, 109
	},
	/* THEME_DRACULA */
	{
		255, -1,
		141, 212, 84, 117, 215, 228,
		61, 212,
		255, 228, 215, 61,
		84, 236, 253, 235,
		61, 117, 61,
		215, 84, 61,
		61, 141, 141,
		61, 235, 141, 237, 203,
		255, 236, 212, 203,
		16, 228, 16, 84,
		60,
		255, 236, 141,
		255, 237,
		212, 228, 61, 141, 117
	},
	/* THEME_GRUVBOX */
	{
		223, -1,
		214, 142, 108, 175, 167, 109,
		243, 214,
		229, 214, 223, 243,
		142, 236, 223, 235,
		246, 109, 243,
		214, 142, 243,
		241, 214, 214,
		243, 235, 214, 237, 167,
		223, 237, 214, 167,
		16, 214, 16, 142,
		239,
		223, 236, 214,
		229, 237,
		167, 142, 244, 175, 214
	},
	/* THEME_HIGH_CONTRAST */
	{
		15, -1,
		51, 226, 46, 201, 39, 208,
		248, 51,
		15, 226, 226, 246,
		46, 16, 15, 16,
		51, 39, 248,
		226, 46, 51,
		248, 226, 226,
		250, 16, 226, 16, 196,
		16, 15, 21, 196,
		16, 226, 16, 46,
		250,
		15, 16, 51,
		15, 16,
		51, 46, 248, 201, 226
	}
};

static void apply_palette_256(const ThemePalette256 *p)
{
	init_pair(CP_DEFAULT,           p->def_fg,      p->def_bg);
	init_pair(CP_HEADER1,           p->h1,          p->def_bg);
	init_pair(CP_HEADER2,           p->h2,          p->def_bg);
	init_pair(CP_HEADER3,           p->h3,          p->def_bg);
	init_pair(CP_HEADER4,           p->h4,          p->def_bg);
	init_pair(CP_HEADER5,           p->h5,          p->def_bg);
	init_pair(CP_HEADER6,           p->h6,          p->def_bg);
	init_pair(CP_MARKER,            p->marker,      p->def_bg);
	init_pair(CP_MARKER_ACTIVE,     p->marker_act,  p->def_bg);
	init_pair(CP_BOLD,              p->bold,        p->def_bg);
	init_pair(CP_ITALIC,            p->italic,      p->def_bg);
	init_pair(CP_BOLD_ITALIC,       p->bold_italic, p->def_bg);
	init_pair(CP_STRIKE,            p->strike,      p->def_bg);
	init_pair(CP_CODE,              p->code_fg,     p->code_bg);
	init_pair(CP_CODE_BLOCK,        p->cblk_fg,     p->cblk_bg);
	init_pair(CP_BLOCKQUOTE,        p->quote,       p->def_bg);
	init_pair(CP_LINK,              p->link,        p->def_bg);
	init_pair(CP_URL,               p->url,         p->def_bg);
	init_pair(CP_TASK_UNCHECKED,    p->task_u,      p->def_bg);
	init_pair(CP_TASK_CHECKED,      p->task_c,      p->def_bg);
	init_pair(CP_HRULE,             p->hrule,       p->def_bg);
	init_pair(CP_LINE_NUM,          p->lnum,        p->def_bg);
	init_pair(CP_LINE_NUM_CUR,      p->lnum_cur,    p->def_bg);
	init_pair(CP_GUTTER_MARKER,     p->gutter,      p->def_bg);
	init_pair(CP_RULER,             p->ruler_fg,    p->ruler_bg);
	init_pair(CP_RULER_CURSOR,      p->ruler_cur_fg, p->ruler_cur_bg);
	init_pair(CP_RULER_LIMIT,       p->ruler_lim,   p->ruler_bg);
	init_pair(CP_STATUS_BAR,        p->bar_fg,      p->bar_bg);
	init_pair(CP_STATUS_BAR_ACCENT, p->bar_acc,     p->bar_bg);
	init_pair(CP_STATUS_BAR_DIRTY,  p->bar_dirty,   p->bar_bg);
	init_pair(CP_SEARCH_MATCH,      p->smatch_fg,   p->smatch_bg);
	init_pair(CP_SEARCH_CUR,        p->scur_fg,     p->scur_bg);
	init_pair(CP_DIVIDER,           p->divider,     p->def_bg);
	init_pair(CP_HELP_BOX,          p->help_fg,     p->help_bg);
	init_pair(CP_HELP_KEY,          p->help_key,    p->help_bg);
	init_pair(CP_DIALOG_BOX,        p->dlg_fg,      p->dlg_bg);
	init_pair(CP_CODE_KEYWORD,      p->kw,          p->cblk_bg);
	init_pair(CP_CODE_STRING,       p->str,         p->cblk_bg);
	init_pair(CP_CODE_COMMENT,      p->cmt,         p->cblk_bg);
	init_pair(CP_CODE_NUMBER,       p->num,         p->cblk_bg);
	init_pair(CP_CODE_TYPE,         p->typ,         p->cblk_bg);
}

static void apply_palette_16(ThemeId id)
{
	short bar_fg = (id == THEME_HIGH_CONTRAST) ? COLOR_BLACK : COLOR_BLACK;
	short bar_bg = COLOR_WHITE;
	short h1 = (id == THEME_GRUVBOX) ? COLOR_YELLOW : COLOR_CYAN;

	init_pair(CP_DEFAULT,           -1,            -1);
	init_pair(CP_HEADER1,           h1,            -1);
	init_pair(CP_HEADER2,           COLOR_YELLOW,  -1);
	init_pair(CP_HEADER3,           COLOR_GREEN,   -1);
	init_pair(CP_HEADER4,           COLOR_MAGENTA, -1);
	init_pair(CP_HEADER5,           COLOR_BLUE,    -1);
	init_pair(CP_HEADER6,           COLOR_WHITE,   -1);
	init_pair(CP_MARKER,            COLOR_BLACK,   -1);
	init_pair(CP_MARKER_ACTIVE,     COLOR_CYAN,    -1);
	init_pair(CP_BOLD,              COLOR_WHITE,   -1);
	init_pair(CP_ITALIC,            COLOR_YELLOW,  -1);
	init_pair(CP_BOLD_ITALIC,       COLOR_YELLOW,  -1);
	init_pair(CP_STRIKE,            COLOR_WHITE,   -1);
	init_pair(CP_CODE,              COLOR_GREEN,   -1);
	init_pair(CP_CODE_BLOCK,        COLOR_WHITE,   -1);
	init_pair(CP_BLOCKQUOTE,        COLOR_CYAN,    -1);
	init_pair(CP_LINK,              COLOR_BLUE,    -1);
	init_pair(CP_URL,               COLOR_BLACK,   -1);
	init_pair(CP_TASK_UNCHECKED,    COLOR_YELLOW,  -1);
	init_pair(CP_TASK_CHECKED,      COLOR_GREEN,   -1);
	init_pair(CP_HRULE,             COLOR_CYAN,    -1);
	init_pair(CP_LINE_NUM,          COLOR_WHITE,   -1);
	init_pair(CP_LINE_NUM_CUR,      COLOR_YELLOW,  -1);
	init_pair(CP_GUTTER_MARKER,     COLOR_YELLOW,  -1);
	init_pair(CP_RULER,             COLOR_WHITE,   -1);
	init_pair(CP_RULER_CURSOR,      COLOR_YELLOW,  -1);
	init_pair(CP_RULER_LIMIT,       COLOR_RED,     -1);
	init_pair(CP_STATUS_BAR,        bar_fg,        bar_bg);
	init_pair(CP_STATUS_BAR_ACCENT, COLOR_BLUE,    bar_bg);
	init_pair(CP_STATUS_BAR_DIRTY,  COLOR_RED,     bar_bg);
	init_pair(CP_SEARCH_MATCH,      COLOR_BLACK,   COLOR_YELLOW);
	init_pair(CP_SEARCH_CUR,        COLOR_BLACK,   COLOR_GREEN);
	init_pair(CP_DIVIDER,           COLOR_WHITE,   -1);
	init_pair(CP_HELP_BOX,          COLOR_WHITE,   COLOR_BLUE);
	init_pair(CP_HELP_KEY,          COLOR_YELLOW,  COLOR_BLUE);
	init_pair(CP_DIALOG_BOX,        COLOR_WHITE,   COLOR_BLUE);
	init_pair(CP_CODE_KEYWORD,      COLOR_CYAN,    -1);
	init_pair(CP_CODE_STRING,       COLOR_GREEN,   -1);
	init_pair(CP_CODE_COMMENT,      COLOR_WHITE,   -1);
	init_pair(CP_CODE_NUMBER,       COLOR_YELLOW,  -1);
	init_pair(CP_CODE_TYPE,         COLOR_MAGENTA, -1);
}

static ThemePalette256 g_active_palette;
static bool g_active_palette_valid = false;

static bool build_custom_theme_path(const char *name, char *out_path, size_t cap)
{
	if (!name || !name[0] || !out_path || cap == 0) return false;
	for (const char *p = name; *p; ++p) {
		if (*p == '/' || *p == '\\' || (*p == '.' && p[1] == '.'))
			return false;
	}
	const char *xdg = getenv("XDG_CONFIG_HOME");
	int n;
	if (xdg && xdg[0]) {
		n = snprintf(out_path, cap, "%s/mde/themes/%s.conf", xdg, name);
	} else {
		const char *home = getenv("HOME");
		if (!home || !home[0]) return false;
		n = snprintf(out_path, cap, "%s/.config/mde/themes/%s.conf", home, name);
	}
	return (n > 0 && (size_t)n < cap);
}

static bool parse_short_color(const char *val, short *out)
{
	if (!val || !val[0] || !out) return false;
	char *end = NULL;
	long v = strtol(val, &end, 10);
	if (end == val || v < -1 || v > 255) return false;
	*out = (short)v;
	return true;
}

bool theme_load_custom(const char *name)
{
	char path[1024];
	if (!build_custom_theme_path(name, path, sizeof(path))) return false;
	FILE *f = fopen(path, "r");
	if (!f) return false;

	ThemePalette256 pal = g_active_palette_valid ? g_active_palette : s_palettes[g_current_theme];
	char line[256];
	while (fgets(line, sizeof(line), f)) {
		char *p = line;
		while (*p && isspace((unsigned char)*p)) p++;
		if (*p == '#' || *p == '\0') continue;
		char *eq = strchr(p, '=');
		if (!eq) continue;
		*eq = '\0';
		char *k_end = eq;
		while (k_end > p && isspace((unsigned char)k_end[-1])) *--k_end = '\0';
		char *val = eq + 1;
		while (*val && isspace((unsigned char)*val)) val++;
		char *v_end = val + strlen(val);
		while (v_end > val && isspace((unsigned char)v_end[-1])) *--v_end = '\0';

		short c = 0;
		if (!parse_short_color(val, &c)) continue;
		if (strcmp(p, "h1") == 0) pal.h1 = c;
		else if (strcmp(p, "h2") == 0) pal.h2 = c;
		else if (strcmp(p, "h3") == 0) pal.h3 = c;
		else if (strcmp(p, "h4") == 0) pal.h4 = c;
		else if (strcmp(p, "h5") == 0) pal.h5 = c;
		else if (strcmp(p, "h6") == 0) pal.h6 = c;
		else if (strcmp(p, "marker") == 0) pal.marker = c;
		else if (strcmp(p, "marker_active") == 0) pal.marker_act = c;
		else if (strcmp(p, "bold") == 0) pal.bold = c;
		else if (strcmp(p, "italic") == 0) pal.italic = c;
		else if (strcmp(p, "code_fg") == 0) pal.code_fg = c;
		else if (strcmp(p, "code_bg") == 0) pal.code_bg = c;
		else if (strcmp(p, "link") == 0) pal.link = c;
		else if (strcmp(p, "quote") == 0) pal.quote = c;
		else if (strcmp(p, "keyword") == 0) pal.kw = c;
		else if (strcmp(p, "string") == 0) pal.str = c;
		else if (strcmp(p, "comment") == 0) pal.cmt = c;
		else if (strcmp(p, "number") == 0) pal.num = c;
		else if (strcmp(p, "type") == 0) pal.typ = c;
	}
	fclose(f);

	g_active_palette = pal;
	g_active_palette_valid = true;
	if (g_colors_initialized && has_colors() && COLORS >= 256) {
		apply_palette_256(&g_active_palette);
	}
	return true;
}

bool theme_save_custom(const char *name)
{
	char path[1024];
	if (!build_custom_theme_path(name, path, sizeof(path))) return false;

	/* Ensure parent directories exist */
	char dir[1024];
	snprintf(dir, sizeof(dir), "%s", path);
	char *slash = strrchr(dir, '/');
	if (slash) {
		*slash = '\0';
		char *parent = strrchr(dir, '/');
		if (parent) {
			*parent = '\0';
			(void)mkdir(dir, 0755);
			*parent = '/';
		}
		(void)mkdir(dir, 0755);
	}

	const ThemePalette256 *p = g_active_palette_valid ? &g_active_palette : &s_palettes[g_current_theme];
	FILE *f = fopen(path, "w");
	if (!f) return false;
	fprintf(f, "# mde custom theme: %s\n", name);
	fprintf(f, "h1 = %d\nh2 = %d\nh3 = %d\nh4 = %d\nh5 = %d\nh6 = %d\n",
		p->h1, p->h2, p->h3, p->h4, p->h5, p->h6);
	fprintf(f, "marker = %d\nmarker_active = %d\n", p->marker, p->marker_act);
	fprintf(f, "bold = %d\nitalic = %d\n", p->bold, p->italic);
	fprintf(f, "code_fg = %d\ncode_bg = %d\n", p->code_fg, p->code_bg);
	fprintf(f, "link = %d\nquote = %d\n", p->link, p->quote);
	fprintf(f, "keyword = %d\nstring = %d\ncomment = %d\nnumber = %d\ntype = %d\n",
		p->kw, p->str, p->cmt, p->num, p->typ);
	return (fclose(f) == 0);
}

void theme_apply(ThemeId id)
{
	if (id < 0 || id >= THEME_COUNT) id = THEME_DEFAULT;
	g_current_theme = id;
	g_active_palette = s_palettes[id];
	g_active_palette_valid = true;
	if (!g_colors_initialized || !has_colors()) return;

	if (COLORS >= 256) {
		apply_palette_256(&g_active_palette);
	} else {
		apply_palette_16(id);
	}
}

/**
 * @brief Initialize 256-color (or 8/16-color fallback) ncurses color pairs.
 */
void theme_init(void)
{
	if (!has_colors()) return;

	start_color();
	use_default_colors();
	g_colors_initialized = true;
	theme_apply(g_current_theme);
}

/**
 * @brief Return the ncurses video attributes and color pair for a Markdown token.
 */
attr_t theme_token_attr(MdTokenType type, bool is_active_line)
{
	/* When on the active line, show markers prominently rather than dimmed */
	attr_t marker_attr = is_active_line
		? (COLOR_PAIR(CP_MARKER_ACTIVE) | A_BOLD)
		: (COLOR_PAIR(CP_MARKER) | A_DIM);

	switch (type) {
	case MD_HEADER_MARKER_1:
	case MD_HEADER_MARKER_2:
	case MD_HEADER_MARKER_3:
	case MD_HEADER_MARKER_4:
	case MD_HEADER_MARKER_5:
	case MD_HEADER_MARKER_6:
		return marker_attr;

	case MD_HEADER_TEXT_1:
		return COLOR_PAIR(CP_HEADER1) | A_BOLD;
	case MD_HEADER_TEXT_2:
		return COLOR_PAIR(CP_HEADER2) | A_BOLD;
	case MD_HEADER_TEXT_3:
		return COLOR_PAIR(CP_HEADER3) | A_BOLD;
	case MD_HEADER_TEXT_4:
		return COLOR_PAIR(CP_HEADER4) | A_BOLD;
	case MD_HEADER_TEXT_5:
		return COLOR_PAIR(CP_HEADER5) | A_BOLD;
	case MD_HEADER_TEXT_6:
		return COLOR_PAIR(CP_HEADER6) | A_BOLD;

	case MD_BLOCKQUOTE_MARKER:
		return is_active_line
			? (COLOR_PAIR(CP_HEADER1) | A_BOLD)
			: (COLOR_PAIR(CP_MARKER) | A_DIM);
	case MD_BLOCKQUOTE_TEXT:
		return COLOR_PAIR(CP_BLOCKQUOTE);

	case MD_INDENT_MARKER:
		return is_active_line
			? (COLOR_PAIR(CP_HEADER3) | A_BOLD)
			: (COLOR_PAIR(CP_MARKER) | A_DIM);

	case MD_LIST_BULLET:
		return is_active_line
			? (COLOR_PAIR(CP_HEADER2) | A_BOLD)
			: (COLOR_PAIR(CP_HEADER2));

	case MD_TASK_UNCHECKED:
		return COLOR_PAIR(CP_TASK_UNCHECKED) | A_BOLD;
	case MD_TASK_CHECKED:
		return COLOR_PAIR(CP_TASK_CHECKED) | A_BOLD;

	case MD_CODE_FENCE:
		return marker_attr;
	case MD_CODE_FENCE_LANG:
		return COLOR_PAIR(CP_HEADER3) | A_BOLD;
	case MD_CODE_BLOCK_LINE:
		return COLOR_PAIR(CP_CODE_BLOCK);
	case MD_CODE_KEYWORD:
		return COLOR_PAIR(CP_CODE_KEYWORD) | A_BOLD;
	case MD_CODE_STRING:
		return COLOR_PAIR(CP_CODE_STRING);
	case MD_CODE_COMMENT:
		return COLOR_PAIR(CP_CODE_COMMENT) | A_DIM;
	case MD_CODE_NUMBER:
		return COLOR_PAIR(CP_CODE_NUMBER);
	case MD_CODE_TYPE:
		return COLOR_PAIR(CP_CODE_TYPE);

	case MD_HRULE:
		return COLOR_PAIR(CP_HRULE) | A_BOLD;

	case MD_TABLE_BORDER:
		return COLOR_PAIR(CP_HRULE);
	case MD_TABLE_HEADER:
		return COLOR_PAIR(CP_BOLD) | A_BOLD;
	case MD_TABLE_CELL:
		return COLOR_PAIR(CP_DEFAULT);

	case MD_BOLD_MARKER:
		return marker_attr;
	case MD_BOLD_TEXT:
		return COLOR_PAIR(CP_BOLD) | A_BOLD;

	case MD_ITALIC_MARKER:
		return marker_attr;
	case MD_ITALIC_TEXT:
		return COLOR_PAIR(CP_ITALIC) | A_UNDERLINE;

	case MD_BOLD_ITALIC_MARKER:
		return marker_attr;
	case MD_BOLD_ITALIC_TEXT:
		return COLOR_PAIR(CP_BOLD_ITALIC) | A_BOLD | A_UNDERLINE;

	case MD_STRIKE_MARKER:
		return marker_attr;
	case MD_STRIKE_TEXT:
		return COLOR_PAIR(CP_STRIKE) | A_DIM;

	case MD_INLINE_CODE_MARKER:
		return marker_attr;
	case MD_INLINE_CODE_TEXT:
		return COLOR_PAIR(CP_CODE);

	case MD_LINK_BRACKET:
	case MD_LINK_URL_PAREN:
		return marker_attr;
	case MD_LINK_TEXT:
		return COLOR_PAIR(CP_LINK) | A_UNDERLINE;
	case MD_LINK_URL:
		return COLOR_PAIR(CP_URL) | A_DIM;

	case MD_IMAGE_MARKER:
		return COLOR_PAIR(CP_HEADER4) | A_BOLD;

	case MD_FOOTNOTE_REF:
	case MD_FOOTNOTE_DEF:
		return COLOR_PAIR(CP_HEADER3) | A_BOLD;

	case MD_AUTO_LINK:
		return COLOR_PAIR(CP_LINK) | A_UNDERLINE;

	case MD_MATH_MARKER:
		return marker_attr;
	case MD_MATH_INLINE:
	case MD_MATH_DISPLAY:
		return COLOR_PAIR(CP_CODE);

	case MD_TEXT:
	default:
		return COLOR_PAIR(CP_DEFAULT);
	}
}
