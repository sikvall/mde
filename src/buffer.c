/**
 * @file buffer.c
 * @brief Implementation of line-based text buffer with UTF-8 editing and undo history.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "buffer.h"
#include "utf8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <limits.h>
#include <sys/stat.h>

static const char EMPTY_STR[] = "";

/**
 * @brief Store stat metadata from st into buf's on-disk snapshot fields.
 */
static void buffer_record_disk_stat(Buffer *buf, const struct stat *st)
{
	if (!buf || !st) return;
	buf->has_disk_stat = true;
#if defined(__APPLE__)
	buf->disk_mtime_sec = (int64_t)st->st_mtimespec.tv_sec;
	buf->disk_mtime_nsec = (int64_t)st->st_mtimespec.tv_nsec;
#else
	buf->disk_mtime_sec = (int64_t)st->st_mtim.tv_sec;
	buf->disk_mtime_nsec = (int64_t)st->st_mtim.tv_nsec;
#endif
	buf->disk_size = (int64_t)st->st_size;
	buf->disk_ino = (uint64_t)st->st_ino;
	buf->disk_dev = (uint64_t)st->st_dev;
}

/** @brief Refresh recorded on-disk metadata for buf->file_path. */
void buffer_refresh_disk_stat(Buffer *buf)
{
	if (!buf) return;
	if (!buf->file_path || !buf->file_path[0]) {
		buf->has_disk_stat = false;
		return;
	}
	struct stat st;
	if (stat(buf->file_path, &st) == 0 && S_ISREG(st.st_mode)) {
		buffer_record_disk_stat(buf, &st);
	} else {
		buf->has_disk_stat = false;
	}
}

/** @brief Return true if buf->file_path exists on disk and changed since last load/save. */
bool buffer_file_changed_on_disk(const Buffer *buf)
{
	if (!buf || !buf->file_path || !buf->file_path[0]) return false;

	struct stat st;
	if (stat(buf->file_path, &st) != 0 || !S_ISREG(st.st_mode)) {
		return false;
	}
	if (!buf->has_disk_stat) {
		return true;
	}

#if defined(__APPLE__)
	int64_t mtime_sec = (int64_t)st.st_mtimespec.tv_sec;
	int64_t mtime_nsec = (int64_t)st.st_mtimespec.tv_nsec;
#else
	int64_t mtime_sec = (int64_t)st.st_mtim.tv_sec;
	int64_t mtime_nsec = (int64_t)st.st_mtim.tv_nsec;
#endif

	return (mtime_sec != buf->disk_mtime_sec ||
		mtime_nsec != buf->disk_mtime_nsec ||
		(int64_t)st.st_size != buf->disk_size ||
		(uint64_t)st.st_ino != buf->disk_ino ||
		(uint64_t)st.st_dev != buf->disk_dev);
}

/**
 * @brief Initialize an individual Line structure with small default capacity.
 */
static bool line_init(Line *line)
{
	line->cap = 16;
	line->chars = (char *)malloc(line->cap);
	if (!line->chars) return false;
	line->chars[0] = '\0';
	line->len = 0;
	return true;
}

/**
 * @brief Free heap memory used by an individual line's string.
 */
static void line_free(Line *line)
{
	if (line) {
		free(line->chars);
		line->chars = NULL;
		line->len = 0;
		line->cap = 0;
	}
}

/**
 * @brief Ensure line buffer has enough room for needed bytes plus null terminator.
 */
static bool line_reserve(Line *line, size_t needed)
{
	if (needed > SIZE_MAX - 1) return false;
	if (needed + 1 <= line->cap) return true;
	size_t new_cap = line->cap == 0 ? 16 : line->cap;
	while (new_cap < needed + 1) {
		if (new_cap > SIZE_MAX / 2) {
			new_cap = needed + 1;
			break;
		}
		new_cap *= 2;
	}
	char *new_chars = (char *)realloc(line->chars, new_cap);
	if (!new_chars) return false;
	line->chars = new_chars;
	line->cap = new_cap;
	return true;
}

