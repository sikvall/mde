/**
 * @file theme.h
 * @brief Terminal color palette, styling, and visual attributes.
 *
 * Configures 256-color and 16-color ncurses color pairs for all syntax
 * tokens (headers, lists, bold, italic, code blocks, tables, checkboxes),
 * UI chrome (gutter, ruler, status bar, divider, dialogs), and active states.
 */

#ifndef MDE_THEME_H
#define MDE_THEME_H

#include "mde_curses.h"
#include "markdown.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Built-in color theme identifiers.
 */
typedef enum {
	THEME_DEFAULT = 0,
	THEME_SOLARIZED_DARK,
	THEME_SOLARIZED_LIGHT,
	THEME_NORD,
	THEME_DRACULA,
	THEME_GRUVBOX,
	THEME_HIGH_CONTRAST,
	THEME_COUNT
} ThemeId;

/**
 * Color pair identifier enumeration.
 */
enum ColorPairId {
	CP_DEFAULT = 1,
	CP_HEADER1,
	CP_HEADER2,
	CP_HEADER3,
	CP_HEADER4,
	CP_HEADER5,
	CP_HEADER6,
	CP_MARKER,            /**< Inactive/dim syntax markers (#, **, etc.) */
	CP_MARKER_ACTIVE,     /**< Highlighted syntax markers on active line */
	CP_BOLD,
	CP_ITALIC,
	CP_BOLD_ITALIC,
	CP_STRIKE,
	CP_CODE,
	CP_CODE_BLOCK,
	CP_BLOCKQUOTE,
	CP_LINK,
	CP_URL,
	CP_TASK_UNCHECKED,
	CP_TASK_CHECKED,
	CP_HRULE,
	CP_LINE_NUM,
	CP_LINE_NUM_CUR,
	CP_GUTTER_MARKER,     /**< Active line pointer in gutter (▶) */
	CP_RULER,             /**< Column ruler base ticks and numbers */
	CP_RULER_CURSOR,      /**< Column ruler cursor indicator (▼) */
	CP_RULER_LIMIT,       /**< Active auto line break guide tick (┆) */
	CP_STATUS_BAR,
	CP_STATUS_BAR_ACCENT,
	CP_STATUS_BAR_DIRTY,
	CP_SEARCH_MATCH,
	CP_SEARCH_CUR,
	CP_DIVIDER,
	CP_HELP_BOX,
	CP_HELP_KEY,
	CP_DIALOG_BOX,
	CP_CODE_KEYWORD,      /**< Fenced code block keyword */
	CP_CODE_STRING,       /**< Fenced code block string literal */
	CP_CODE_COMMENT,      /**< Fenced code block comment */
	CP_CODE_NUMBER,       /**< Fenced code block numeric literal */
	CP_CODE_TYPE          /**< Fenced code block type / tag / key */
};

/**
 * @brief Initialize all color pairs and attributes in ncurses.
 *
 * Detects terminal color depth (256-color palette vs. 16/8-color fallback)
 * and sets up appropriate foreground and background pairs.
 */
void theme_init(void);

/**
 * @brief Apply a built-in color theme (re-initializes ncurses color pairs if active).
 * @param id Built-in ThemeId to activate.
 */
void theme_apply(ThemeId id);

/**
 * @brief Return the currently active ThemeId.
 */
ThemeId theme_get_current(void);

/**
 * @brief Return canonical config key name for a theme (e.g., "solarized-dark").
 */
const char *theme_name(ThemeId id);

/**
 * @brief Return human-readable display name for a theme (e.g., "Solarized Dark").
 */
const char *theme_display_name(ThemeId id);

/**
 * @brief Parse a theme name string (case-insensitive) into a ThemeId.
 */
bool theme_parse_name(const char *name, ThemeId *out_id);

/**
 * @brief Load optional color overrides for a theme from ~/.config/mde/themes/<name>.conf.
 * @return true if a custom theme file was found and applied.
 */
bool theme_load_custom(const char *name);

/**
 * @brief Save the active theme palette to ~/.config/mde/themes/<name>.conf.
 * @return true on success.
 */
bool theme_save_custom(const char *name);

/**
 * @brief Retrieve ncurses video attribute and color pair for a markdown token.
 *
 * @param type The markdown token type (header, bold, code, marker, etc.).
 * @param is_active_line True if the token is on the current cursor line.
 * @return Combined ncurses attr_t value.
 */
attr_t theme_token_attr(MdTokenType type, bool is_active_line);

#ifdef __cplusplus
}
#endif

#endif /* MDE_THEME_H */
