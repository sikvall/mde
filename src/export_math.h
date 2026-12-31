/**
 * @file export_math.h
 * @brief Render LaTeX math fragments to PNG images for EPUB export.
 */

#ifndef MDE_EXPORT_MATH_H
#define MDE_EXPORT_MATH_H

#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stddef.h>
#include <limits.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXPORT_MATH_MAX_TEX 4096

typedef struct {
	char *tex;                 /**< Heap copy of the math source (no delimiters) */
	bool display;              /**< true for display math, false for inline */
	char disk_path[PATH_MAX];  /**< Rendered PNG path, or empty if rendering failed */
	bool rendered;             /**< true if disk_path points at a usable PNG */
} ExportMathItem;

typedef struct {
	ExportMathItem *items;
	size_t count;
	size_t cap;
	char tmp_dir[PATH_MAX];
	bool tools_ok;
	bool attempted;
} ExportMathCache;

void export_math_cache_init(ExportMathCache *cache);
void export_math_cache_free(ExportMathCache *cache);

/**
 * @brief Record a unique math fragment. Returns the cache index, or (size_t)-1 on failure.
 */
size_t export_math_cache_add(ExportMathCache *cache, const char *tex, size_t len, bool display);

/**
 * @brief Return true when both `latex` and `dvipng` are executable on PATH.
 */
bool export_math_tools_available(void);

/**
 * @brief Describe missing math-rendering tools.
 *
 * Writes a short phrase such as "latex is not installed" into @p buf.
 * @return true if at least one required tool is missing, false if both exist.
 */
bool export_math_missing_tools(char *buf, size_t cap);

/**
 * @brief Render every cached fragment to PNG using latex + dvipng.
 *
 * Missing tools or a failed formula leave that item unrendered so the caller
 * can fall back to the original math source.
 */
bool export_math_cache_render(ExportMathCache *cache);

/** @brief Look up a previously added fragment. */
const ExportMathItem *export_math_cache_find(const ExportMathCache *cache,
											 const char *tex, size_t len, bool display);

#ifdef __cplusplus
}
#endif

#endif /* MDE_EXPORT_MATH_H */