/** @brief Initialize a Buffer with one empty line and empty undo/redo stacks. */
void buffer_init(Buffer *buf)
{
	if (!buf) return;
	buf->lines = (Line *)malloc(sizeof(Line));
	if (buf->lines && line_init(&buf->lines[0])) {
		buf->count = 1;
		buf->cap = 1;
	} else {
		free(buf->lines);
		buf->lines = NULL;
		buf->count = 0;
		buf->cap = 0;
	}
	buf->file_path = NULL;
	buf->is_dirty = false;
	undo_stack_init(&buf->undo_stack);
	undo_stack_init(&buf->redo_stack);
	buf->current_group_id = 1;
	buf->saved_undo_depth = 0;
	buf->saved_depth_valid = true;
	buf->has_crlf_endings = false;
	buf->has_disk_stat = false;
	buf->disk_mtime_sec = 0;
	buf->disk_mtime_nsec = 0;
	buf->disk_size = 0;
	buf->disk_ino = 0;
	buf->disk_dev = 0;
}

/** @brief Release all lines, file path, and undo/redo history owned by buf. */
void buffer_free(Buffer *buf)
{
	if (!buf) return;
	for (size_t i = 0; i < buf->count; ++i) {
		line_free(&buf->lines[i]);
	}
	free(buf->lines);
	buf->lines = NULL;
	buf->count = 0;
	buf->cap = 0;

	free(buf->file_path);
	buf->file_path = NULL;
	buf->has_disk_stat = false;

	undo_stack_free(&buf->undo_stack);
	undo_stack_free(&buf->redo_stack);
}

/** @brief Return the null-terminated text of 0-indexed row (or "" if out of range). */
const char *buffer_line(const Buffer *buf, size_t row)
{
	if (!buf || row >= buf->count || !buf->lines[row].chars) {
		return EMPTY_STR;
	}
	return buf->lines[row].chars;
}

/** @brief Return the byte length of 0-indexed row (or 0 if out of range). */
size_t buffer_line_len(const Buffer *buf, size_t row)
{
	if (!buf || row >= buf->count) return 0;
	return buf->lines[row].len;
}

/** @brief Return the total number of lines currently stored in buf. */
size_t buffer_line_count(const Buffer *buf)
{
	return buf ? buf->count : 0;
}

/**
 * @brief Expand a Line array capacity if needed.
 */
static bool line_array_ensure_cap(Line **lines, size_t *cap, size_t needed)
{
	if (needed <= *cap) return true;
	if (needed > SIZE_MAX / sizeof(Line)) return false;
	size_t new_cap = *cap == 0 ? 16 : *cap;
	while (new_cap < needed) {
		if (new_cap > SIZE_MAX / 2) {
			new_cap = needed;
			break;
		}
		new_cap *= 2;
	}
	Line *new_lines = (Line *)realloc(*lines, new_cap * sizeof(Line));
	if (!new_lines) return false;
	*lines = new_lines;
	*cap = new_cap;
	return true;
}

/**
 * @brief Expand lines array capacity if needed.
 */
static bool buffer_ensure_cap(Buffer *buf, size_t needed)
{
	return line_array_ensure_cap(&buf->lines, &buf->cap, needed);
}

