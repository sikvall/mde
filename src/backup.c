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
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>

static bool make_sibling_tmp_path(const char *dest_path, char *out_tmp, size_t cap)
{
	if (!dest_path || !out_tmp || cap == 0) return false;
	const char *slash = strrchr(dest_path, '/');
	int tn;
	if (slash) {
		size_t dir_len = (size_t)(slash - dest_path);
		if (dir_len == 0) {
			tn = snprintf(out_tmp, cap, "/.mde_bak_XXXXXX");
		} else {
			if (dir_len > (size_t)INT_MAX) return false;
			tn = snprintf(out_tmp, cap, "%.*s/.mde_bak_XXXXXX", (int)dir_len, dest_path);
		}
	} else {
		tn = snprintf(out_tmp, cap, ".mde_bak_XXXXXX");
	}
	return (tn > 0 && (size_t)tn < cap);
}

bool backup_create_tilde(const char *file_path)
{
	if (!file_path || !file_path[0]) return false;

	struct stat st;
	if (stat(file_path, &st) != 0 || S_ISDIR(st.st_mode)) return false;

	char backup_path[PATH_MAX];
	int bn = snprintf(backup_path, sizeof(backup_path), "%s~", file_path);
	if (bn < 0 || (size_t)bn >= sizeof(backup_path)) return false;

	struct stat dst_st;
	if (lstat(backup_path, &dst_st) == 0 && (S_ISLNK(dst_st.st_mode) || S_ISDIR(dst_st.st_mode))) {
		return false;
	}

	FILE *src = fopen(file_path, "rb");
	if (!src) return false;

	char tmp_path[PATH_MAX + 32];
	if (!make_sibling_tmp_path(backup_path, tmp_path, sizeof(tmp_path))) {
		fclose(src);
		return false;
	}

	int fd = mkstemp(tmp_path);
	if (fd < 0) {
		fclose(src);
		return false;
	}
	(void)fchmod(fd, st.st_mode & 07777);

	FILE *dst = fdopen(fd, "wb");
	if (!dst) {
		close(fd);
		unlink(tmp_path);
		fclose(src);
		return false;
	}

	bool ok = true;
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), src)) > 0) {
		if (fwrite(buf, 1, n, dst) != n) {
			ok = false;
			break;
		}
	}
	if (ferror(src)) ok = false;
	if (ok && fflush(dst) != 0) ok = false;

	fclose(src);
	if (fclose(dst) != 0) ok = false;

	if (!ok || rename(tmp_path, backup_path) != 0) {
		unlink(tmp_path);
		return false;
	}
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

	struct stat as_st;
	if (lstat(as_path, &as_st) == 0 && (S_ISLNK(as_st.st_mode) || S_ISDIR(as_st.st_mode))) {
		return false;
	}

	mode_t target_mode = 0600;
	struct stat orig_st;
	if (stat(file_path, &orig_st) == 0 && !S_ISDIR(orig_st.st_mode)) {
		target_mode = orig_st.st_mode & 0600;
	}

	char tmp_path[PATH_MAX + 32];
	if (!make_sibling_tmp_path(as_path, tmp_path, sizeof(tmp_path))) return false;

	int fd = mkstemp(tmp_path);
	if (fd < 0) return false;
	(void)fchmod(fd, target_mode);

	FILE *f = fdopen(fd, "wb");
	if (!f) {
		close(fd);
		unlink(tmp_path);
		return false;
	}

	bool ok = buffer_write_stream(buf, f);
	if (ok && fflush(f) != 0) ok = false;
	if (fclose(f) != 0) ok = false;
	if (!ok || rename(tmp_path, as_path) != 0) {
		unlink(tmp_path);
		return false;
	}
	return true;
}

bool backup_remove_autosave(const char *file_path)
{
	if (!file_path || !file_path[0]) return false;
	char as_path[PATH_MAX];
	if (!get_autosave_path(file_path, as_path, sizeof(as_path))) return false;
	if (unlink(as_path) != 0 && errno != ENOENT) return false;
	return true;
}

bool backup_has_autosave(const char *file_path, char *out_as_path, size_t cap)
{
	if (!file_path || !file_path[0]) return false;
	char as_path[PATH_MAX];
	if (!get_autosave_path(file_path, as_path, sizeof(as_path))) return false;

	struct stat as_st;
	if (lstat(as_path, &as_st) != 0 || !S_ISREG(as_st.st_mode)) return false;

	struct stat orig_st;
	if (stat(file_path, &orig_st) == 0) {
		if (as_st.st_mtim.tv_sec < orig_st.st_mtim.tv_sec ||
			(as_st.st_mtim.tv_sec == orig_st.st_mtim.tv_sec &&
			 as_st.st_mtim.tv_nsec < orig_st.st_mtim.tv_nsec)) {
			return false;
		}
	}

	if (out_as_path && cap > 0)
		snprintf(out_as_path, cap, "%s", as_path);
	return true;
}
