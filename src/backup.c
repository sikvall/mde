/**
 * @file backup.c
 * @brief Implementation of Emacs-style backup (~) and autosave (#...#) files.
 */

#define _POSIX_C_SOURCE 200809L
#include "backup.h"
#include "buffer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <sys/stat.h>

bool backup_create_tilde(const char *file_path)
{
	if (!file_path || !file_path[0]) return false;

	struct stat st;
	if (stat(file_path, &st) != 0) return false;

	char backup_path[PATH_MAX];
	int bn = snprintf(backup_path, sizeof(backup_path), "%s~", file_path);
	if (bn < 0 || (size_t)bn >= sizeof(backup_path)) return false;

	FILE *src = fopen(file_path, "rb");
	if (!src) return false;

	FILE *dst = fopen(backup_path, "wb");
	if (!dst) {
		fclose(src);
		return false;
	}

	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), src)) > 0) {
		if (fwrite(buf, 1, n, dst) != n) {
			fclose(src);
			fclose(dst);
			return false;
		}
	}

	fclose(src);
	fclose(dst);
	return true;
}

/**
 * @brief Construct the autosave recovery file path (#filename#) from a target path.
 *
 * @param file_path Source file path.
 * @param out Buffer to receive the generated autosave file path.
 * @param cap Capacity of the output buffer in bytes.
 */
static bool get_autosave_path(const char *file_path, char *out, size_t cap)
{
	if (!file_path || !out || cap == 0) return false;
	const char *slash = strrchr(file_path, '/');
	int n;
	if (slash) {
		size_t dlen = (size_t)(slash - file_path);
		if (dlen > (size_t)INT_MAX) return false;
		n = snprintf(out, cap, "%.*s/#%s#", (int)dlen, file_path, slash + 1);
	} else {
		n = snprintf(out, cap, "#%s#", file_path);
	}
	return (n > 0 && (size_t)n < cap);
}

bool backup_create_autosave(const char *file_path, const void *buf_ptr)
{
	if (!file_path || !file_path[0] || !buf_ptr) return false;
	const Buffer *buf = (const Buffer *)buf_ptr;

	char as_path[PATH_MAX];
	if (!get_autosave_path(file_path, as_path, sizeof(as_path))) return false;

	FILE *f = fopen(as_path, "wb");
	if (!f) return false;

	for (size_t i = 0; i < buf->count; ++i) {
		const char *line = buffer_line(buf, i);
		size_t len = buffer_line_len(buf, i);
		if (len > 0) {
			fwrite(line, 1, len, f);
		}
		if (buf->has_crlf_endings) {
			fputs("\r\n", f);
		} else {
			fputc('\n', f);
		}
	}

	fclose(f);
	return true;
}

bool backup_remove_autosave(const char *file_path)
{
	if (!file_path || !file_path[0]) return false;
	char as_path[PATH_MAX];
	if (!get_autosave_path(file_path, as_path, sizeof(as_path))) return false;
	unlink(as_path);
	return true;
}

bool backup_has_autosave(const char *file_path, char *out_as_path, size_t cap)
{
	if (!file_path || !file_path[0]) return false;
	char as_path[PATH_MAX];
	if (!get_autosave_path(file_path, as_path, sizeof(as_path))) return false;

	struct stat as_st;
	if (stat(as_path, &as_st) != 0 || !S_ISREG(as_st.st_mode)) return false;

	struct stat orig_st;
	if (stat(file_path, &orig_st) == 0 && as_st.st_mtime < orig_st.st_mtime)
		return false;

	if (out_as_path && cap > 0)
		snprintf(out_as_path, cap, "%s", as_path);
	return true;
}