/** @brief Load a UTF-8 file from disk into buf, stripping CRLF and resetting history. */
bool buffer_load(Buffer *buf, const char *file_path)
{
	if (!buf || !file_path || !file_path[0]) return false;

	struct stat st;
	if (stat(file_path, &st) == 0 && S_ISDIR(st.st_mode)) return false;

	FILE *f = fopen(file_path, "rb");
	if (!f) return false;

	struct stat fst;
	bool has_fst = (fstat(fileno(f), &fst) == 0 && S_ISREG(fst.st_mode));

	Line *tmp_lines = NULL;
	size_t tmp_count = 0;
	size_t tmp_cap = 0;
	char *line_buf = NULL;
	size_t line_cap = 0;
	ssize_t read_bytes;
	bool detected_crlf = false;
	bool ok = true;

	while ((read_bytes = getline(&line_buf, &line_cap, f)) != -1) {
		if (read_bytes >= 2 && line_buf[read_bytes - 2] == '\r' && line_buf[read_bytes - 1] == '\n') {
			detected_crlf = true;
		}
		/* Strip trailing \r and \n characters */
		while (read_bytes > 0 && (line_buf[read_bytes - 1] == '\n' || line_buf[read_bytes - 1] == '\r')) {
			line_buf[--read_bytes] = '\0';
		}

		/* Strip leading UTF-8 Byte Order Mark (EF BB BF) on line 0 */
		size_t line_off = 0;
		if (tmp_count == 0 && read_bytes >= 3 &&
			(unsigned char)line_buf[0] == 0xEF &&
			(unsigned char)line_buf[1] == 0xBB &&
			(unsigned char)line_buf[2] == 0xBF) {
			line_off = 3;
		}
		size_t line_len = (size_t)read_bytes - line_off;

		if (line_len == SIZE_MAX ||
			!line_array_ensure_cap(&tmp_lines, &tmp_cap, tmp_count + 1)) {
			ok = false;
			break;
		}

		Line *l = &tmp_lines[tmp_count];
		l->cap = line_len + 1;
		l->chars = (char *)malloc(l->cap);
		if (!l->chars) {
			ok = false;
			break;
		}
		memcpy(l->chars, line_buf + line_off, line_len);
		l->chars[line_len] = '\0';
		l->len = line_len;
		tmp_count++;
	}

	if (ferror(f)) {
		ok = false;
	}
	free(line_buf);
	if (fclose(f) != 0) {
		ok = false;
	}

	/* Ensure at least 1 empty line */
	if (ok && tmp_count == 0) {
		if (!line_array_ensure_cap(&tmp_lines, &tmp_cap, 1) || !line_init(&tmp_lines[0])) {
			ok = false;
		} else {
			tmp_count = 1;
		}
	}

	char *new_path = ok ? strdup(file_path) : NULL;
	if (ok && !new_path) {
		ok = false;
	}

	if (!ok) {
		for (size_t i = 0; i < tmp_count; ++i) {
			line_free(&tmp_lines[i]);
		}
		free(tmp_lines);
		free(new_path);
		return false;
	}

	for (size_t i = 0; i < buf->count; ++i) {
		line_free(&buf->lines[i]);
	}
	free(buf->lines);
	buf->lines = tmp_lines;
	buf->count = tmp_count;
	buf->cap = tmp_cap;

	free(buf->file_path);
	buf->file_path = new_path;
	buf->is_dirty = false;
	undo_stack_clear(&buf->undo_stack);
	undo_stack_clear(&buf->redo_stack);
	buf->saved_undo_depth = 0;
	buf->saved_depth_valid = true;
	buf->has_crlf_endings = detected_crlf;
	if (has_fst) {
		buffer_record_disk_stat(buf, &fst);
	} else {
		buf->has_disk_stat = false;
	}
	return true;
}

/**
 * @brief Record a buffer mutation in dirty/saved-depth tracking before clearing redo.
 *
 * If the user undid past the last saved depth and then made a new edit, the
 * saved point is no longer reachable via undo/redo so saved_depth_valid becomes false.
 */
static void buffer_record_mutation(Buffer *buf)
{
	if (!buf) return;
	if (buf->saved_depth_valid && buf->undo_stack.count > 0 &&
		(buf->undo_stack.count - 1) < buf->saved_undo_depth) {
		buf->saved_depth_valid = false;
	}
	undo_stack_clear(&buf->redo_stack);
	buf->is_dirty = true;
}

/**
 * @brief Resolve the real target path for atomic saving when path is a symlink.
 */
