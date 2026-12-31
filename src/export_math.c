/**
 * @file export_math.c
 * @brief Batch-render LaTeX math to PNG via latex and dvipng.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "export_math.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

static bool cmd_on_path(const char *name)
{
	if (!name || !name[0]) return false;
	if (strchr(name, '/')) {
		return access(name, X_OK) == 0;
	}
	const char *path = getenv("PATH");
	if (!path || !path[0]) path = "/usr/bin:/bin";
	char buf[PATH_MAX];
	const char *p = path;
	while (*p) {
		const char *colon = strchr(p, ':');
		size_t dlen = colon ? (size_t)(colon - p) : strlen(p);
		if (dlen == 0) {
			if (snprintf(buf, sizeof(buf), "./%s", name) < (int)sizeof(buf) &&
				access(buf, X_OK) == 0) {
				return true;
			}
		} else if (dlen + 1 + strlen(name) < sizeof(buf)) {
			memcpy(buf, p, dlen);
			buf[dlen] = '/';
			memcpy(buf + dlen + 1, name, strlen(name) + 1);
			if (access(buf, X_OK) == 0) return true;
		}
		if (!colon) break;
		p = colon + 1;
	}
	return false;
}

static bool math_source_is_safe(const char *tex, size_t len)
{
	if (!tex || len == 0 || len > EXPORT_MATH_MAX_TEX) return false;

	int depth = 0;
	for (size_t i = 0; i < len; ++i) {
		if (tex[i] == '\\' && i + 1 < len) {
			i++;
			continue;
		}
		if (tex[i] == '{') depth++;
		else if (tex[i] == '}') {
			depth--;
			if (depth < 0) return false;
		}
	}
	if (depth != 0) return false;

	static const char *deny[] = {
		"\\input", "\\include", "\\includegraphics", "\\openin", "\\openout",
		"\\write", "\\read", "\\catcode", "\\csname", "\\immediate",
		"\\special", "\\directlua", "\\usepackage", "\\documentclass",
		"\\begin{document}", "\\end{document}", "\\begin{preview}",
		"\\end{preview}", "\\loop", "\\every", "\\newcommand", "\\renewcommand",
		"\\def", "\\let", "\\futurelet", NULL
	};

	for (size_t d = 0; deny[d]; ++d) {
		size_t n = strlen(deny[d]);
		if (n > len) continue;
		for (size_t i = 0; i + n <= len; ++i) {
			if (strncasecmp(tex + i, deny[d], n) == 0) return false;
		}
	}
	return true;
}

static bool join_path(char *out, size_t cap, const char *dir, const char *name)
{
	if (!out || cap == 0 || !dir || !name) return false;
	int n = snprintf(out, cap, "%s/%s", dir, name);
	return n >= 0 && (size_t)n < cap;
}

static bool run_in_dir(const char *dir, char *const argv[])
{
	pid_t pid = fork();
	if (pid < 0) return false;
	if (pid == 0) {
		if (dir && chdir(dir) != 0) _exit(126);
		int devnull = open("/dev/null", O_RDWR);
		if (devnull >= 0) {
			dup2(devnull, STDIN_FILENO);
			dup2(devnull, STDOUT_FILENO);
			dup2(devnull, STDERR_FILENO);
			if (devnull > STDERR_FILENO) close(devnull);
		}
		execvp(argv[0], argv);
		_exit(127);
	}
	int status = 0;
	if (waitpid(pid, &status, 0) < 0) return false;
	return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static bool write_math_document(const char *path, const ExportMathCache *cache)
{
	FILE *f = fopen(path, "w");
	if (!f) return false;
	fputs("\\documentclass{article}\n"
		  "\\usepackage{amsmath,amssymb,amsfonts}\n"
		  "\\usepackage[active,tightpage,dvips]{preview}\n"
		  "\\setlength{\\PreviewBorder}{1pt}\n"
		  "\\pagestyle{empty}\n"
		  "\\begin{document}\n", f);
	for (size_t i = 0; i < cache->count; ++i) {
		const ExportMathItem *it = &cache->items[i];
		fputs("\\begin{preview}\n", f);
		if (it->display) {
			fputs("\\[\n", f);
			fwrite(it->tex, 1, strlen(it->tex), f);
			fputs("\n\\]\n", f);
		} else {
			fputs("$\n", f);
			fwrite(it->tex, 1, strlen(it->tex), f);
			fputs("\n$\n", f);
		}
		fputs("\\end{preview}\n", f);
	}
	fputs("\\end{document}\n", f);
	return fclose(f) == 0;
}

static bool png_looks_valid(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	unsigned char mag[8];
	size_t n = fread(mag, 1, 8, f);
	fclose(f);
	static const unsigned char png_sig[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
	return n == 8 && memcmp(mag, png_sig, 8) == 0;
}

static void cache_clear_tmp(ExportMathCache *cache)
{
	if (!cache || !cache->tmp_dir[0]) return;
	char path[PATH_MAX];
	if (join_path(path, sizeof(path), cache->tmp_dir, "math.tex")) unlink(path);
	if (join_path(path, sizeof(path), cache->tmp_dir, "math.dvi")) unlink(path);
	if (join_path(path, sizeof(path), cache->tmp_dir, "math.log")) unlink(path);
	if (join_path(path, sizeof(path), cache->tmp_dir, "math.aux")) unlink(path);
	for (size_t i = 0; i < cache->count; ++i) {
		char png_name[32];
		if (cache->items[i].disk_path[0]) unlink(cache->items[i].disk_path);
		snprintf(png_name, sizeof(png_name), "math%03zu.png", i + 1);
		if (join_path(path, sizeof(path), cache->tmp_dir, png_name)) unlink(path);
		snprintf(png_name, sizeof(png_name), "one%03zu.png", i + 1);
		if (join_path(path, sizeof(path), cache->tmp_dir, png_name)) unlink(path);
		snprintf(png_name, sizeof(png_name), "one%03zu1.png", i + 1);
		if (join_path(path, sizeof(path), cache->tmp_dir, png_name)) unlink(path);
	}
	rmdir(cache->tmp_dir);
	cache->tmp_dir[0] = '\0';
}

void export_math_cache_init(ExportMathCache *cache)
{
	if (!cache) return;
	memset(cache, 0, sizeof(*cache));
}

void export_math_cache_free(ExportMathCache *cache)
{
	if (!cache) return;
	cache_clear_tmp(cache);
	for (size_t i = 0; i < cache->count; ++i) {
		free(cache->items[i].tex);
	}
	free(cache->items);
	memset(cache, 0, sizeof(*cache));
}

size_t export_math_cache_add(ExportMathCache *cache, const char *tex, size_t len, bool display)
{
	if (!cache || !tex) return (size_t)-1;
	while (len > 0 && isspace((unsigned char)tex[0])) {
		tex++;
		len--;
	}
	while (len > 0 && isspace((unsigned char)tex[len - 1])) len--;
	if (len == 0 || len > EXPORT_MATH_MAX_TEX) return (size_t)-1;

	for (size_t i = 0; i < cache->count; ++i) {
		if (cache->items[i].display == display &&
			strlen(cache->items[i].tex) == len &&
			memcmp(cache->items[i].tex, tex, len) == 0) {
			return i;
		}
	}

	if (cache->count >= cache->cap) {
		size_t ncap = cache->cap == 0 ? 8 : cache->cap * 2;
		ExportMathItem *ni = (ExportMathItem *)realloc(cache->items, ncap * sizeof(ExportMathItem));
		if (!ni) return (size_t)-1;
		cache->items = ni;
		cache->cap = ncap;
	}

	char *copy = (char *)malloc(len + 1);
	if (!copy) return (size_t)-1;
	memcpy(copy, tex, len);
	copy[len] = '\0';

	ExportMathItem *it = &cache->items[cache->count];
	memset(it, 0, sizeof(*it));
	it->tex = copy;
	it->display = display;
	return cache->count++;
}

const ExportMathItem *export_math_cache_find(const ExportMathCache *cache,
											 const char *tex, size_t len, bool display)
{
	if (!cache || !tex) return NULL;
	while (len > 0 && isspace((unsigned char)tex[0])) {
		tex++;
		len--;
	}
	while (len > 0 && isspace((unsigned char)tex[len - 1])) len--;
	for (size_t i = 0; i < cache->count; ++i) {
		if (cache->items[i].display == display &&
			strlen(cache->items[i].tex) == len &&
			memcmp(cache->items[i].tex, tex, len) == 0) {
			return &cache->items[i];
		}
	}
	return NULL;
}

bool export_math_tools_available(void)
{
	return cmd_on_path("latex") && cmd_on_path("dvipng");
}

bool export_math_missing_tools(char *buf, size_t cap)
{
	bool have_latex = cmd_on_path("latex");
	bool have_dvipng = cmd_on_path("dvipng");
	if (have_latex && have_dvipng) {
		if (buf && cap > 0) buf[0] = '\0';
		return false;
	}
	if (buf && cap > 0) {
		if (!have_latex && !have_dvipng) {
			snprintf(buf, cap, "latex and dvipng are not installed");
		} else if (!have_latex) {
			snprintf(buf, cap, "latex is not installed");
		} else {
			snprintf(buf, cap, "dvipng is not installed");
		}
	}
	return true;
}

bool export_math_cache_render(ExportMathCache *cache)
{
	if (!cache) return false;
	cache->attempted = true;
	if (cache->count == 0) return true;

	cache->tools_ok = export_math_tools_available();
	if (!cache->tools_ok) return false;

	char tmpl[] = "/tmp/mde-math-XXXXXX";
	if (!mkdtemp(tmpl)) return false;
	snprintf(cache->tmp_dir, sizeof(cache->tmp_dir), "%s", tmpl);

	char tex_path[PATH_MAX];
	if (!join_path(tex_path, sizeof(tex_path), cache->tmp_dir, "math.tex")) return false;

	/* Drop unsafe fragments so one bad formula cannot poison the batch. */
	ExportMathCache safe;
	export_math_cache_init(&safe);
	size_t *map = (size_t *)malloc(cache->count * sizeof(size_t));
	if (!map) return false;
	for (size_t i = 0; i < cache->count; ++i) {
		map[i] = (size_t)-1;
		if (!math_source_is_safe(cache->items[i].tex, strlen(cache->items[i].tex))) continue;
		size_t idx = export_math_cache_add(&safe, cache->items[i].tex,
										   strlen(cache->items[i].tex),
										   cache->items[i].display);
		map[i] = idx;
	}

	bool batch_ok = false;
	if (safe.count > 0 && write_math_document(tex_path, &safe)) {
		char arg_latex[] = "latex";
		char arg_noshell[] = "-no-shell-escape";
		char arg_interact[] = "-interaction=nonstopmode";
		char arg_halt[] = "-halt-on-error";
		char arg_tex[] = "math.tex";
		char *latex_argv[] = {
			arg_latex, arg_noshell, arg_interact, arg_halt, arg_tex, NULL
		};
		char arg_dvipng[] = "dvipng";
		char arg_T[] = "-T";
		char arg_tight[] = "tight";
		char arg_D[] = "-D";
		char arg_dpi[] = "144";
		char arg_bg[] = "-bg";
		char arg_trans[] = "Transparent";
		char arg_o[] = "-o";
		char arg_pat[] = "math%03d.png";
		char arg_dvi[] = "math.dvi";
		char *dvipng_argv[] = {
			arg_dvipng, arg_T, arg_tight, arg_D, arg_dpi, arg_bg, arg_trans,
			arg_o, arg_pat, arg_dvi, NULL
		};
		if (run_in_dir(cache->tmp_dir, latex_argv) &&
			run_in_dir(cache->tmp_dir, dvipng_argv)) {
			batch_ok = true;
		}
	}

	if (batch_ok) {
		for (size_t i = 0; i < cache->count; ++i) {
			if (map[i] == (size_t)-1) continue;
			char src[PATH_MAX];
			char png_name[32];
			snprintf(png_name, sizeof(png_name), "math%03zu.png", map[i] + 1);
			if (!join_path(src, sizeof(src), cache->tmp_dir, png_name)) continue;
			if (!png_looks_valid(src)) continue;
			snprintf(cache->items[i].disk_path, sizeof(cache->items[i].disk_path), "%s", src);
			cache->items[i].rendered = true;
		}
	} else if (safe.count > 0) {
		/* Fall back to one formula per latex run so a single error is isolated. */
		for (size_t i = 0; i < cache->count; ++i) {
			if (map[i] == (size_t)-1) continue;
			ExportMathCache one;
			export_math_cache_init(&one);
			if (export_math_cache_add(&one, cache->items[i].tex,
						  strlen(cache->items[i].tex),
						  cache->items[i].display) == (size_t)-1) {
				export_math_cache_free(&one);
				continue;
			}
			char one_tex[PATH_MAX];
			if (!join_path(one_tex, sizeof(one_tex), cache->tmp_dir, "math.tex")) {
				export_math_cache_free(&one);
				continue;
			}
			unlink(one_tex);
			char dvi[PATH_MAX];
			if (join_path(dvi, sizeof(dvi), cache->tmp_dir, "math.dvi")) unlink(dvi);
			if (!write_math_document(one_tex, &one)) {
				export_math_cache_free(&one);
				continue;
			}
			char arg_latex[] = "latex";
			char arg_noshell[] = "-no-shell-escape";
			char arg_interact[] = "-interaction=nonstopmode";
			char arg_halt[] = "-halt-on-error";
			char arg_tex[] = "math.tex";
			char *latex_argv[] = {
				arg_latex, arg_noshell, arg_interact, arg_halt, arg_tex, NULL
			};
			char png_name[32];
			snprintf(png_name, sizeof(png_name), "one%03zu.png", i + 1);
			char arg_dvipng[] = "dvipng";
			char arg_T[] = "-T";
			char arg_tight[] = "tight";
			char arg_D[] = "-D";
			char arg_dpi[] = "144";
			char arg_bg[] = "-bg";
			char arg_trans[] = "Transparent";
			char arg_o[] = "-o";
			char arg_dvi[] = "math.dvi";
			char *dvipng_argv[] = {
				arg_dvipng, arg_T, arg_tight, arg_D, arg_dpi, arg_bg, arg_trans,
				arg_o, png_name, arg_dvi, NULL
			};
			bool ok = run_in_dir(cache->tmp_dir, latex_argv) &&
				  run_in_dir(cache->tmp_dir, dvipng_argv);
			export_math_cache_free(&one);
			if (!ok) continue;
			char src[PATH_MAX];
			if (!join_path(src, sizeof(src), cache->tmp_dir, png_name) || !png_looks_valid(src)) {
				/* dvipng may emit one0011.png when the DVI has a single page */
				char alt_name[32];
				snprintf(alt_name, sizeof(alt_name), "one%03zu1.png", i + 1);
				if (!join_path(src, sizeof(src), cache->tmp_dir, alt_name) || !png_looks_valid(src)) {
					continue;
				}
			}
			snprintf(cache->items[i].disk_path, sizeof(cache->items[i].disk_path), "%s", src);
			cache->items[i].rendered = true;
		}
	}

	free(map);
	export_math_cache_free(&safe);
	return true;
}