static bool resolve_save_target(const char *path, char *out_target, size_t cap)
{
	if (!path || !out_target || cap == 0) return false;
	struct stat lst;
	if (lstat(path, &lst) == 0 && S_ISLNK(lst.st_mode)) {
		char resolved[PATH_MAX];
		if (realpath(path, resolved)) {
			int n = snprintf(out_target, cap, "%s", resolved);
			return (n > 0 && (size_t)n < cap);
		}
		/* Dangling symlink: resolve relative link target against symlink's parent directory */
		char link_buf[PATH_MAX];
		ssize_t n = readlink(path, link_buf, sizeof(link_buf) - 1);
		if (n > 0) {
			link_buf[n] = '\0';
			if (link_buf[0] == '/') {
				int pn = snprintf(out_target, cap, "%s", link_buf);
				return (pn > 0 && (size_t)pn < cap);
			}
			const char *slash = strrchr(path, '/');
			if (slash) {
				size_t dlen = (size_t)(slash - path);
				if (dlen + 1 + (size_t)n < cap) {
					memcpy(out_target, path, dlen);
					out_target[dlen] = '/';
					memcpy(out_target + dlen + 1, link_buf, (size_t)n + 1);
					return true;
				}
				return false;
			}
			int pn = snprintf(out_target, cap, "%s", link_buf);
			return (pn > 0 && (size_t)pn < cap);
		}
	}
	int pn = snprintf(out_target, cap, "%s", path);
	return (pn > 0 && (size_t)pn < cap);
}

/** @brief Write all lines of buf to an open stream preserving CRLF/LF and trailing lines. */
bool buffer_write_stream(const Buffer *buf, FILE *f)
{
	if (!buf || !f) return false;
	const char *eol = buf->has_crlf_endings ? "\r\n" : "\n";
	size_t eol_len = buf->has_crlf_endings ? 2 : 1;

	for (size_t i = 0; i < buf->count; ++i) {
		const char *txt = buffer_line(buf, i);
		size_t len = buffer_line_len(buf, i);
		if (len > 0 && fwrite(txt, 1, len, f) != len) {
			return false;
		}
		/* Emit EOL for every line except a sole empty line (keeps 0-byte empty files empty). */
		if (buf->count > 1 || len > 0) {
			if (fwrite(eol, 1, eol_len, f) != eol_len) {
				return false;
			}
		}
	}
	return true;
}

/** @brief Atomically write all lines of buf to file_path (resolving symlinks) and clear dirty flag. */
bool buffer_save(Buffer *buf, const char *file_path)
{
	if (!buf) return false;
	const char *path = file_path ? file_path : buf->file_path;
	if (!path || !path[0]) return false;

	/* Resolve symlinks so the symlink itself stays intact while its target is replaced atomically */
	char dest_path[PATH_MAX];
	if (!resolve_save_target(path, dest_path, sizeof(dest_path))) return false;

	/* Preserve existing permissions if destination already exists */
	struct stat st;
	bool had_orig = (stat(dest_path, &st) == 0);
	if (had_orig && S_ISDIR(st.st_mode)) return false;
	mode_t target_mode = had_orig ? (st.st_mode & 07777) : 0644;
	if (!had_orig) {
		mode_t um = umask(0);
		umask(um);
		target_mode = (mode_t)(0666 & ~um);
	}

	/* Create sibling temp file in the same directory so rename() is atomic on the same filesystem */
	char tmp_path[PATH_MAX + 32];
	const char *slash = strrchr(dest_path, '/');
	int tn;
	if (slash) {
		size_t dir_len = (size_t)(slash - dest_path);
		if (dir_len == 0) {
			tn = snprintf(tmp_path, sizeof(tmp_path), "/.mde_tmp_XXXXXX");
		} else {
			if (dir_len > (size_t)INT_MAX) return false;
			tn = snprintf(tmp_path, sizeof(tmp_path), "%.*s/.mde_tmp_XXXXXX", (int)dir_len, dest_path);
		}
	} else {
		tn = snprintf(tmp_path, sizeof(tmp_path), ".mde_tmp_XXXXXX");
	}
	if (tn < 0 || (size_t)tn >= sizeof(tmp_path)) return false;

	int fd = mkstemp(tmp_path);
	if (fd < 0) return false;
	(void)fchmod(fd, target_mode);

	FILE *f = fdopen(fd, "wb");
	if (!f) {
		close(fd);
		unlink(tmp_path);
		return false;
	}

	bool write_ok = buffer_write_stream(buf, f);

	if (write_ok && fflush(f) != 0) {
		write_ok = false;
	}
	if (write_ok) {
		(void)fsync(fileno(f));
	}
	if (fclose(f) != 0) {
		write_ok = false;
	}

	if (!write_ok) {
		unlink(tmp_path);
		return false;
	}

	if (rename(tmp_path, dest_path) != 0) {
		unlink(tmp_path);
		return false;
	}

	if (file_path && (!buf->file_path || strcmp(buf->file_path, file_path) != 0)) {
		char *new_path = strdup(file_path);
		if (!new_path) return false;
		free(buf->file_path);
		buf->file_path = new_path;
	}
	buf->is_dirty = false;
	buf->saved_undo_depth = buf->undo_stack.count;
	buf->saved_depth_valid = true;
	buffer_refresh_disk_stat(buf);
	return true;
}

/** @brief Allocate and return the next monotonically increasing undo group ID. */
uint64_t buffer_next_group(Buffer *buf)
{
	if (!buf) return 1;
	return ++buf->current_group_id;
}

/** @brief Insert len bytes of str at (row, col) and record an undo entry. */
bool buffer_insert_string(Buffer *buf, size_t row, size_t col,
						  const char *str, size_t len, uint64_t group)
{
	if (!buf || !str || len == 0 || buf->count == 0) return false;
	if (row >= buf->count) row = buf->count - 1;

	Line *l = &buf->lines[row];
	if (col > l->len) col = l->len;
	if (l->len > SIZE_MAX - len) return false;

	if (!line_reserve(l, l->len + len)) return false;
	if (!undo_stack_push(&buf->undo_stack, ACTION_INSERT_TEXT, row, col, str, len, group)) {
		return false;
	}

	memmove(l->chars + col + len, l->chars + col, l->len - col);
	memcpy(l->chars + col, str, len);
	l->len += len;
	l->chars[l->len] = '\0';

	buffer_record_mutation(buf);
	return true;
}

/** @brief Delete byte_len bytes starting at (row, col) and record an undo entry. */
bool buffer_delete_range(Buffer *buf, size_t row, size_t col,
						 size_t byte_len, uint64_t group)
{
	if (!buf || row >= buf->count || byte_len == 0) return false;

	Line *l = &buf->lines[row];
	if (col >= l->len) return false;

	if (byte_len > l->len - col) {
		byte_len = l->len - col;
	}

	if (!undo_stack_push(&buf->undo_stack, ACTION_DELETE_TEXT, row, col, l->chars + col, byte_len, group)) {
		return false;
	}
	buffer_record_mutation(buf);

	memmove(l->chars + col, l->chars + col + byte_len, l->len - (col + byte_len));
	l->len -= byte_len;
	l->chars[l->len] = '\0';

	return true;
}

/** @brief Split line row into two lines at byte offset col and record an undo entry. */
bool buffer_split_line(Buffer *buf, size_t row, size_t col, uint64_t group)
{
	if (!buf || buf->count == 0) return false;
	if (row >= buf->count) row = buf->count - 1;

	Line *cur = &buf->lines[row];
	if (col > cur->len) col = cur->len;

	size_t remainder_len = cur->len - col;
	if (remainder_len > SIZE_MAX - 16) return false;
	char *remainder = NULL;
	if (remainder_len > 0) {
		remainder = (char *)malloc(remainder_len + 1);
		if (!remainder) return false;
		memcpy(remainder, cur->chars + col, remainder_len);
		remainder[remainder_len] = '\0';
	}

	size_t next_cap = remainder_len + 16;
	char *next_chars = (char *)malloc(next_cap);
	if (!next_chars) {
		free(remainder);
		return false;
	}

	if (!buffer_ensure_cap(buf, buf->count + 1) ||
		!undo_stack_push(&buf->undo_stack, ACTION_SPLIT_LINE, row, col, NULL, 0, group)) {
		free(next_chars);
		free(remainder);
		return false;
	}

	cur = &buf->lines[row];
	cur->len = col;
	cur->chars[col] = '\0';

	size_t lines_to_shift = buf->count - (row + 1);
	if (lines_to_shift > 0) {
		memmove(&buf->lines[row + 2], &buf->lines[row + 1], lines_to_shift * sizeof(Line));
	}
	buf->count++;

	Line *next_line = &buf->lines[row + 1];
	next_line->cap = next_cap;
	next_line->chars = next_chars;

	if (remainder && remainder_len > 0) {
		memcpy(next_line->chars, remainder, remainder_len);
	}
	next_line->chars[remainder_len] = '\0';
	next_line->len = remainder_len;
	free(remainder);

	buffer_record_mutation(buf);
	return true;
}

/** @brief Concatenate line row + 1 onto the end of line row and record an undo entry. */
bool buffer_join_lines(Buffer *buf, size_t row, uint64_t group)
{
	if (!buf || row + 1 >= buf->count) return false;

	Line *cur = &buf->lines[row];
	Line *next = &buf->lines[row + 1];
	size_t split_col = cur->len;
	if (cur->len > SIZE_MAX - next->len) return false;

	if (!line_reserve(cur, cur->len + next->len)) return false;
	if (!undo_stack_push(&buf->undo_stack, ACTION_JOIN_LINE, row, split_col, NULL, 0, group)) {
		return false;
	}

	memcpy(cur->chars + cur->len, next->chars, next->len);
	cur->len += next->len;
	cur->chars[cur->len] = '\0';

	line_free(next);
	size_t lines_to_shift = buf->count - (row + 2);
	if (lines_to_shift > 0) {
		memmove(&buf->lines[row + 1], &buf->lines[row + 2], lines_to_shift * sizeof(Line));
	}
	buf->count--;

	buffer_record_mutation(buf);
	return true;
}

/** @brief Replace the entire contents of line row with new_str as part of group. */
bool buffer_replace_line(Buffer *buf, size_t row, const char *new_str,
						 size_t new_len, uint64_t group)
{
	if (!buf || row >= buf->count || !new_str) return false;
	Line *l = &buf->lines[row];
	if (l->len == new_len && memcmp(l->chars, new_str, new_len) == 0) {
		return true;
	}
	if (new_len > 0 && !line_reserve(l, new_len)) {
		return false;
	}
	if (l->len > 0) {
		if (!buffer_delete_range(buf, row, 0, l->len, group)) {
			return false;
		}
	}
	if (new_len > 0) {
		if (!buffer_insert_string(buf, row, 0, new_str, new_len, group)) {
			return false;
		}
	}
	return true;
}

/** @brief Delete the UTF-8 character before (*row, *col), or join with the previous line. */
bool buffer_backspace(Buffer *buf, size_t *row, size_t *col, uint64_t group)
{
	if (!buf || !row || !col || buf->count == 0) return false;
	if (*row >= buf->count) *row = buf->count - 1;

	Line *l = &buf->lines[*row];
	if (*col > 0) {
		size_t prev = utf8_prev_char(l->chars, *col);
		size_t byte_len = *col - prev;
		if (!buffer_delete_range(buf, *row, prev, byte_len, group)) {
			return false;
		}
		*col = prev;
		return true;
	} else if (*row > 0) {
		size_t prev_len = buf->lines[*row - 1].len;
		if (!buffer_join_lines(buf, *row - 1, group)) {
			return false;
		}
		*row -= 1;
		*col = prev_len;
		return true;
	}
	return false;
}

/** @brief Delete the UTF-8 character at (row, col), or join with the following line. */
bool buffer_delete(Buffer *buf, size_t row, size_t col, uint64_t group)
{
	if (!buf || row >= buf->count) return false;

	Line *l = &buf->lines[row];
	if (col < l->len) {
		size_t next = utf8_next_char(l->chars, col, l->len);
		return buffer_delete_range(buf, row, col, next - col, group);
	} else if (row + 1 < buf->count) {
		return buffer_join_lines(buf, row, group);
	}
	return false;
}

static bool raw_insert_text(Buffer *buf, size_t row, size_t col,
							const char *text, size_t text_len,
							size_t *out_row, size_t *out_col)
{
	if (row >= buf->count) return false;
	Line *l = &buf->lines[row];
	size_t c = col <= l->len ? col : l->len;
	if (text_len > 0 && !text) return false;
	if (l->len > SIZE_MAX - text_len) return false;
	if (!line_reserve(l, l->len + text_len)) return false;

	if (text_len > 0) {
		memmove(l->chars + c + text_len, l->chars + c, l->len - c);
		memcpy(l->chars + c, text, text_len);
		l->len += text_len;
		l->chars[l->len] = '\0';
	}
	*out_row = row;
	*out_col = c + text_len;
	return true;
}

static bool raw_delete_text(Buffer *buf, size_t row, size_t col, size_t text_len,
							size_t *out_row, size_t *out_col)
{
	if (row >= buf->count) return false;
	Line *l = &buf->lines[row];
	size_t c = col <= l->len ? col : l->len;
	size_t del_len = text_len;
	if (del_len > l->len - c) del_len = l->len - c;
	if (del_len > 0) {
		memmove(l->chars + c, l->chars + c + del_len, l->len - (c + del_len));
		l->len -= del_len;
		l->chars[l->len] = '\0';
	}
	*out_row = row;
	*out_col = c;
	return true;
}

static bool raw_join_line(Buffer *buf, size_t row, size_t col_hint,
						  size_t *out_row, size_t *out_col)
{
	if (row + 1 >= buf->count) return false;
	Line *cur = &buf->lines[row];
	Line *next = &buf->lines[row + 1];
	if (cur->len > SIZE_MAX - next->len) return false;
	if (!line_reserve(cur, cur->len + next->len)) return false;

	memcpy(cur->chars + cur->len, next->chars, next->len);
	cur->len += next->len;
	cur->chars[cur->len] = '\0';
	line_free(next);
	size_t lines_to_shift = buf->count - (row + 2);
	if (lines_to_shift > 0) {
		memmove(&buf->lines[row + 1], &buf->lines[row + 2],
				lines_to_shift * sizeof(Line));
	}
	buf->count--;
	*out_row = row;
	*out_col = col_hint;
	return true;
}

static bool raw_split_line(Buffer *buf, size_t row, size_t col,
						   bool advance_cursor, size_t *out_row, size_t *out_col)
{
	if (row >= buf->count) return false;
	Line *cur = &buf->lines[row];
	size_t c = col <= cur->len ? col : cur->len;
	size_t rem = cur->len - c;
	if (rem > SIZE_MAX - 16) return false;

	char *rem_buf = NULL;
	if (rem > 0) {
		rem_buf = (char *)malloc(rem + 1);
		if (!rem_buf) return false;
		memcpy(rem_buf, cur->chars + c, rem);
		rem_buf[rem] = '\0';
	}

	size_t next_cap = rem + 16;
	char *next_chars = (char *)malloc(next_cap);
	if (!next_chars || !buffer_ensure_cap(buf, buf->count + 1)) {
		free(next_chars);
		free(rem_buf);
		return false;
	}

	cur = &buf->lines[row];
	cur->len = c;
	cur->chars[c] = '\0';

	size_t lines_to_shift = buf->count - (row + 1);
	if (lines_to_shift > 0) {
		memmove(&buf->lines[row + 2], &buf->lines[row + 1],
				lines_to_shift * sizeof(Line));
	}
	buf->count++;

	Line *next_l = &buf->lines[row + 1];
	next_l->cap = next_cap;
	next_l->chars = next_chars;
	if (rem_buf && rem > 0) {
		memcpy(next_l->chars, rem_buf, rem);
	}
	next_l->chars[rem] = '\0';
	next_l->len = rem;
	free(rem_buf);

	*out_row = advance_cursor ? row + 1 : row;
	*out_col = advance_cursor ? 0 : c;
	return true;
}

/**
 * @brief Low-level application of an undo/redo action to the buffer lines.
 */
static bool apply_raw_action(Buffer *buf, const UndoAction *act, bool is_undo,
							 size_t *out_row, size_t *out_col)
{
	if (is_undo) {
		switch (act->type) {
			case ACTION_INSERT_TEXT:
				return raw_delete_text(buf, act->row, act->col, act->text_len, out_row, out_col);
			case ACTION_DELETE_TEXT:
				return raw_insert_text(buf, act->row, act->col, act->text, act->text_len, out_row, out_col);
			case ACTION_SPLIT_LINE:
				return raw_join_line(buf, act->row, act->col, out_row, out_col);
			case ACTION_JOIN_LINE:
				return raw_split_line(buf, act->row, act->col, false, out_row, out_col);
			default:
				return true;
		}
	} else {
		switch (act->type) {
			case ACTION_INSERT_TEXT:
				return raw_insert_text(buf, act->row, act->col, act->text, act->text_len, out_row, out_col);
			case ACTION_DELETE_TEXT:
				return raw_delete_text(buf, act->row, act->col, act->text_len, out_row, out_col);
			case ACTION_SPLIT_LINE:
				return raw_split_line(buf, act->row, act->col, true, out_row, out_col);
			case ACTION_JOIN_LINE:
				return raw_join_line(buf, act->row, act->col, out_row, out_col);
			default:
				return true;
		}
	}
}

/** @brief Revert all mutations belonging to the top undo group and push them to redo. */
bool buffer_undo(Buffer *buf, size_t *out_row, size_t *out_col)
{
	if (!buf || undo_stack_is_empty(&buf->undo_stack)) return false;

	UndoAction top;
	undo_stack_peek(&buf->undo_stack, &top);
	uint64_t target_group = top.group_id;
	bool applied = false;

	while (!undo_stack_is_empty(&buf->undo_stack)) {
		undo_stack_peek(&buf->undo_stack, &top);
		if (target_group != 0 && top.group_id != target_group) {
			break;
		}
		UndoAction act;
		undo_stack_pop(&buf->undo_stack, &act);
		if (!apply_raw_action(buf, &act, true, out_row, out_col)) {
			(void)undo_stack_push(&buf->undo_stack, act.type, act.row, act.col,
								  act.text, act.text_len, act.group_id);
			free(act.text);
			break;
		}

		applied = true;
		(void)undo_stack_push(&buf->redo_stack, act.type, act.row, act.col,
							  act.text, act.text_len, act.group_id);
		free(act.text);
	}

	buf->is_dirty = !(buf->saved_depth_valid && buf->undo_stack.count == buf->saved_undo_depth);
	return applied;
}

/** @brief Re-apply all mutations belonging to the top redo group and push them to undo. */
bool buffer_redo(Buffer *buf, size_t *out_row, size_t *out_col)
{
	if (!buf || undo_stack_is_empty(&buf->redo_stack)) return false;

	UndoAction top;
	undo_stack_peek(&buf->redo_stack, &top);
	uint64_t target_group = top.group_id;
	bool applied = false;

	while (!undo_stack_is_empty(&buf->redo_stack)) {
		undo_stack_peek(&buf->redo_stack, &top);
		if (target_group != 0 && top.group_id != target_group) {
			break;
		}
		UndoAction act;
		undo_stack_pop(&buf->redo_stack, &act);
		if (!apply_raw_action(buf, &act, false, out_row, out_col)) {
			(void)undo_stack_push(&buf->redo_stack, act.type, act.row, act.col,
								  act.text, act.text_len, act.group_id);
			free(act.text);
			break;
		}

		applied = true;
		(void)undo_stack_push(&buf->undo_stack, act.type, act.row, act.col,
							  act.text, act.text_len, act.group_id);
		free(act.text);
	}

	buf->is_dirty = !(buf->saved_depth_valid && buf->undo_stack.count == buf->saved_undo_depth);
	return applied;
}

/** @brief Count total Unicode codepoints across all lines in buf. */
size_t buffer_char_count(const Buffer *buf)
{
	if (!buf) return 0;
	size_t total = 0;
	for (size_t i = 0; i < buf->count; ++i) {
		total += utf8_codepoint_count(buf->lines[i].chars, buf->lines[i].len);
	}
	return total;
}

/** @brief Count total whitespace-delimited words across all lines in buf. */
size_t buffer_word_count(const Buffer *buf)
{
	if (!buf) return 0;
	size_t words = 0;
	for (size_t i = 0; i < buf->count; ++i) {
		const char *txt = buf->lines[i].chars;
		size_t len = buf->lines[i].len;
		bool in_word = false;
		for (size_t j = 0; j < len; ++j) {
			if (isspace((unsigned char)txt[j])) {
				in_word = false;
			} else if (!in_word) {
				in_word = true;
				words++;
			}
		}
	}
	return words;
}
