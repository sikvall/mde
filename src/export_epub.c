/**
 * @file export_epub.c
 * @brief Native EPUB 2 and EPUB 3 e-book exporter using libzip.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "epub.h"
#include "export.h"
#include "export_internal.h"
#include "export_math.h"
#include "markdown.h"
#include "utf8.h"

#include <zip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <stdarg.h>

#define EPUB_MAX_CHAPTERS 256
#define EPUB_MAX_SUBHEADS 64
#define EPUB_MAX_FOOTNOTES 128

/* =========================================================================
 * Dynamic String Buffer Utility
 * ========================================================================= */

typedef struct {
	char *data;
	size_t len;
	size_t cap;
} EpubStrBuf;

static void strbuf_init(EpubStrBuf *sb)
{
	sb->cap = 1024;
	sb->len = 0;
	sb->data = (char *)malloc(sb->cap);
	if (sb->data) sb->data[0] = '\0';
}

static void strbuf_free(EpubStrBuf *sb)
{
	if (sb->data) {
		free(sb->data);
		sb->data = NULL;
	}
	sb->len = 0;
	sb->cap = 0;
}

static bool strbuf_ensure(EpubStrBuf *sb, size_t extra)
{
	if (!sb || !sb->data) return false;
	if (extra > SIZE_MAX - sb->len - 1) return false;
	size_t need = sb->len + extra + 1;
	if (need > sb->cap) {
		size_t min_grow = (need <= SIZE_MAX - 1024) ? (need + 1024) : need;
		size_t doubled = (sb->cap <= SIZE_MAX / 2) ? (sb->cap * 2) : SIZE_MAX;
		size_t new_cap = (doubled > min_grow) ? doubled : min_grow;
		char *n = (char *)realloc(sb->data, new_cap);
		if (!n) return false;
		sb->data = n;
		sb->cap = new_cap;
	}
	return true;
}

static void strbuf_puts(EpubStrBuf *sb, const char *s)
{
	if (!s) return;
	size_t slen = strlen(s);
	if (!strbuf_ensure(sb, slen)) return;
	memcpy(sb->data + sb->len, s, slen);
	sb->len += slen;
	sb->data[sb->len] = '\0';
}

static void strbuf_putc(EpubStrBuf *sb, char c)
{
	if (!strbuf_ensure(sb, 1)) return;
	sb->data[sb->len++] = c;
	sb->data[sb->len] = '\0';
}

static void strbuf_printf(EpubStrBuf *sb, const char *fmt, ...)
{
	char tmp[1024];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
	va_end(ap);

	if (n < 0) return;
	if ((size_t)n < sizeof(tmp)) {
		strbuf_puts(sb, tmp);
	} else {
		if (!strbuf_ensure(sb, (size_t)n)) return;
		va_start(ap, fmt);
		int written = vsnprintf(sb->data + sb->len, sb->cap - sb->len, fmt, ap);
		va_end(ap);
		if (written > 0 && (size_t)written < sb->cap - sb->len) {
			sb->len += (size_t)written;
		}
		sb->data[sb->len] = '\0';
	}
}

static void strbuf_xml_escape(EpubStrBuf *sb, const char *s, size_t len)
{
	if (!s) return;
	for (size_t i = 0; i < len; ++i) {
		switch (s[i]) {
		case '&':  strbuf_puts(sb, "&amp;");  break;
		case '<':  strbuf_puts(sb, "&lt;");   break;
		case '>':  strbuf_puts(sb, "&gt;");   break;
		case '"':  strbuf_puts(sb, "&quot;"); break;
		case '\'': strbuf_puts(sb, "&apos;"); break;
		default:   strbuf_putc(sb, s[i]);     break;
		}
	}
}

static void strbuf_xml_escape_cstr(EpubStrBuf *sb, const char *s)
{
	if (s) strbuf_xml_escape(sb, s, strlen(s));
}

static void strbuf_xml_escape_smart(EpubStrBuf *sb, const char *s, size_t len)
{
	if (!s || len == 0) return;
	char stack_buf[1024];
	char *heap_buf = NULL;
	size_t need = len * 3 + 1;
	char *dst = stack_buf;
	size_t dcap = sizeof(stack_buf);
	if (need > sizeof(stack_buf)) {
		heap_buf = (char *)malloc(need);
		if (heap_buf) {
			dst = heap_buf;
			dcap = need;
		}
	}
	if (dst == stack_buf || heap_buf != NULL) {
		size_t out_len = md_smart_typography(s, len, dst, dcap);
		strbuf_xml_escape(sb, dst, out_len);
	} else {
		strbuf_xml_escape(sb, s, len);
	}
	free(heap_buf);
}

/* =========================================================================
 * Internal EPUB Data Structures
 * ========================================================================= */

typedef struct {
	char title[128];
	char slug[128];
	int level;
} EpubSubhead;

typedef struct {
	char id[64];
	char label[64];
	size_t ref_ch_idx;
	bool has_ref;
	char *text_xhtml;
} EpubFootnote;

typedef struct {
	size_t doc_idx;
	size_t ch_idx;
	char slug[128];
} EpubHeadingTarget;

typedef struct {
	char id[64];
	size_t def_ch_idx;
	size_t ref_ch_idx;
	bool has_ref;
} EpubFootnoteLoc;

typedef struct {
	char id[64];                  /**< e.g., "ch001" */
	char filename[64];            /**< e.g., "ch001.xhtml" */
	char title[256];              /**< Chapter title for TOC */
	char doc_anchor_id[64];       /**< Originating document anchor ID */
	EpubStrBuf body;              /**< XHTML body markup */
	EpubSubhead subheads[EPUB_MAX_SUBHEADS];
	size_t subhead_count;
	EpubFootnote footnotes[EPUB_MAX_FOOTNOTES];
	size_t footnote_count;
} EpubInternalChapter;

typedef struct {
	char id[64];
	char filename[128];
	char disk_path[PATH_MAX];
	char media_type[64];
	bool is_cover;
} EpubBundledImage;

typedef struct {
	EpubVersion version;
	EpubMetadata meta;
	EpubInternalChapter chapters[EPUB_MAX_CHAPTERS];
	size_t chapter_count;
	size_t active_ch_idx;
	size_t *doc_start_ch;
	size_t *doc_start_line;
	ExportRefTable *doc_refs;
	size_t doc_count;
	EpubHeadingTarget *heading_targets;
	size_t heading_target_count;
	size_t heading_target_cap;
	EpubFootnoteLoc *fn_locs;
	size_t fn_loc_count;
	size_t fn_loc_cap;
	EpubBundledImage *images;
	size_t image_count;
	size_t image_cap;
	ExportMathCache math;
	int current_play_order;
	bool has_title_page;          /**< true when YAML front matter requested a title page */
	bool titlepage_author;        /**< true when author came from YAML or CLI */
	bool titlepage_date;          /**< true when date came from YAML or CLI */
} EpubBookContext;

/* =========================================================================
 * Public API Implementations
 * ========================================================================= */

static char g_epub_last_warning[512];

static void epub_set_warning(const char *msg)
{
	if (!msg || !msg[0]) {
		g_epub_last_warning[0] = '\0';
		return;
	}
	snprintf(g_epub_last_warning, sizeof(g_epub_last_warning), "%s", msg);
}

const char *epub_last_warning(void)
{
	return g_epub_last_warning;
}

void epub_options_init(EpubOptions *opts)
{
	if (!opts) return;
	memset(opts, 0, sizeof(*opts));
	opts->version = EPUB_VERSION_3;
	opts->split_h1 = true;
	opts->include_linked = true;
	opts->progress_cb = NULL;
	opts->user_data = NULL;
}

/** @brief Trim whitespace in-place from both ends of a null-terminated string. */
static void trim_whitespace(char *str)
{
	if (!str) return;
	char *p = str;
	while (*p && isspace((unsigned char)*p)) p++;
	if (p != str) memmove(str, p, strlen(p) + 1);
	size_t l = strlen(str);
	while (l > 0 && isspace((unsigned char)str[l - 1])) {
		str[--l] = '\0';
	}
}

/** @brief Strip optional single or double quotes surrounding a string. */
static void unwrap_quotes(char *str)
{
	if (!str) return;
	trim_whitespace(str);
	size_t l = strlen(str);
	if (l >= 2 && ((str[0] == '"' && str[l - 1] == '"') ||
				   (str[0] == '\'' && str[l - 1] == '\''))) {
		memmove(str, str + 1, l - 2);
		str[l - 2] = '\0';
		trim_whitespace(str);
	}
}

bool epub_parse_front_matter(const Buffer *buf, EpubMetadata *meta, size_t *out_body_start_line)
{
	if (out_body_start_line) *out_body_start_line = 0;
	if (!buf || buffer_line_count(buf) == 0 || !meta) return false;

	const char *first_line = buffer_line(buf, 0);
	size_t first_len = buffer_line_len(buf, 0);

	/* Check if line 0 is opening "---" (skipping optional UTF-8 BOM) */
	size_t start = 0;
	if (first_len >= 3 &&
		(unsigned char)first_line[0] == 0xEF &&
		(unsigned char)first_line[1] == 0xBB &&
		(unsigned char)first_line[2] == 0xBF) {
		start = 3;
	}
	while (start < first_len && isspace((unsigned char)first_line[start])) start++;
	if (first_len - start < 3 || strncmp(first_line + start, "---", 3) != 0) {
		return false;
	}
	/* Remainder of line must be whitespace */
	for (size_t i = start + 3; i < first_len; ++i) {
		if (!isspace((unsigned char)first_line[i])) return false;
	}

	size_t total_lines = buffer_line_count(buf);
	size_t end_line = 0;
	bool found_closing = false;

	for (size_t r = 1; r < total_lines; ++r) {
		const char *l = buffer_line(buf, r);
		size_t len = buffer_line_len(buf, r);

		size_t s = 0;
		while (s < len && isspace((unsigned char)l[s])) s++;

		if (len - s >= 3 && (strncmp(l + s, "---", 3) == 0 || strncmp(l + s, "...", 3) == 0)) {
			bool only_dashes = true;
			for (size_t i = s + 3; i < len; ++i) {
				if (!isspace((unsigned char)l[i])) { only_dashes = false; break; }
			}
			if (only_dashes) {
				end_line = r;
				found_closing = true;
				break;
			}
		}

		const char *colon = (const char *)memchr(l, ':', len);
		if (colon) {
			size_t raw_klen = (size_t)(colon - l);
			size_t klen = raw_klen;
			char key[64];
			if (klen >= sizeof(key)) klen = sizeof(key) - 1;
			memcpy(key, l, klen);
			key[klen] = '\0';
			trim_whitespace(key);
			for (char *p = key; *p; ++p) *p = (char)tolower((unsigned char)*p);

			size_t vlen = len - (raw_klen + 1);
			char val[512];
			if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
			memcpy(val, colon + 1, vlen);
			val[vlen] = '\0';
			unwrap_quotes(val);

			if (strcmp(key, "title") == 0) {
				snprintf(meta->title, sizeof(meta->title), "%s", val);
			} else if (strcmp(key, "author") == 0 || strcmp(key, "creator") == 0) {
				snprintf(meta->author, sizeof(meta->author), "%s", val);
			} else if (strcmp(key, "language") == 0 || strcmp(key, "lang") == 0) {
				snprintf(meta->language, sizeof(meta->language), "%s", val);
			} else if (strcmp(key, "date") == 0) {
				snprintf(meta->date, sizeof(meta->date), "%s", val);
			} else if (strcmp(key, "publisher") == 0) {
				snprintf(meta->publisher, sizeof(meta->publisher), "%s", val);
			} else if (strcmp(key, "identifier") == 0 || strcmp(key, "id") == 0 ||
					   strcmp(key, "isbn") == 0 || strcmp(key, "uuid") == 0) {
				snprintf(meta->identifier, sizeof(meta->identifier), "%s", val);
			} else if (strcmp(key, "rights") == 0 || strcmp(key, "copyright") == 0) {
				snprintf(meta->rights, sizeof(meta->rights), "%s", val);
			} else if (strcmp(key, "description") == 0 || strcmp(key, "summary") == 0) {
				snprintf(meta->description, sizeof(meta->description), "%s", val);
			} else if (strcmp(key, "cover") == 0 ||
					   strcmp(key, "cover-image") == 0 ||
					   strcmp(key, "cover_image") == 0 ||
					   strcmp(key, "coverimage") == 0 ||
					   strcmp(key, "cover-picture") == 0 ||
					   strcmp(key, "cover_picture") == 0 ||
					   strcmp(key, "coverpicture") == 0) {
				snprintf(meta->cover_path, sizeof(meta->cover_path), "%s", val);
			} else if (strcmp(key, "css") == 0 || strcmp(key, "stylesheet") == 0) {
				snprintf(meta->css_path, sizeof(meta->css_path), "%s", val);
			}
		}
	}

	if (found_closing) {
		if (out_body_start_line) *out_body_start_line = end_line + 1;
		return true;
	}
	return false;
}

/** @brief Mix 64 bits with SplitMix64 for high-quality UUID fallback entropy. */
static uint64_t splitmix64_next(uint64_t *state)
{
	uint64_t z = (*state += UINT64_C(0x9e3779b97f4a7c15));
	z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
	z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
	return z ^ (z >> 31);
}

/** @brief Generate a valid random UUID v4 string using /dev/urandom with SplitMix64 fallback. */
static void generate_uuid(char *out_uuid, size_t cap)
{
	if (!out_uuid || cap < 46) return;
	unsigned char bytes[16] = {0};
	size_t got = 0;

	int ufd = open("/dev/urandom", O_RDONLY);
	if (ufd >= 0) {
		while (got < sizeof(bytes)) {
			ssize_t r = read(ufd, bytes + got, sizeof(bytes) - got);
			if (r > 0) {
				got += (size_t)r;
			} else if (r < 0 && errno == EINTR) {
				continue;
			} else {
				break;
			}
		}
		close(ufd);
	}

	if (got < sizeof(bytes)) {
		struct timespec rt = {0, 0}, mt = {0, 0};
		clock_gettime(CLOCK_REALTIME, &rt);
		clock_gettime(CLOCK_MONOTONIC, &mt);
		uint64_t seed = ((uint64_t)rt.tv_sec << 32) ^ (uint64_t)rt.tv_nsec ^
						((uint64_t)mt.tv_nsec << 16) ^ (uint64_t)getpid() ^
						(uint64_t)(uintptr_t)out_uuid;
		uint64_t a = splitmix64_next(&seed);
		uint64_t b = splitmix64_next(&seed);
		for (int i = 0; i < 8; ++i) {
			bytes[i] = (unsigned char)((a >> (i * 8)) & 0xFF);
			bytes[i + 8] = (unsigned char)((b >> (i * 8)) & 0xFF);
		}
	}

	bytes[6] = (bytes[6] & 0x0F) | 0x40; /* Version 4 */
	bytes[8] = (bytes[8] & 0x3F) | 0x80; /* Variant 1 */

	snprintf(out_uuid, cap,
			 "urn:uuid:%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
			 bytes[0], bytes[1], bytes[2], bytes[3],
			 bytes[4], bytes[5], bytes[6], bytes[7],
			 bytes[8], bytes[9], bytes[10], bytes[11],
			 bytes[12], bytes[13], bytes[14], bytes[15]);
}

/** @brief Determine media-type string from image file extension. */
static const char *get_image_media_type(const char *path)
{
	const char *dot = strrchr(path, '.');
	if (!dot) return "application/octet-stream";
	if (strcasecmp(dot, ".png") == 0) return "image/png";
	if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0) return "image/jpeg";
	if (strcasecmp(dot, ".gif") == 0) return "image/gif";
	if (strcasecmp(dot, ".svg") == 0) return "image/svg+xml";
	if (strcasecmp(dot, ".webp") == 0) return "image/webp";
	return "application/octet-stream";
}

/* =========================================================================
 * XHTML Chapter Serialization & Markdown Parser
 * ========================================================================= */

typedef enum {
	XHTML_BLK_NONE,
	XHTML_BLK_PARA,
	XHTML_BLK_UL,
	XHTML_BLK_OL,
	XHTML_BLK_TASK,
	XHTML_BLK_QUOTE,
	XHTML_BLK_TABLE,
	XHTML_BLK_DL,
	XHTML_BLK_INDENT
} XhtmlBlockState;

typedef struct {
	XhtmlBlockState blk;
	size_t indent_depth;
	bool indent_p_open;
	bool dd_open;
} XhtmlBlockCtx;

static void close_xhtml_block(EpubStrBuf *sb, XhtmlBlockCtx *bctx)
{
	switch (bctx->blk) {
	case XHTML_BLK_PARA:  strbuf_puts(sb, "</p>\n"); break;
	case XHTML_BLK_UL:
	case XHTML_BLK_TASK:  strbuf_puts(sb, "</ul>\n"); break;
	case XHTML_BLK_OL:    strbuf_puts(sb, "</ol>\n"); break;
	case XHTML_BLK_QUOTE: strbuf_puts(sb, "</blockquote>\n"); break;
	case XHTML_BLK_TABLE: strbuf_puts(sb, "</tbody>\n</table>\n"); break;
	case XHTML_BLK_DL:
		if (bctx->indent_p_open) {
			strbuf_puts(sb, "</p>\n");
			bctx->indent_p_open = false;
		}
		while (bctx->indent_depth > 0) {
			strbuf_puts(sb, "    </div>\n");
			bctx->indent_depth--;
		}
		if (bctx->dd_open) {
			strbuf_puts(sb, "</dd>\n");
			bctx->dd_open = false;
		}
		strbuf_puts(sb, "</dl>\n");
		break;
	case XHTML_BLK_INDENT:
		if (bctx->indent_p_open) {
			strbuf_puts(sb, "</p>\n");
			bctx->indent_p_open = false;
		}
		while (bctx->indent_depth > 0) {
			strbuf_puts(sb, "</div>\n");
			bctx->indent_depth--;
		}
		break;
	case XHTML_BLK_NONE:
	default: break;
	}
	bctx->blk = XHTML_BLK_NONE;
}

/** @brief Record an image reference, returning the bundled relative filename. */
static const char *bundle_image_file(EpubBookContext *ctx, const char *doc_base_dir,
									 const char *raw_url, size_t url_len,
									 bool is_cover)
{
	char url_str[PATH_MAX];
	if (url_len >= sizeof(url_str)) url_len = sizeof(url_str) - 1;
	memcpy(url_str, raw_url, url_len);
	url_str[url_len] = '\0';
	trim_whitespace(url_str);

	/* If already absolute or relative, resolve against doc_base_dir */
	char abs_img[PATH_MAX];
	if (url_str[0] == '/') {
		set_str(abs_img, sizeof(abs_img), url_str);
	} else {
		char combined[PATH_MAX * 2];
		int cn = snprintf(combined, sizeof(combined), "%s/%s", doc_base_dir, url_str);
		if (cn < 0 || (size_t)cn >= sizeof(abs_img)) return NULL;
		set_str(abs_img, sizeof(abs_img), combined);
	}

	struct stat st;
	if (stat(abs_img, &st) != 0 || !S_ISREG(st.st_mode)) {
		return NULL; /* Image file does not exist on disk */
	}

	char canon_img[PATH_MAX];
	if (realpath(abs_img, canon_img)) {
		set_str(abs_img, sizeof(abs_img), canon_img);
	}

	/* Check if already registered (canonicalized path prevents ./img vs img duplicates) */
	for (size_t i = 0; i < ctx->image_count; ++i) {
		if (strcmp(ctx->images[i].disk_path, abs_img) == 0) {
			return ctx->images[i].filename;
		}
	}

	if (ctx->image_count >= ctx->image_cap) {
		size_t ncap = ctx->image_cap == 0 ? 16 : ctx->image_cap * 2;
		EpubBundledImage *ni = (EpubBundledImage *)realloc(ctx->images, ncap * sizeof(EpubBundledImage));
		if (!ni) return NULL;
		ctx->images = ni;
		ctx->image_cap = ncap;
	}

	size_t idx = ctx->image_count++;
	EpubBundledImage *img = &ctx->images[idx];
	memset(img, 0, sizeof(*img));

	char img_id[sizeof(img->id)];
	if (is_cover) {
		snprintf(img_id, sizeof(img_id), "cover-img");
	} else {
		snprintf(img_id, sizeof(img_id), "img_%03zu", idx + 1);
	}
	set_str(img->id, sizeof(img->id), img_id);
	const char *slash = strrchr(abs_img, '/');
	const char *base = slash ? slash + 1 : abs_img;
	const char *ext = strrchr(base, '.');
	snprintf(img->filename, sizeof(img->filename), "images/%s%s", img_id, ext ? ext : ".png");
	snprintf(img->disk_path, sizeof(img->disk_path), "%s", abs_img);
	snprintf(img->media_type, sizeof(img->media_type), "%s", get_image_media_type(abs_img));
	img->is_cover = is_cover;

	return img->filename;
}

static bool epub_record_heading_target(EpubBookContext *ctx, size_t doc_idx,
									   size_t ch_idx, const char *slug)
{
	if (!ctx || !slug || !slug[0]) return true;
	if (ctx->heading_target_count >= ctx->heading_target_cap) {
		size_t new_cap = ctx->heading_target_cap == 0 ? 32 : ctx->heading_target_cap * 2;
		EpubHeadingTarget *nt = (EpubHeadingTarget *)realloc(
			ctx->heading_targets, new_cap * sizeof(EpubHeadingTarget));
		if (!nt) return false;
		ctx->heading_targets = nt;
		ctx->heading_target_cap = new_cap;
	}
	EpubHeadingTarget *ht = &ctx->heading_targets[ctx->heading_target_count++];
	ht->doc_idx = doc_idx;
	ht->ch_idx = ch_idx;
	set_str(ht->slug, sizeof(ht->slug), slug);
	return true;
}

static ssize_t epub_find_heading_ch(const EpubBookContext *ctx, size_t doc_idx, const char *slug)
{
	if (!ctx || !slug || !slug[0]) return -1;
	for (size_t i = 0; i < ctx->heading_target_count; ++i) {
		if (ctx->heading_targets[i].doc_idx == doc_idx &&
			strcmp(ctx->heading_targets[i].slug, slug) == 0) {
			return (ssize_t)ctx->heading_targets[i].ch_idx;
		}
	}
	return -1;
}

static EpubFootnoteLoc *epub_get_or_add_fn_loc(EpubBookContext *ctx, const char *id)
{
	if (!ctx || !id || !id[0]) return NULL;
	for (size_t i = 0; i < ctx->fn_loc_count; ++i) {
		if (strcmp(ctx->fn_locs[i].id, id) == 0) {
			return &ctx->fn_locs[i];
		}
	}
	if (ctx->fn_loc_count >= ctx->fn_loc_cap) {
		size_t new_cap = ctx->fn_loc_cap == 0 ? 16 : ctx->fn_loc_cap * 2;
		EpubFootnoteLoc *nf = (EpubFootnoteLoc *)realloc(
			ctx->fn_locs, new_cap * sizeof(EpubFootnoteLoc));
		if (!nf) return NULL;
		ctx->fn_locs = nf;
		ctx->fn_loc_cap = new_cap;
	}
	EpubFootnoteLoc *loc = &ctx->fn_locs[ctx->fn_loc_count++];
	memset(loc, 0, sizeof(*loc));
	set_str(loc->id, sizeof(loc->id), id);
	return loc;
}

static const EpubFootnoteLoc *epub_find_fn_loc(const EpubBookContext *ctx, const char *id)
{
	if (!ctx || !id || !id[0]) return NULL;
	for (size_t i = 0; i < ctx->fn_loc_count; ++i) {
		if (strcmp(ctx->fn_locs[i].id, id) == 0) {
			return &ctx->fn_locs[i];
		}
	}
	return NULL;
}

static void extract_heading_text_slug(const char *raw, const MdParsedLine *pl,
									  char *out_txt, size_t txt_cap,
									  char *out_slug, size_t slug_cap)
{
	size_t hpos = 0;
	for (size_t s = 0; s < pl->span_count; ++s) {
		if (md_is_header_marker(pl->spans[s].type)) continue;
		size_t sl = pl->spans[s].end - pl->spans[s].start;
		if (hpos + sl >= txt_cap - 1) sl = txt_cap - 1 - hpos;
		if (sl > 0) {
			memcpy(out_txt + hpos, raw + pl->spans[s].start, sl);
			hpos += sl;
		}
	}
	out_txt[hpos] = '\0';
	trim_whitespace(out_txt);
	slugify_heading(out_txt, strlen(out_txt), out_slug, slug_cap);
}

static void xhtml_emit_math(EpubBookContext *ctx, EpubStrBuf *sb,
			    const char *tex, size_t len, bool display)
{
	const ExportMathItem *it = export_math_cache_find(&ctx->math, tex, len, display);
	if (it && it->rendered && it->disk_path[0]) {
		const char *bundled = bundle_image_file(ctx, "", it->disk_path, strlen(it->disk_path), false);
		if (bundled) {
			strbuf_puts(sb, display ? "<img class=\"math-display\" src=\""
						: "<img class=\"math-inline\" src=\"");
			strbuf_xml_escape_cstr(sb, bundled);
			strbuf_puts(sb, "\" alt=\"");
			strbuf_xml_escape(sb, it->tex, strlen(it->tex));
			strbuf_puts(sb, "\" />");
			return;
		}
	}

	/* Fallback: keep the original math source if rendering is unavailable. */
	if (display) strbuf_puts(sb, "$$");
	else strbuf_putc(sb, '$');
	strbuf_xml_escape(sb, tex, len);
	if (display) strbuf_puts(sb, "$$");
	else strbuf_putc(sb, '$');
}

static void xhtml_write_spans(EpubBookContext *ctx, EpubStrBuf *sb,
			      const char *raw, const MdParsedLine *pl,
			      size_t start_idx, size_t end_idx,
			      const ExportDocList *docs, size_t doc_idx)
{
	size_t s = start_idx;
	const char *doc_base = docs->nodes[doc_idx].base_dir;
	const ExportRefTable *refs = (ctx->doc_refs && doc_idx < ctx->doc_count)
									 ? &ctx->doc_refs[doc_idx]
									 : NULL;

	int bold = 0, italic = 0, bold_italic = 0, strike = 0;
	while (s < end_idx) {
		MdSpan sp = pl->spans[s];

		if (sp.type == MD_BOLD_MARKER) {
			strbuf_puts(sb, bold > 0 ? "</strong>" : "<strong>");
			bold = bold > 0 ? bold - 1 : bold + 1;
			s++;
			continue;
		}
		if (sp.type == MD_ITALIC_MARKER) {
			strbuf_puts(sb, italic > 0 ? "</em>" : "<em>");
			italic = italic > 0 ? italic - 1 : italic + 1;
			s++;
			continue;
		}
		if (sp.type == MD_BOLD_ITALIC_MARKER) {
			strbuf_puts(sb, bold_italic > 0 ? "</em></strong>" : "<strong><em>");
			bold_italic = bold_italic > 0 ? bold_italic - 1 : bold_italic + 1;
			s++;
			continue;
		}
		if (sp.type == MD_STRIKE_MARKER) {
			strbuf_puts(sb, strike > 0 ? "</del>" : "<del>");
			strike = strike > 0 ? strike - 1 : strike + 1;
			s++;
			continue;
		}

		if (is_skipped_export_marker(sp.type) || sp.type == MD_MATH_MARKER) {
			s++;
			continue;
		}

		if (sp.type == MD_MATH_INLINE || sp.type == MD_MATH_DISPLAY) {
			xhtml_emit_math(ctx, sb, raw + sp.start, sp.end - sp.start,
					sp.type == MD_MATH_DISPLAY);
			s++;
			continue;
		}

		if (sp.type == MD_FOOTNOTE_REF) {
			const char *fn = raw + sp.start + 2;
			size_t fn_len = (sp.end > sp.start + 3) ? (sp.end - sp.start - 3) : 0;
			char fn_label[64];
			if (fn_len >= sizeof(fn_label)) fn_len = sizeof(fn_label) - 1;
			memcpy(fn_label, fn, fn_len);
			fn_label[fn_len] = '\0';

			const EpubFootnoteLoc *loc = epub_find_fn_loc(ctx, fn_label);
			strbuf_puts(sb, "<a href=\"");
			if (loc && loc->def_ch_idx < ctx->chapter_count &&
				loc->def_ch_idx != ctx->active_ch_idx) {
				strbuf_puts(sb, ctx->chapters[loc->def_ch_idx].filename);
			}
			strbuf_puts(sb, "#fn-");
			strbuf_xml_escape_cstr(sb, fn_label);
			strbuf_puts(sb, "\" id=\"fnref-");
			strbuf_xml_escape_cstr(sb, fn_label);
			if (ctx->version == EPUB_VERSION_3) {
				strbuf_puts(sb, "\" class=\"noteref\" epub:type=\"noteref\"><sup>[");
			} else {
				strbuf_puts(sb, "\" class=\"noteref\"><sup>[");
			}
			strbuf_xml_escape_cstr(sb, fn_label);
			strbuf_puts(sb, "]</sup></a>");
			s++;
			continue;
		}

		if (sp.type == MD_AUTO_LINK) {
			const char *url = raw + sp.start;
			size_t ulen = sp.end - sp.start;
			strbuf_puts(sb, "<a href=\"");
			strbuf_xml_escape(sb, url, ulen);
			strbuf_puts(sb, "\">");
			strbuf_xml_escape(sb, url, ulen);
			strbuf_puts(sb, "</a>");
			s++;
			continue;
		}

		if (sp.type == MD_IMAGE_MARKER) {
			const char *alt, *url;
			size_t alt_len, url_len;
			bool is_ref = false;
			s = extract_link_or_image_span_ex(raw, pl, s, end_idx, &alt, &alt_len, &url, &url_len, &is_ref);
			if (is_ref && refs) {
				const char *key = (url_len > 0) ? url : alt;
				size_t key_len = (url_len > 0) ? url_len : alt_len;
				const char *resolved = export_ref_table_lookup(refs, key, key_len);
				if (resolved) {
					url = resolved;
					url_len = strlen(resolved);
				}
			}

			const char *bundled_name = bundle_image_file(ctx, doc_base, url, url_len, false);
			strbuf_puts(sb, "<img src=\"");
			if (bundled_name) {
				strbuf_xml_escape_cstr(sb, bundled_name);
			} else {
				strbuf_xml_escape(sb, url, url_len);
			}
			strbuf_puts(sb, "\" alt=\"");
			strbuf_xml_escape(sb, alt, alt_len);
			strbuf_puts(sb, "\" />");
			continue;
		}

		if (sp.type == MD_LINK_BRACKET && raw[sp.start] == '[') {
			const char *ltext, *url;
			size_t ltext_len, url_len;
			bool is_ref = false;
			s = extract_link_or_image_span_ex(raw, pl, s, end_idx, &ltext, &ltext_len, &url, &url_len, &is_ref);
			if (is_ref && refs) {
				const char *key = (url_len > 0) ? url : ltext;
				size_t key_len = (url_len > 0) ? url_len : ltext_len;
				const char *resolved = export_ref_table_lookup(refs, key, key_len);
				if (resolved) {
					url = resolved;
					url_len = strlen(resolved);
				}
			}

			char frag[128] = {0};
			ssize_t target_idx = find_linked_doc_index(docs, doc_idx, url, url_len, frag, sizeof(frag));

			strbuf_puts(sb, "<a href=\"");
			if (target_idx >= 0) {
				size_t tidx = (size_t)target_idx;
				size_t target_ch = (tidx < ctx->doc_count && ctx->doc_start_ch)
									   ? ctx->doc_start_ch[tidx]
									   : 0;
				char slug[128] = {0};
				if (frag[0]) {
					slugify_heading(frag, strlen(frag), slug, sizeof(slug));
					ssize_t h_ch = epub_find_heading_ch(ctx, tidx, slug);
					if (h_ch >= 0) target_ch = (size_t)h_ch;
				}
				if (target_ch >= ctx->chapter_count) target_ch = 0;

				const char *target_ch_file = ctx->chapters[target_ch].filename;
				if (target_ch != ctx->active_ch_idx) {
					strbuf_puts(sb, target_ch_file);
					if (slug[0]) {
						strbuf_putc(sb, '#');
						strbuf_xml_escape_cstr(sb, slug);
					} else if (target_ch == ctx->doc_start_ch[tidx] &&
							   strcmp(ctx->chapters[target_ch].doc_anchor_id, docs->nodes[tidx].anchor_id) != 0) {
						strbuf_putc(sb, '#');
						strbuf_xml_escape_cstr(sb, docs->nodes[tidx].anchor_id);
					}
				} else {
					if (slug[0]) {
						strbuf_putc(sb, '#');
						strbuf_xml_escape_cstr(sb, slug);
					} else if (tidx > 0) {
						strbuf_putc(sb, '#');
						strbuf_xml_escape_cstr(sb, docs->nodes[tidx].anchor_id);
					} else {
						strbuf_puts(sb, target_ch_file);
					}
				}
			} else if (url_len > 0 && url[0] == '#') {
				/* Same-document anchor (supports cross-chapter split anchors too) */
				char slug[128];
				slugify_heading(url + 1, url_len - 1, slug, sizeof(slug));
				ssize_t h_ch = epub_find_heading_ch(ctx, doc_idx, slug);
				if (h_ch >= 0 && (size_t)h_ch != ctx->active_ch_idx && (size_t)h_ch < ctx->chapter_count) {
					strbuf_puts(sb, ctx->chapters[(size_t)h_ch].filename);
				}
				strbuf_putc(sb, '#');
				strbuf_xml_escape_cstr(sb, slug);
			} else {
				strbuf_xml_escape(sb, url, url_len);
			}
			strbuf_puts(sb, "\">");
			strbuf_xml_escape(sb, ltext, ltext_len);
			strbuf_puts(sb, "</a>");
			continue;
		}

		const char *txt = raw + sp.start;
		size_t tlen = sp.end - sp.start;

		switch (sp.type) {
		case MD_BOLD_TEXT:
		case MD_ITALIC_TEXT:
		case MD_BOLD_ITALIC_TEXT:
		case MD_STRIKE_TEXT:
			strbuf_xml_escape_smart(sb, txt, tlen);
			break;
		case MD_INLINE_CODE_TEXT:
			strbuf_puts(sb, "<code>"); strbuf_xml_escape(sb, txt, tlen); strbuf_puts(sb, "</code>");
			break;
		default:
			strbuf_xml_escape_smart(sb, txt, tlen);
			break;
		}
		s++;
	}
	while (strike-- > 0) strbuf_puts(sb, "</del>");
	while (bold_italic-- > 0) strbuf_puts(sb, "</em></strong>");
	while (italic-- > 0) strbuf_puts(sb, "</em>");
	while (bold-- > 0) strbuf_puts(sb, "</strong>");
}

static void start_new_chapter(EpubBookContext *ctx, const char *title, const char *doc_anchor)
{
	if (ctx->chapter_count >= EPUB_MAX_CHAPTERS) return;
	size_t idx = ctx->chapter_count++;
	EpubInternalChapter *ch = &ctx->chapters[idx];
	memset(ch, 0, sizeof(*ch));

	snprintf(ch->id, sizeof(ch->id), "ch%03zu", idx + 1);
	snprintf(ch->filename, sizeof(ch->filename), "ch%03zu.xhtml", idx + 1);
	snprintf(ch->title, sizeof(ch->title), "%s", title ? title : "Chapter");
	snprintf(ch->doc_anchor_id, sizeof(ch->doc_anchor_id), "%s", doc_anchor ? doc_anchor : "mde-doc-0");
	strbuf_init(&ch->body);
}

static void math_buf_append(char **buf, size_t *len, size_t *cap, const char *s, size_t n)
{
	if (!buf || !len || !cap || !s || n == 0) return;
	if (*len + n + 1 > *cap) {
		size_t ncap = *cap == 0 ? 128 : *cap;
		while (ncap < *len + n + 1) ncap *= 2;
		char *nb = (char *)realloc(*buf, ncap);
		if (!nb) return;
		*buf = nb;
		*cap = ncap;
	}
	memcpy(*buf + *len, s, n);
	*len += n;
	(*buf)[*len] = '\0';
}

/** @brief Collect unique inline and display math fragments from every document. */
static void epub_collect_math(EpubBookContext *ctx, const ExportDocList *docs)
{
	if (!ctx || !docs) return;
	export_math_cache_init(&ctx->math);

	for (size_t d = 0; d < docs->count; ++d) {
		const Buffer *buf = docs->nodes[d].buf;
		size_t nlines = buffer_line_count(buf);
		size_t start = (d < ctx->doc_count && ctx->doc_start_line) ? ctx->doc_start_line[d] : 0;
		MdFenceState fence;
		memset(&fence, 0, sizeof(fence));
		char *block = NULL;
		size_t block_len = 0, block_cap = 0;
		bool in_display = false;

		for (size_t r = start; r < nlines; ++r) {
			const char *raw = buffer_line(buf, r);
			size_t len = buffer_line_len(buf, r);
			MdParsedLine pl;
			md_parse_line_state(raw, len, &fence, &pl);

			if (pl.is_math_block) {
				bool is_marker = (pl.span_count > 0 && pl.spans[0].type == MD_MATH_MARKER);
				if (is_marker && !in_display) {
					in_display = true;
					block_len = 0;
					if (block) block[0] = '\0';
				} else if (is_marker && in_display) {
					export_math_cache_add(&ctx->math, block ? block : "", block_len, true);
					in_display = false;
					block_len = 0;
					if (block) block[0] = '\0';
				} else if (in_display) {
					if (block_len > 0) math_buf_append(&block, &block_len, &block_cap, "\n", 1);
					math_buf_append(&block, &block_len, &block_cap, raw, len);
				}
				md_parsed_line_free(&pl);
				continue;
			}

			for (size_t s = 0; s < pl.span_count; ++s) {
				if (pl.spans[s].type == MD_MATH_INLINE || pl.spans[s].type == MD_MATH_DISPLAY) {
					export_math_cache_add(&ctx->math, raw + pl.spans[s].start,
							      pl.spans[s].end - pl.spans[s].start,
							      pl.spans[s].type == MD_MATH_DISPLAY);
				}
			}
			md_parsed_line_free(&pl);
		}
		if (in_display && block_len > 0) {
			export_math_cache_add(&ctx->math, block, block_len, true);
		}
		free(block);
	}
}

/** @brief Pre-pass registering all chapters, doc start indices, heading targets, and footnote locations. */
static bool prescan_book_layout(EpubBookContext *ctx, const ExportDocList *docs,
								size_t root_body_start, bool split_h1)
{
	ctx->doc_count = docs->count;
	ctx->doc_start_ch = (size_t *)calloc(docs->count, sizeof(size_t));
	ctx->doc_start_line = (size_t *)calloc(docs->count, sizeof(size_t));
	ctx->doc_refs = (ExportRefTable *)calloc(docs->count, sizeof(ExportRefTable));
	if (!ctx->doc_start_ch || !ctx->doc_start_line || !ctx->doc_refs) return false;

	for (size_t d = 0; d < docs->count; ++d) {
		size_t s_line = (d == 0) ? root_body_start : 0;
		if (d > 0) {
			EpubMetadata dm;
			memset(&dm, 0, sizeof(dm));
			(void)epub_parse_front_matter(docs->nodes[d].buf, &dm, &s_line);
		}
		ctx->doc_start_line[d] = s_line;
		export_ref_table_collect(&ctx->doc_refs[d], docs->nodes[d].buf, s_line);
	}

	const char *init_title = ctx->meta.title[0] ? ctx->meta.title :
				 (docs->nodes[0].title[0] ? docs->nodes[0].title : "Introduction");
	start_new_chapter(ctx, init_title, docs->nodes[0].anchor_id);
	bool ch_has_body = false;

	for (size_t d = 0; d < docs->count; ++d) {
		const Buffer *buf = docs->nodes[d].buf;
		size_t nlines = buffer_line_count(buf);
		bool doc_assigned = (d == 0);
		ctx->doc_start_ch[d] = ctx->chapter_count - 1;

		bool in_code = false;
		bool code_open = false;
		MdFenceState fence;
		memset(&fence, 0, sizeof(fence));

		for (size_t r = ctx->doc_start_line[d]; r < nlines; ++r) {
			const char *raw = buffer_line(buf, r);
			size_t len = buffer_line_len(buf, r);
			bool was_in_code = in_code;

			MdParsedLine pl;
			md_parse_line_state(raw, len, &fence, &pl);
			in_code = fence.in_code_block;

			if (pl.is_code_block && pl.span_count > 0 && pl.spans[0].type == MD_CODE_FENCE) {
				if (d > 0 && !doc_assigned) {
					if (split_h1 && ch_has_body && ctx->chapter_count < EPUB_MAX_CHAPTERS) {
						start_new_chapter(ctx, docs->nodes[d].title[0] ? docs->nodes[d].title : "Section",
										  docs->nodes[d].anchor_id);
						ch_has_body = false;
					}
					ctx->doc_start_ch[d] = ctx->chapter_count - 1;
					doc_assigned = true;
				}
				if (!was_in_code && in_code) code_open = true;
				else if (was_in_code && !in_code) code_open = false;
				ch_has_body = true;
				md_parsed_line_free(&pl);
				continue;
			}

			if (code_open) {
				ch_has_body = true;
				md_parsed_line_free(&pl);
				continue;
			}

			if (len == 0 || pl.is_link_ref_def) {
				md_parsed_line_free(&pl);
				continue;
			}

			if (pl.is_footnote_def) {
				const char *raw_fn = "";
				size_t id_len = 0;
				if (pl.span_count > 0) {
					extract_footnote_def_id(raw, &pl.spans[0], &raw_fn, &id_len);
				}
				char fn_id[64];
				if (id_len >= sizeof(fn_id)) id_len = sizeof(fn_id) - 1;
				if (id_len > 0) memcpy(fn_id, raw_fn, id_len);
				fn_id[id_len] = '\0';
				EpubFootnoteLoc *loc = epub_get_or_add_fn_loc(ctx, fn_id);
				if (loc) loc->def_ch_idx = ctx->chapter_count - 1;
				md_parsed_line_free(&pl);
				continue;
			}

			if (pl.is_table_row && is_table_sep_row(raw, len)) {
				md_parsed_line_free(&pl);
				continue;
			}

			if (pl.header_level > 0) {
				char htxt[256];
				char slug[128];
				extract_heading_text_slug(raw, &pl, htxt, sizeof(htxt), slug, sizeof(slug));

				if (pl.header_level == 1 && split_h1) {
					if (ch_has_body && ctx->chapter_count < EPUB_MAX_CHAPTERS) {
						start_new_chapter(ctx, htxt, docs->nodes[d].anchor_id);
						ch_has_body = false;
					} else {
						snprintf(ctx->chapters[ctx->chapter_count - 1].title,
								 sizeof(ctx->chapters[ctx->chapter_count - 1].title), "%s", htxt);
					}
					if (!doc_assigned) {
						ctx->doc_start_ch[d] = ctx->chapter_count - 1;
						doc_assigned = true;
					}
				} else if (d > 0 && !doc_assigned) {
					if (split_h1 && ch_has_body && ctx->chapter_count < EPUB_MAX_CHAPTERS) {
						start_new_chapter(ctx, docs->nodes[d].title[0] ? docs->nodes[d].title : "Section",
										  docs->nodes[d].anchor_id);
						ch_has_body = false;
					}
					ctx->doc_start_ch[d] = ctx->chapter_count - 1;
					doc_assigned = true;
				}
				(void)epub_record_heading_target(ctx, d, ctx->chapter_count - 1, slug);
			} else if (d > 0 && !doc_assigned) {
				if (split_h1 && ch_has_body && ctx->chapter_count < EPUB_MAX_CHAPTERS) {
					start_new_chapter(ctx, docs->nodes[d].title[0] ? docs->nodes[d].title : "Section",
									  docs->nodes[d].anchor_id);
					ch_has_body = false;
				}
				ctx->doc_start_ch[d] = ctx->chapter_count - 1;
				doc_assigned = true;
			}

			/* Scan for footnote references to track cross-chapter backlinks */
			for (size_t s = 0; s < pl.span_count; ++s) {
				if (pl.spans[s].type == MD_FOOTNOTE_REF) {
					const char *fn = raw + pl.spans[s].start + 2;
					size_t fn_len = (pl.spans[s].end > pl.spans[s].start + 3)
										? (pl.spans[s].end - pl.spans[s].start - 3)
										: 0;
					char fn_id[64];
					if (fn_len >= sizeof(fn_id)) fn_len = sizeof(fn_id) - 1;
					if (fn_len > 0) memcpy(fn_id, fn, fn_len);
					fn_id[fn_len] = '\0';
					EpubFootnoteLoc *loc = epub_get_or_add_fn_loc(ctx, fn_id);
					if (loc && !loc->has_ref) {
						loc->has_ref = true;
						loc->ref_ch_idx = ctx->chapter_count - 1;
					}
				}
			}

			ch_has_body = true;
			md_parsed_line_free(&pl);
		}
	}
	return true;
}

/** @brief Process body lines of a document node into pre-registered book chapters. */
static void process_doc_lines(EpubBookContext *ctx, const ExportDocList *docs, size_t doc_idx,
							  size_t start_line, bool split_h1)
{
	const Buffer *buf = docs->nodes[doc_idx].buf;
	size_t nlines = buffer_line_count(buf);

	XhtmlBlockCtx blk;
	memset(&blk, 0, sizeof(blk));
	blk.blk = XHTML_BLK_NONE;
	bool in_code = false;
	bool code_tag_open = false;
	bool doc_assigned = (doc_idx == 0);
	char lang[32] = {0};
	MdFenceState fence;
	memset(&fence, 0, sizeof(fence));
	char *math_block = NULL;
	size_t math_block_len = 0, math_block_cap = 0;
	bool math_open = false;

	EpubInternalChapter *cur_ch = &ctx->chapters[ctx->active_ch_idx];

	/* When splitting is disabled, place an anchor target for linked document sections */
	if (!split_h1 && doc_idx > 0) {
		strbuf_puts(&cur_ch->body, "<div id=\"");
		strbuf_xml_escape_cstr(&cur_ch->body, docs->nodes[doc_idx].anchor_id);
		strbuf_puts(&cur_ch->body, "\"></div>\n");
	}

	for (size_t r = start_line; r < nlines; ++r) {
		const char *raw = buffer_line(buf, r);
		size_t len = buffer_line_len(buf, r);
		bool was_in_code = in_code;

		MdParsedLine pl;
		md_parse_line_state(raw, len, &fence, &pl);
		in_code = fence.in_code_block;
		if (pl.code_lang[0]) snprintf(lang, sizeof(lang), "%s", pl.code_lang);
		else if (!in_code) lang[0] = '\0';

		if (pl.is_math_block) {
			bool is_marker = (pl.span_count > 0 && pl.spans[0].type == MD_MATH_MARKER);
			if (is_marker && !math_open) {
				close_xhtml_block(&cur_ch->body, &blk);
				math_open = true;
				math_block_len = 0;
				if (math_block) math_block[0] = '\0';
			} else if (is_marker && math_open) {
				strbuf_puts(&cur_ch->body, "<div class=\"math-display\">");
				xhtml_emit_math(ctx, &cur_ch->body, math_block ? math_block : "", math_block_len, true);
				strbuf_puts(&cur_ch->body, "</div>\n");
				math_open = false;
				math_block_len = 0;
				if (math_block) math_block[0] = '\0';
			} else if (math_open) {
				if (math_block_len > 0) math_buf_append(&math_block, &math_block_len, &math_block_cap, "\n", 1);
				math_buf_append(&math_block, &math_block_len, &math_block_cap, raw, len);
			}
			md_parsed_line_free(&pl);
			continue;
		}

		/* Fenced code block transitions */
		if (pl.is_code_block && pl.span_count > 0 && pl.spans[0].type == MD_CODE_FENCE) {
			if (doc_idx > 0 && !doc_assigned) {
				if (split_h1 && cur_ch->body.len > 0 && ctx->active_ch_idx + 1 < ctx->chapter_count) {
					close_xhtml_block(&cur_ch->body, &blk);
					ctx->active_ch_idx++;
					cur_ch = &ctx->chapters[ctx->active_ch_idx];
				}
				doc_assigned = true;
			}
			close_xhtml_block(&cur_ch->body, &blk);
			if (!was_in_code && in_code) {
				if (lang[0]) {
					strbuf_printf(&cur_ch->body, "<pre><code class=\"language-");
					strbuf_xml_escape(&cur_ch->body, lang, strlen(lang));
					strbuf_puts(&cur_ch->body, "\">");
				} else {
					strbuf_puts(&cur_ch->body, "<pre><code>");
				}
				code_tag_open = true;
			} else if (was_in_code && !in_code) {
				strbuf_puts(&cur_ch->body, "</code></pre>\n");
				code_tag_open = false;
			}
			md_parsed_line_free(&pl);
			continue;
		}

		if (code_tag_open) {
			strbuf_xml_escape(&cur_ch->body, raw, len);
			strbuf_putc(&cur_ch->body, '\n');
			md_parsed_line_free(&pl);
			continue;
		}

		if (len == 0 || pl.is_link_ref_def) {
			if (len == 0) close_xhtml_block(&cur_ch->body, &blk);
			md_parsed_line_free(&pl);
			continue;
		}

		/* Heading handling */
		if (pl.header_level > 0) {
			close_xhtml_block(&cur_ch->body, &blk);

			char htxt[256];
			char slug[128];
			extract_heading_text_slug(raw, &pl, htxt, sizeof(htxt), slug, sizeof(slug));

			if (pl.header_level == 1 && split_h1) {
				if (cur_ch->body.len > 0 && ctx->active_ch_idx + 1 < ctx->chapter_count) {
					ctx->active_ch_idx++;
					cur_ch = &ctx->chapters[ctx->active_ch_idx];
				}
				doc_assigned = true;
			} else {
				if (doc_idx > 0 && !doc_assigned) {
					if (split_h1 && cur_ch->body.len > 0 && ctx->active_ch_idx + 1 < ctx->chapter_count) {
						ctx->active_ch_idx++;
						cur_ch = &ctx->chapters[ctx->active_ch_idx];
					}
					doc_assigned = true;
				}
				if (pl.header_level >= 2 && pl.header_level <= 3) {
					if (cur_ch->subhead_count < EPUB_MAX_SUBHEADS) {
						EpubSubhead *sh = &cur_ch->subheads[cur_ch->subhead_count++];
						snprintf(sh->title, sizeof(sh->title), "%.*s", (int)(sizeof(sh->title) - 1), htxt);
						snprintf(sh->slug, sizeof(sh->slug), "%.*s", (int)(sizeof(sh->slug) - 1), slug);
						sh->level = pl.header_level;
					}
				}
			}

			if (slug[0]) {
				strbuf_printf(&cur_ch->body, "<h%d id=\"", pl.header_level);
				strbuf_xml_escape_cstr(&cur_ch->body, slug);
				strbuf_puts(&cur_ch->body, "\">");
			} else {
				strbuf_printf(&cur_ch->body, "<h%d>", pl.header_level);
			}
			xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
			strbuf_printf(&cur_ch->body, "</h%d>\n", pl.header_level);

		} else if (pl.is_footnote_def) {
			close_xhtml_block(&cur_ch->body, &blk);
			const char *raw_fn = "";
			size_t id_len = 0;
			if (pl.span_count > 0) {
				extract_footnote_def_id(raw, &pl.spans[0], &raw_fn, &id_len);
			}

			if (cur_ch->footnote_count < EPUB_MAX_FOOTNOTES) {
				EpubFootnote *fn = &cur_ch->footnotes[cur_ch->footnote_count++];
				size_t label_len = id_len < sizeof(fn->label) ? id_len : sizeof(fn->label) - 1;
				if (label_len > 0) memcpy(fn->label, raw_fn, label_len);
				fn->label[label_len] = '\0';
				size_t fn_id_len = id_len < sizeof(fn->id) ? id_len : sizeof(fn->id) - 1;
				if (fn_id_len > 0) memcpy(fn->id, raw_fn, fn_id_len);
				fn->id[fn_id_len] = '\0';

				const EpubFootnoteLoc *loc = epub_find_fn_loc(ctx, fn->id);
				if (loc && loc->has_ref) {
					fn->has_ref = true;
					fn->ref_ch_idx = loc->ref_ch_idx;
				} else {
					fn->has_ref = false;
					fn->ref_ch_idx = ctx->active_ch_idx;
				}

				EpubStrBuf tmp;
				strbuf_init(&tmp);
				xhtml_write_spans(ctx, &tmp, raw, &pl, 1, pl.span_count, docs, doc_idx);
				fn->text_xhtml = strdup(tmp.data ? tmp.data : "");
				strbuf_free(&tmp);
			}

		} else {
			if (doc_idx > 0 && !doc_assigned && !(pl.is_table_row && is_table_sep_row(raw, len))) {
				if (split_h1 && cur_ch->body.len > 0 && ctx->active_ch_idx + 1 < ctx->chapter_count) {
					close_xhtml_block(&cur_ch->body, &blk);
					ctx->active_ch_idx++;
					cur_ch = &ctx->chapters[ctx->active_ch_idx];
				}
				doc_assigned = true;
			}

			if (pl.is_hrule) {
				close_xhtml_block(&cur_ch->body, &blk);
				strbuf_puts(&cur_ch->body, "<hr />\n");
			} else if (pl.is_blockquote) {
				if (blk.blk != XHTML_BLK_QUOTE) {
					close_xhtml_block(&cur_ch->body, &blk);
					strbuf_puts(&cur_ch->body, "<blockquote>\n");
					blk.blk = XHTML_BLK_QUOTE;
				}
				strbuf_puts(&cur_ch->body, "  <p>");
				xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
				strbuf_puts(&cur_ch->body, "</p>\n");
			} else if (pl.is_indent) {
				if (blk.blk == XHTML_BLK_DL) {
					if (pl.indent_level == 1) {
						if (blk.indent_p_open) {
							strbuf_puts(&cur_ch->body, "</p>\n");
							blk.indent_p_open = false;
						}
						while (blk.indent_depth > 0) {
							strbuf_puts(&cur_ch->body, "    </div>\n");
							blk.indent_depth--;
						}
						if (blk.dd_open) {
							strbuf_puts(&cur_ch->body, "</dd>\n");
						}
						strbuf_puts(&cur_ch->body, "  <dd>");
						xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
						blk.dd_open = true;
					} else {
						if (!blk.dd_open) {
							strbuf_puts(&cur_ch->body, "  <dd>\n");
							blk.dd_open = true;
						} else if (blk.indent_depth == 0) {
							strbuf_putc(&cur_ch->body, '\n');
						}
						if (blk.indent_p_open) {
							strbuf_puts(&cur_ch->body, "</p>\n");
							blk.indent_p_open = false;
						}
						size_t want_sub = pl.indent_level - 1;
						while (blk.indent_depth < want_sub) {
							strbuf_puts(&cur_ch->body, "    <div class=\"mde-indent\">\n");
							blk.indent_depth++;
						}
						while (blk.indent_depth > want_sub) {
							strbuf_puts(&cur_ch->body, "    </div>\n");
							blk.indent_depth--;
						}
						strbuf_puts(&cur_ch->body, "    <p>");
						xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
						blk.indent_p_open = true;
					}
				} else {
					if (blk.blk != XHTML_BLK_INDENT) {
						close_xhtml_block(&cur_ch->body, &blk);
						blk.blk = XHTML_BLK_INDENT;
					}
					if (blk.indent_p_open) {
						strbuf_puts(&cur_ch->body, "</p>\n");
						blk.indent_p_open = false;
					}
					while (blk.indent_depth < pl.indent_level) {
						strbuf_puts(&cur_ch->body, "<div class=\"mde-indent\">\n");
						blk.indent_depth++;
					}
					while (blk.indent_depth > pl.indent_level) {
						strbuf_puts(&cur_ch->body, "</div>\n");
						blk.indent_depth--;
					}
					strbuf_puts(&cur_ch->body, "  <p>");
					xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
					blk.indent_p_open = true;
				}
			} else if (pl.is_list_item) {
				XhtmlBlockState want = pl.is_task ? XHTML_BLK_TASK
												  : (is_ordered_bullet(raw, len) ? XHTML_BLK_OL : XHTML_BLK_UL);
				if (blk.blk != want) {
					close_xhtml_block(&cur_ch->body, &blk);
					if (want == XHTML_BLK_TASK) strbuf_puts(&cur_ch->body, "<ul class=\"task-list\">\n");
					else if (want == XHTML_BLK_OL) strbuf_puts(&cur_ch->body, "<ol>\n");
					else strbuf_puts(&cur_ch->body, "<ul>\n");
					blk.blk = want;
				}
				if (pl.is_task) {
					strbuf_printf(&cur_ch->body, "  <li><input type=\"checkbox\" disabled=\"disabled\"%s /> ",
								  pl.task_checked ? " checked=\"checked\"" : "");
				} else {
					strbuf_puts(&cur_ch->body, "  <li>");
				}
				xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
				strbuf_puts(&cur_ch->body, "</li>\n");
			} else if (pl.is_table_row) {
				if (is_table_sep_row(raw, len)) {
					md_parsed_line_free(&pl);
					continue;
				}
				bool is_hdr = false;
				if (blk.blk != XHTML_BLK_TABLE) {
					close_xhtml_block(&cur_ch->body, &blk);
					strbuf_puts(&cur_ch->body, "<table>\n");
					blk.blk = XHTML_BLK_TABLE;
					if (r + 1 < nlines &&
						is_table_sep_row(buffer_line(buf, r + 1), buffer_line_len(buf, r + 1))) {
						is_hdr = true;
					}
					strbuf_puts(&cur_ch->body, is_hdr ? "<thead>\n" : "<tbody>\n");
				}
				const char *cell_tag = is_hdr ? "th" : "td";
				strbuf_puts(&cur_ch->body, "  <tr>");
				size_t s = 0;
				while (s < pl.span_count) {
					if (pl.spans[s].type == MD_TABLE_BORDER) { s++; continue; }
					size_t cell_end = s;
					while (cell_end < pl.span_count && pl.spans[cell_end].type != MD_TABLE_BORDER) cell_end++;
					strbuf_printf(&cur_ch->body, "<%s>", cell_tag);
					xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, s, cell_end, docs, doc_idx);
					strbuf_printf(&cur_ch->body, "</%s>", cell_tag);
					s = cell_end;
				}
				strbuf_puts(&cur_ch->body, "</tr>\n");
				if (is_hdr) strbuf_puts(&cur_ch->body, "</thead>\n<tbody>\n");
			} else {
				if ((raw[0] == ' ' || raw[0] == '\t') &&
					((blk.blk == XHTML_BLK_INDENT && blk.indent_p_open) ||
					 (blk.blk == XHTML_BLK_DL && (blk.dd_open || blk.indent_p_open)))) {
					strbuf_putc(&cur_ch->body, ' ');
					size_t first_s = export_trim_leading_ws_spans(raw, len, &pl);
					xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, first_s, pl.span_count, docs, doc_idx);
				} else if (export_is_def_term_row(buf, r, nlines, was_in_code)) {
					if (blk.blk != XHTML_BLK_DL) {
						close_xhtml_block(&cur_ch->body, &blk);
						strbuf_puts(&cur_ch->body, "<dl>\n");
						blk.blk = XHTML_BLK_DL;
					} else {
						if (blk.indent_p_open) {
							strbuf_puts(&cur_ch->body, "</p>\n");
							blk.indent_p_open = false;
						}
						while (blk.indent_depth > 0) {
							strbuf_puts(&cur_ch->body, "    </div>\n");
							blk.indent_depth--;
						}
						if (blk.dd_open) {
							strbuf_puts(&cur_ch->body, "</dd>\n");
							blk.dd_open = false;
						}
					}
					strbuf_puts(&cur_ch->body, "  <dt>");
					xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
					strbuf_puts(&cur_ch->body, "</dt>\n");
				} else {
					if (blk.blk != XHTML_BLK_PARA) {
						close_xhtml_block(&cur_ch->body, &blk);
						strbuf_puts(&cur_ch->body, "<p>");
						blk.blk = XHTML_BLK_PARA;
					} else {
						strbuf_putc(&cur_ch->body, ' ');
					}
					xhtml_write_spans(ctx, &cur_ch->body, raw, &pl, 0, pl.span_count, docs, doc_idx);
				}
			}
		}

		md_parsed_line_free(&pl);
	}

	if (math_open) {
		strbuf_puts(&cur_ch->body, "<div class=\"math-display\">");
		xhtml_emit_math(ctx, &cur_ch->body, math_block ? math_block : "", math_block_len, true);
		strbuf_puts(&cur_ch->body, "</div>\n");
	}
	free(math_block);

	if (code_tag_open) strbuf_puts(&cur_ch->body, "</code></pre>\n");
	close_xhtml_block(&cur_ch->body, &blk);
}

/** @brief Use the document title as the first section heading when that chapter has no H1. */
static void ensure_first_chapter_heading(EpubBookContext *ctx)
{
	if (!ctx || ctx->chapter_count == 0) return;

	EpubInternalChapter *ch = &ctx->chapters[0];
	if (ch->body.data && strstr(ch->body.data, "<h1") != NULL) return;

	const char *title = ch->title[0] ? ch->title :
			    (ctx->meta.title[0] ? ctx->meta.title : "Introduction");
	EpubStrBuf nb;
	strbuf_init(&nb);
	if (!nb.data) return;

	strbuf_puts(&nb, "<h1>");
	strbuf_xml_escape(&nb, title, strlen(title));
	strbuf_puts(&nb, "</h1>\n");
	if (ch->body.data) strbuf_puts(&nb, ch->body.data);
	if (!nb.data) return;

	strbuf_free(&ch->body);
	ch->body = nb;
}

/* =========================================================================
 * Full Document XHTML Wrapper Generator
 * ========================================================================= */

static char *build_chapter_complete_xhtml(const EpubBookContext *ctx, size_t ch_idx)
{
	const EpubInternalChapter *ch = &ctx->chapters[ch_idx];
	EpubStrBuf sb;
	strbuf_init(&sb);

	const char *lang = ctx->meta.language[0] ? ctx->meta.language : "en";

	if (ctx->version == EPUB_VERSION_3) {
		strbuf_puts(&sb, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
		strbuf_puts(&sb, "<!DOCTYPE html>\n");
		strbuf_puts(&sb, "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" xml:lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\" lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\">\n");
		strbuf_puts(&sb, "<head>\n");
		strbuf_puts(&sb, "  <meta charset=\"utf-8\" />\n");
		strbuf_puts(&sb, "  <title>");
		strbuf_xml_escape(&sb, ch->title, strlen(ch->title));
		strbuf_puts(&sb, "</title>\n");
		strbuf_puts(&sb, "  <link rel=\"stylesheet\" type=\"text/css\" href=\"stylesheet.css\" />\n");
		strbuf_puts(&sb, "</head>\n");
		strbuf_puts(&sb, "<body>\n");
	} else {
		strbuf_puts(&sb, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
		strbuf_puts(&sb, "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" \"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n");
		strbuf_puts(&sb, "<html xmlns=\"http://www.w3.org/1999/xhtml\" xml:lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\">\n");
		strbuf_puts(&sb, "<head>\n");
		strbuf_puts(&sb, "  <meta http-equiv=\"Content-Type\" content=\"application/xhtml+xml; charset=utf-8\" />\n");
		strbuf_puts(&sb, "  <title>");
		strbuf_xml_escape(&sb, ch->title, strlen(ch->title));
		strbuf_puts(&sb, "</title>\n");
		strbuf_puts(&sb, "  <link rel=\"stylesheet\" type=\"text/css\" href=\"stylesheet.css\" />\n");
		strbuf_puts(&sb, "</head>\n");
		strbuf_puts(&sb, "<body>\n");
	}

	/* Body markup */
	if (ch->body.data) {
		strbuf_puts(&sb, ch->body.data);
	}

	/* Footnotes block at end of chapter if any */
	if (ch->footnote_count > 0) {
		if (ctx->version == EPUB_VERSION_3) {
			strbuf_puts(&sb, "\n<div class=\"footnotes\" epub:type=\"footnotes\">\n  <hr />\n");
		} else {
			strbuf_puts(&sb, "\n<div class=\"footnotes\">\n  <hr />\n");
		}
		for (size_t f = 0; f < ch->footnote_count; ++f) {
			const EpubFootnote *fn = &ch->footnotes[f];
			strbuf_puts(&sb, "  <aside id=\"fn-");
			strbuf_xml_escape_cstr(&sb, fn->id);
			if (ctx->version == EPUB_VERSION_3) {
				strbuf_puts(&sb, "\" class=\"footnote\" epub:type=\"footnote\">\n");
			} else {
				strbuf_puts(&sb, "\" class=\"footnote\">\n");
			}
			strbuf_puts(&sb, "    <p><sup>[");
			strbuf_xml_escape_cstr(&sb, fn->label);
			strbuf_puts(&sb, "]</sup> ");
			if (fn->text_xhtml) strbuf_puts(&sb, fn->text_xhtml);
			strbuf_puts(&sb, " <a href=\"");
			if (fn->has_ref && fn->ref_ch_idx < ctx->chapter_count && fn->ref_ch_idx != ch_idx) {
				strbuf_puts(&sb, ctx->chapters[fn->ref_ch_idx].filename);
			}
			strbuf_puts(&sb, "#fnref-");
			strbuf_xml_escape_cstr(&sb, fn->id);
			if (ctx->version == EPUB_VERSION_3) {
				strbuf_puts(&sb, "\" class=\"fnback\" role=\"doc-backlink\">↩</a></p>\n");
			} else {
				strbuf_puts(&sb, "\" class=\"fnback\">↩</a></p>\n");
			}
			strbuf_puts(&sb, "  </aside>\n");
		}
		strbuf_puts(&sb, "</div>\n");
	}

	strbuf_puts(&sb, "</body>\n</html>\n");
	return sb.data;
}

/* =========================================================================
 * Navigation & Metadata Generators (nav.xhtml, toc.ncx, package.opf)
 * ========================================================================= */

static const EpubBundledImage *find_cover_image(const EpubBookContext *ctx);

static char *build_nav_xhtml(const EpubBookContext *ctx)
{
	EpubStrBuf sb;
	strbuf_init(&sb);
	const char *lang = ctx->meta.language[0] ? ctx->meta.language : "en";

	strbuf_puts(&sb, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
	strbuf_puts(&sb, "<!DOCTYPE html>\n");
	strbuf_puts(&sb, "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" xml:lang=\"");
	strbuf_xml_escape_cstr(&sb, lang);
	strbuf_puts(&sb, "\" lang=\"");
	strbuf_xml_escape_cstr(&sb, lang);
	strbuf_puts(&sb, "\">\n");
	strbuf_puts(&sb, "<head>\n");
	strbuf_puts(&sb, "  <meta charset=\"utf-8\" />\n");
	strbuf_puts(&sb, "  <title>Table of Contents</title>\n");
	strbuf_puts(&sb, "  <link rel=\"stylesheet\" type=\"text/css\" href=\"stylesheet.css\" />\n");
	strbuf_puts(&sb, "</head>\n");
	strbuf_puts(&sb, "<body>\n");
	strbuf_puts(&sb, "  <nav epub:type=\"toc\" id=\"toc\" role=\"doc-toc\">\n");
	strbuf_puts(&sb, "    <h1>Table of Contents</h1>\n");
	strbuf_puts(&sb, "    <ol>\n");

	if (ctx->has_title_page) {
		strbuf_puts(&sb, "      <li><a href=\"titlepage.xhtml\">");
		strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
		strbuf_puts(&sb, "</a></li>\n");
	}

	for (size_t i = 0; i < ctx->chapter_count; ++i) {
		const EpubInternalChapter *ch = &ctx->chapters[i];
		strbuf_printf(&sb, "      <li><a href=\"%s\">", ch->filename);
		strbuf_xml_escape(&sb, ch->title, strlen(ch->title));
		strbuf_puts(&sb, "</a>");

		if (ch->subhead_count > 0) {
			strbuf_puts(&sb, "\n        <ol>\n");
			for (size_t s = 0; s < ch->subhead_count; ++s) {
				strbuf_printf(&sb, "          <li><a href=\"%s#", ch->filename);
				strbuf_xml_escape_cstr(&sb, ch->subheads[s].slug);
				strbuf_puts(&sb, "\">");
				strbuf_xml_escape(&sb, ch->subheads[s].title, strlen(ch->subheads[s].title));
				strbuf_puts(&sb, "</a></li>\n");
			}
			strbuf_puts(&sb, "        </ol>\n      ");
		}
		strbuf_puts(&sb, "</li>\n");
	}

	strbuf_puts(&sb, "    </ol>\n");
	strbuf_puts(&sb, "  </nav>\n");
	strbuf_puts(&sb, "  <nav epub:type=\"landmarks\" id=\"landmarks\" hidden=\"\">\n");
	strbuf_puts(&sb, "    <h2>Landmarks</h2>\n");
	strbuf_puts(&sb, "    <ol>\n");
	if (find_cover_image(ctx) != NULL) {
		strbuf_puts(&sb, "      <li><a epub:type=\"cover\" href=\"cover.xhtml\">Cover</a></li>\n");
	}
	if (ctx->has_title_page) {
		strbuf_puts(&sb, "      <li><a epub:type=\"titlepage\" href=\"titlepage.xhtml\">Title Page</a></li>\n");
	}
	strbuf_puts(&sb, "      <li><a epub:type=\"toc\" href=\"nav.xhtml#toc\">Table of Contents</a></li>\n");
	if (ctx->chapter_count > 0) {
		strbuf_printf(&sb, "      <li><a epub:type=\"bodymatter\" href=\"%s\">Start of Content</a></li>\n",
			ctx->chapters[0].filename);
	}
	strbuf_puts(&sb, "    </ol>\n");
	strbuf_puts(&sb, "  </nav>\n");
	strbuf_puts(&sb, "</body>\n</html>\n");
	return sb.data;
}

static char *build_toc_ncx(const EpubBookContext *ctx)
{
	EpubStrBuf sb;
	strbuf_init(&sb);
	const char *lang = ctx->meta.language[0] ? ctx->meta.language : "en";

	strbuf_puts(&sb, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
	strbuf_puts(&sb, "<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\" xml:lang=\"");
	strbuf_xml_escape_cstr(&sb, lang);
	strbuf_puts(&sb, "\">\n");
	strbuf_puts(&sb, "  <head>\n");
	strbuf_puts(&sb, "    <meta name=\"dtb:uid\" content=\"");
	strbuf_xml_escape_cstr(&sb, ctx->meta.identifier);
	strbuf_puts(&sb, "\" />\n");
	strbuf_puts(&sb, "    <meta name=\"dtb:depth\" content=\"2\" />\n");
	strbuf_puts(&sb, "    <meta name=\"dtb:totalPageCount\" content=\"0\" />\n");
	strbuf_puts(&sb, "    <meta name=\"dtb:maxPageNumber\" content=\"0\" />\n");
	strbuf_puts(&sb, "  </head>\n");

	strbuf_puts(&sb, "  <docTitle><text>");
	strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
	strbuf_puts(&sb, "</text></docTitle>\n");

	strbuf_puts(&sb, "  <docAuthor><text>");
	strbuf_xml_escape(&sb, ctx->meta.author, strlen(ctx->meta.author));
	strbuf_puts(&sb, "</text></docAuthor>\n");

	strbuf_puts(&sb, "  <navMap>\n");

	int play_order = 1;
	if (ctx->has_title_page) {
		strbuf_printf(&sb, "    <navPoint id=\"navPoint-%d\" playOrder=\"%d\">\n", play_order, play_order);
		play_order++;
		strbuf_puts(&sb, "      <navLabel><text>");
		strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
		strbuf_puts(&sb, "</text></navLabel>\n");
		strbuf_puts(&sb, "      <content src=\"titlepage.xhtml\" />\n");
		strbuf_puts(&sb, "    </navPoint>\n");
	}
	for (size_t i = 0; i < ctx->chapter_count; ++i) {
		const EpubInternalChapter *ch = &ctx->chapters[i];
		strbuf_printf(&sb, "    <navPoint id=\"navPoint-%d\" playOrder=\"%d\">\n", play_order, play_order);
		play_order++;
		strbuf_puts(&sb, "      <navLabel><text>");
		strbuf_xml_escape(&sb, ch->title, strlen(ch->title));
		strbuf_puts(&sb, "</text></navLabel>\n");
		strbuf_printf(&sb, "      <content src=\"%s\" />\n", ch->filename);

		for (size_t s = 0; s < ch->subhead_count; ++s) {
			strbuf_printf(&sb, "      <navPoint id=\"navPoint-%d\" playOrder=\"%d\">\n", play_order, play_order);
			play_order++;
			strbuf_puts(&sb, "        <navLabel><text>");
			strbuf_xml_escape(&sb, ch->subheads[s].title, strlen(ch->subheads[s].title));
			strbuf_puts(&sb, "</text></navLabel>\n");
			strbuf_printf(&sb, "        <content src=\"%s#", ch->filename);
			strbuf_xml_escape_cstr(&sb, ch->subheads[s].slug);
			strbuf_puts(&sb, "\" />\n");
			strbuf_puts(&sb, "      </navPoint>\n");
		}
		strbuf_puts(&sb, "    </navPoint>\n");
	}

	strbuf_puts(&sb, "  </navMap>\n");
	strbuf_puts(&sb, "</ncx>\n");
	return sb.data;
}

static const EpubBundledImage *find_cover_image(const EpubBookContext *ctx)
{
	if (!ctx)
		return NULL;
	for (size_t i = 0; i < ctx->image_count; ++i) {
		if (ctx->images[i].is_cover)
			return &ctx->images[i];
	}
	return NULL;
}

static char *build_cover_xhtml(const EpubBookContext *ctx, const EpubBundledImage *cover)
{
	if (!ctx || !cover)
		return NULL;
	EpubStrBuf sb;
	strbuf_init(&sb);
	const char *lang = ctx->meta.language[0] ? ctx->meta.language : "en";

	strbuf_puts(&sb, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
	if (ctx->version == EPUB_VERSION_3) {
		strbuf_puts(&sb, "<!DOCTYPE html>\n");
		strbuf_puts(&sb, "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" xml:lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\" lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\">\n");
		strbuf_puts(&sb, "<head>\n  <meta charset=\"utf-8\" />\n");
	} else {
		strbuf_puts(&sb, "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" \"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n");
		strbuf_puts(&sb, "<html xmlns=\"http://www.w3.org/1999/xhtml\" xml:lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\">\n");
		strbuf_puts(&sb, "<head>\n  <meta http-equiv=\"Content-Type\" content=\"application/xhtml+xml; charset=utf-8\" />\n");
	}
	strbuf_puts(&sb, "  <title>Cover</title>\n");
	strbuf_puts(&sb, "  <style type=\"text/css\">body{margin:0;padding:0;text-align:center;}img{max-width:100%;max-height:100vh;height:auto;}</style>\n");
	strbuf_puts(&sb, "</head>\n<body");
	if (ctx->version == EPUB_VERSION_3)
		strbuf_puts(&sb, " epub:type=\"cover\"");
	strbuf_puts(&sb, ">\n  <div class=\"cover\"><img src=\"");
	strbuf_xml_escape(&sb, cover->filename, strlen(cover->filename));
	strbuf_puts(&sb, "\" alt=\"");
	strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
	strbuf_puts(&sb, "\" /></div>\n</body>\n</html>\n");
	return sb.data;
}

static void titlepage_emit_line(EpubStrBuf *sb, const char *cls, const char *text)
{
	if (!sb || !text || !text[0]) return;
	strbuf_printf(sb, "    <p class=\"%s\">", cls);
	strbuf_xml_escape(sb, text, strlen(text));
	strbuf_puts(sb, "</p>\n");
}

/** @brief Build a publication title page from the document YAML metadata. */
static char *build_titlepage_xhtml(const EpubBookContext *ctx)
{
	if (!ctx) return NULL;
	EpubStrBuf sb;
	strbuf_init(&sb);
	const char *lang = ctx->meta.language[0] ? ctx->meta.language : "en";

	strbuf_puts(&sb, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
	if (ctx->version == EPUB_VERSION_3) {
		strbuf_puts(&sb, "<!DOCTYPE html>\n");
		strbuf_puts(&sb, "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\" xml:lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\" lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\">\n");
		strbuf_puts(&sb, "<head>\n  <meta charset=\"utf-8\" />\n");
	} else {
		strbuf_puts(&sb, "<!DOCTYPE html PUBLIC \"-//W3C//DTD XHTML 1.1//EN\" \"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\">\n");
		strbuf_puts(&sb, "<html xmlns=\"http://www.w3.org/1999/xhtml\" xml:lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\">\n");
		strbuf_puts(&sb, "<head>\n  <meta http-equiv=\"Content-Type\" content=\"application/xhtml+xml; charset=utf-8\" />\n");
	}
	strbuf_puts(&sb, "  <title>");
	strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
	strbuf_puts(&sb, "</title>\n");
	strbuf_puts(&sb, "  <link rel=\"stylesheet\" type=\"text/css\" href=\"stylesheet.css\" />\n");
	strbuf_puts(&sb, "  <style type=\"text/css\">section.titlepage{margin-top:18%;text-align:center;}section.titlepage h1{font-size:2.2em;margin-bottom:0.6em;}section.titlepage p{margin:0.35em 0;text-align:center;}section.titlepage .description{font-style:italic;margin:1em 2em;}</style>\n");
	strbuf_puts(&sb, "</head>\n<body");
	if (ctx->version == EPUB_VERSION_3)
		strbuf_puts(&sb, " epub:type=\"frontmatter\"");
	strbuf_puts(&sb, ">\n  <section class=\"titlepage\"");
	if (ctx->version == EPUB_VERSION_3)
		strbuf_puts(&sb, " epub:type=\"titlepage\"");
	strbuf_puts(&sb, ">\n    <h1>");
	strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
	strbuf_puts(&sb, "</h1>\n");
	titlepage_emit_line(&sb, "description", ctx->meta.description);
	if (ctx->titlepage_author)
		titlepage_emit_line(&sb, "author", ctx->meta.author);
	titlepage_emit_line(&sb, "publisher", ctx->meta.publisher);
	if (ctx->titlepage_date)
		titlepage_emit_line(&sb, "date", ctx->meta.date);
	titlepage_emit_line(&sb, "rights", ctx->meta.rights);
	strbuf_puts(&sb, "  </section>\n</body>\n</html>\n");
	return sb.data;
}

static char *build_package_opf(const EpubBookContext *ctx)
{
	EpubStrBuf sb;
	strbuf_init(&sb);
	const char *lang = ctx->meta.language[0] ? ctx->meta.language : "en";
	const EpubBundledImage *cover_img = find_cover_image(ctx);

	strbuf_puts(&sb, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");

	if (ctx->version == EPUB_VERSION_3) {
		strbuf_puts(&sb, "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"book-id\" xml:lang=\"");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "\">\n");
		strbuf_puts(&sb, "  <metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\">\n");
		strbuf_puts(&sb, "    <dc:identifier id=\"book-id\">");
		strbuf_xml_escape_cstr(&sb, ctx->meta.identifier);
		strbuf_puts(&sb, "</dc:identifier>\n");
		strbuf_puts(&sb, "    <dc:title>");
		strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
		strbuf_puts(&sb, "</dc:title>\n");
		strbuf_puts(&sb, "    <dc:language>");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "</dc:language>\n");
		strbuf_puts(&sb, "    <dc:creator id=\"creator\">");
		strbuf_xml_escape(&sb, ctx->meta.author, strlen(ctx->meta.author));
		strbuf_puts(&sb, "</dc:creator>\n");
		strbuf_puts(&sb, "    <meta refines=\"#creator\" property=\"role\" scheme=\"marc:relators\">aut</meta>\n");
		if (ctx->meta.date[0]) {
			strbuf_puts(&sb, "    <dc:date>");
			strbuf_xml_escape_cstr(&sb, ctx->meta.date);
			strbuf_puts(&sb, "</dc:date>\n");
		}

		/* ISO 8601 UTC timestamp for dcterms:modified */
		time_t now = time(NULL);
		struct tm tm_utc;
		gmtime_r(&now, &tm_utc);
		char iso_mod[64];
		strftime(iso_mod, sizeof(iso_mod), "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
		strbuf_printf(&sb, "    <meta property=\"dcterms:modified\">%s</meta>\n", iso_mod);

		if (ctx->meta.publisher[0]) {
			strbuf_puts(&sb, "    <dc:publisher>");
			strbuf_xml_escape(&sb, ctx->meta.publisher, strlen(ctx->meta.publisher));
			strbuf_puts(&sb, "</dc:publisher>\n");
		}
		if (ctx->meta.rights[0]) {
			strbuf_puts(&sb, "    <dc:rights>");
			strbuf_xml_escape(&sb, ctx->meta.rights, strlen(ctx->meta.rights));
			strbuf_puts(&sb, "</dc:rights>\n");
		}
		if (ctx->meta.description[0]) {
			strbuf_puts(&sb, "    <dc:description>");
			strbuf_xml_escape(&sb, ctx->meta.description, strlen(ctx->meta.description));
			strbuf_puts(&sb, "</dc:description>\n");
		}
		strbuf_puts(&sb, "  </metadata>\n");

		strbuf_puts(&sb, "  <manifest>\n");
		strbuf_puts(&sb, "    <item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\" />\n");
		strbuf_puts(&sb, "    <item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\" />\n");
		strbuf_puts(&sb, "    <item id=\"css\" href=\"stylesheet.css\" media-type=\"text/css\" />\n");
		if (cover_img) {
			strbuf_puts(&sb, "    <item id=\"cover\" href=\"cover.xhtml\" media-type=\"application/xhtml+xml\" />\n");
		}
		if (ctx->has_title_page) {
			strbuf_puts(&sb, "    <item id=\"titlepage\" href=\"titlepage.xhtml\" media-type=\"application/xhtml+xml\" />\n");
		}

		for (size_t i = 0; i < ctx->chapter_count; ++i) {
			strbuf_printf(&sb, "    <item id=\"%s\" href=\"%s\" media-type=\"application/xhtml+xml\" />\n",
						  ctx->chapters[i].id, ctx->chapters[i].filename);
		}
		for (size_t i = 0; i < ctx->image_count; ++i) {
			strbuf_printf(&sb, "    <item id=\"%s\" href=\"%s\" media-type=\"%s\"%s />\n",
						  ctx->images[i].id, ctx->images[i].filename, ctx->images[i].media_type,
						  ctx->images[i].is_cover ? " properties=\"cover-image\"" : "");
		}
		strbuf_puts(&sb, "  </manifest>\n");

		strbuf_puts(&sb, "  <spine toc=\"ncx\">\n");
		if (cover_img) {
			strbuf_puts(&sb, "    <itemref idref=\"cover\" />\n");
		}
		if (ctx->has_title_page) {
			strbuf_puts(&sb, "    <itemref idref=\"titlepage\" />\n");
		}
		for (size_t i = 0; i < ctx->chapter_count; ++i) {
			strbuf_printf(&sb, "    <itemref idref=\"%s\" />\n", ctx->chapters[i].id);
		}
		strbuf_puts(&sb, "  </spine>\n");
		strbuf_puts(&sb, "</package>\n");

	} else {
		/* EPUB 2 OPF */
		strbuf_puts(&sb, "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"2.0\" unique-identifier=\"book-id\">\n");
		strbuf_puts(&sb, "  <metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:opf=\"http://www.idpf.org/2007/opf\">\n");
		strbuf_puts(&sb, "    <dc:identifier id=\"book-id\" opf:scheme=\"UUID\">");
		strbuf_xml_escape_cstr(&sb, ctx->meta.identifier);
		strbuf_puts(&sb, "</dc:identifier>\n");
		strbuf_puts(&sb, "    <dc:title>");
		strbuf_xml_escape(&sb, ctx->meta.title, strlen(ctx->meta.title));
		strbuf_puts(&sb, "</dc:title>\n");
		strbuf_puts(&sb, "    <dc:language>");
		strbuf_xml_escape_cstr(&sb, lang);
		strbuf_puts(&sb, "</dc:language>\n");
		strbuf_puts(&sb, "    <dc:creator opf:role=\"aut\">");
		strbuf_xml_escape(&sb, ctx->meta.author, strlen(ctx->meta.author));
		strbuf_puts(&sb, "</dc:creator>\n");
		if (ctx->meta.date[0]) {
			strbuf_puts(&sb, "    <dc:date>");
			strbuf_xml_escape_cstr(&sb, ctx->meta.date);
			strbuf_puts(&sb, "</dc:date>\n");
		}
		if (ctx->meta.publisher[0]) {
			strbuf_puts(&sb, "    <dc:publisher>");
			strbuf_xml_escape(&sb, ctx->meta.publisher, strlen(ctx->meta.publisher));
			strbuf_puts(&sb, "</dc:publisher>\n");
		}
		if (ctx->meta.rights[0]) {
			strbuf_puts(&sb, "    <dc:rights>");
			strbuf_xml_escape(&sb, ctx->meta.rights, strlen(ctx->meta.rights));
			strbuf_puts(&sb, "</dc:rights>\n");
		}
		if (ctx->meta.description[0]) {
			strbuf_puts(&sb, "    <dc:description>");
			strbuf_xml_escape(&sb, ctx->meta.description, strlen(ctx->meta.description));
			strbuf_puts(&sb, "</dc:description>\n");
		}
		if (cover_img) {
			strbuf_printf(&sb, "    <meta name=\"cover\" content=\"%s\" />\n", cover_img->id);
		}
		strbuf_puts(&sb, "  </metadata>\n");

		strbuf_puts(&sb, "  <manifest>\n");
		strbuf_puts(&sb, "    <item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\" />\n");
		strbuf_puts(&sb, "    <item id=\"css\" href=\"stylesheet.css\" media-type=\"text/css\" />\n");
		if (cover_img) {
			strbuf_puts(&sb, "    <item id=\"cover\" href=\"cover.xhtml\" media-type=\"application/xhtml+xml\" />\n");
		}
		if (ctx->has_title_page) {
			strbuf_puts(&sb, "    <item id=\"titlepage\" href=\"titlepage.xhtml\" media-type=\"application/xhtml+xml\" />\n");
		}
		for (size_t i = 0; i < ctx->chapter_count; ++i) {
			strbuf_printf(&sb, "    <item id=\"%s\" href=\"%s\" media-type=\"application/xhtml+xml\" />\n",
						  ctx->chapters[i].id, ctx->chapters[i].filename);
		}
		for (size_t i = 0; i < ctx->image_count; ++i) {
			strbuf_printf(&sb, "    <item id=\"%s\" href=\"%s\" media-type=\"%s\" />\n",
						  ctx->images[i].id, ctx->images[i].filename, ctx->images[i].media_type);
		}
		strbuf_puts(&sb, "  </manifest>\n");

		strbuf_puts(&sb, "  <spine toc=\"ncx\">\n");
		if (cover_img) {
			strbuf_puts(&sb, "    <itemref idref=\"cover\" />\n");
		}
		if (ctx->has_title_page) {
			strbuf_puts(&sb, "    <itemref idref=\"titlepage\" />\n");
		}
		for (size_t i = 0; i < ctx->chapter_count; ++i) {
			strbuf_printf(&sb, "    <itemref idref=\"%s\" />\n", ctx->chapters[i].id);
		}
		strbuf_puts(&sb, "  </spine>\n");

		strbuf_puts(&sb, "  <guide>\n");
		if (cover_img) {
			strbuf_puts(&sb, "    <reference type=\"cover\" title=\"Cover\" href=\"cover.xhtml\" />\n");
		}
		if (ctx->has_title_page) {
			strbuf_puts(&sb, "    <reference type=\"title-page\" title=\"Title Page\" href=\"titlepage.xhtml\" />\n");
		}
		if (ctx->chapter_count > 0) {
			strbuf_printf(&sb, "    <reference type=\"text\" title=\"Start\" href=\"%s\" />\n", ctx->chapters[0].filename);
		}
		strbuf_puts(&sb, "  </guide>\n");
		strbuf_puts(&sb, "</package>\n");
	}

	return sb.data;
}

static const char *get_default_epub_css(void)
{
	return "@charset \"utf-8\";\n"
		   "body {\n"
		   "  margin: 5% 5%;\n"
		   "  font-family: Georgia, serif;\n"
		   "  line-height: 1.6;\n"
		   "  text-align: justify;\n"
		   "  color: #111;\n"
		   "}\n"
		   "h1, h2, h3, h4, h5, h6 {\n"
		   "  font-family: system-ui, -apple-system, sans-serif;\n"
		   "  font-weight: bold;\n"
		   "  line-height: 1.25;\n"
		   "  break-after: avoid;\n"
		   "  page-break-after: avoid;\n"
		   "  margin-top: 1.5em;\n"
		   "  margin-bottom: 0.5em;\n"
		   "}\n"
		   "h1 { font-size: 1.85em; margin-top: 0.5em; }\n"
		   "section.titlepage { margin-top: 18%; text-align: center; }\n"
		   "section.titlepage h1 { font-size: 2.2em; margin-bottom: 0.6em; }\n"
		   "section.titlepage p { margin: 0.35em 0; text-align: center; }\n"
		   "section.titlepage .description { font-style: italic; margin: 1em 2em; }\n"
		   "h2 { font-size: 1.45em; }\n"
		   "h3 { font-size: 1.2em; }\n"
		   "p { margin: 0 0 0.85em 0; }\n"
		   "blockquote {\n"
		   "  margin: 1.2em 1.5em;\n"
		   "  padding-left: 1em;\n"
		   "  border-left: 3px solid #0366d6;\n"
		   "  color: #444;\n"
		   "  font-style: italic;\n"
		   "}\n"
		   "dl { margin: 0.85em 0; }\n"
		   "dt { font-weight: bold; margin-top: 0.5em; }\n"
		   "dd { margin-left: 2em; margin-bottom: 0.25em; }\n"
		   "div.mde-indent { margin-left: 2em; }\n"
		   "pre {\n"
		   "  background-color: #f6f8fa;\n"
		   "  padding: 0.85em 1em;\n"
		   "  border-radius: 5px;\n"
		   "  font-family: monospace;\n"
		   "  font-size: 0.9em;\n"
		   "  white-space: pre-wrap;\n"
		   "  word-break: break-all;\n"
		   "}\n"
		   "code {\n"
		   "  font-family: monospace;\n"
		   "  font-size: 0.9em;\n"
		   "  background-color: #f6f8fa;\n"
		   "  padding: 0.15em 0.35em;\n"
		   "  border-radius: 3px;\n"
		   "}\n"
		   "pre code { background-color: transparent; padding: 0; }\n"
		   "table { border-collapse: collapse; width: 100%; margin: 1.2em 0; }\n"
		   "th, td { border: 1px solid #ccc; padding: 0.4em 0.6em; text-align: left; }\n"
		   "th { background-color: #f6f8fa; font-weight: bold; }\n"
		   "ul, ol { margin: 0.85em 0; padding-left: 2em; }\n"
		   "li { margin-bottom: 0.25em; }\n"
		   "ul.task-list { list-style: none; padding-left: 1.2em; }\n"
		   "hr { border: none; border-top: 1px solid #ddd; margin: 2em 0; }\n"
		   "a { color: #0366d6; text-decoration: underline; }\n"
		   ".noteref { text-decoration: none; font-size: 0.8em; vertical-align: super; }\n"
		   ".footnote { font-size: 0.85em; border-top: 1px solid #eee; margin-top: 2em; padding-top: 0.5em; }\n"
		   ".fnback { text-decoration: none; margin-left: 0.4em; }\n"
		   "img { max-width: 100%; height: auto; }\n"
		   "img.math-inline { height: 1.15em; width: auto; vertical-align: middle; }\n"
		   "img.math-display { display: block; margin: 0.9em auto; max-width: 100%; height: auto; }\n"
		   "div.math-display { text-align: center; margin: 0.9em 0; }\n";
}

/* =========================================================================
 * ZIP Packaging Engine using libzip
 * ========================================================================= */

static bool zip_add_memory(zip_t *za, const char *entry_name, const void *data, size_t len, int comp_method)
{
	zip_source_t *s = zip_source_buffer(za, data, len, 0);
	if (!s) return false;
	zip_int64_t idx = zip_file_add(za, entry_name, s, ZIP_FL_OVERWRITE);
	if (idx < 0) {
		zip_source_free(s);
		return false;
	}
	if (comp_method == ZIP_CM_STORE) {
		zip_set_file_compression(za, (zip_uint64_t)idx, ZIP_CM_STORE, 0);
	}
	return true;
}

static bool zip_add_disk_file(zip_t *za, const char *entry_name, const char *disk_path)
{
	if (!za || !entry_name || !disk_path || !disk_path[0]) return false;
	struct stat st;
	if (stat(disk_path, &st) != 0 || !S_ISREG(st.st_mode)) {
		return false;
	}
	zip_source_t *s = zip_source_file(za, disk_path, 0, 0);
	if (!s) return false;
	zip_int64_t idx = zip_file_add(za, entry_name, s, ZIP_FL_OVERWRITE);
	if (idx < 0) {
		zip_source_free(s);
		return false;
	}
	return true;
}

/* =========================================================================
 * Master EPUB Conversion Implementation
 * ========================================================================= */

static void report_progress(const EpubOptions *opts, int step, int total, const char *msg)
{
	if (opts && opts->progress_cb) {
		opts->progress_cb(step, total, msg, opts->user_data);
	}
}

static void free_book_context(EpubBookContext *ctx, char **chapter_htmls,
							  char *nav_html, char *toc_ncx, char *package_opf)
{
	if (!ctx) return;
	if (chapter_htmls) {
		for (size_t i = 0; i < ctx->chapter_count; ++i) free(chapter_htmls[i]);
		free(chapter_htmls);
	}
	free(nav_html);
	free(toc_ncx);
	free(package_opf);
	for (size_t i = 0; i < ctx->chapter_count; ++i) {
		strbuf_free(&ctx->chapters[i].body);
		for (size_t f = 0; f < ctx->chapters[i].footnote_count; ++f) {
			free(ctx->chapters[i].footnotes[f].text_xhtml);
		}
	}
	if (ctx->doc_refs) {
		for (size_t d = 0; d < ctx->doc_count; ++d) {
			export_ref_table_free(&ctx->doc_refs[d]);
		}
		free(ctx->doc_refs);
	}
	free(ctx->doc_start_ch);
	free(ctx->doc_start_line);
	free(ctx->heading_targets);
	free(ctx->fn_locs);
	free(ctx->images);
	export_math_cache_free(&ctx->math);
	free(ctx);
}

bool export_builtin_epub(const ExportDocList *docs, const char *out_path,
						 const EpubOptions *user_opts, char *err_msg, size_t err_cap)
{
	if (!docs || docs->count == 0 || !out_path || !out_path[0]) {
		set_str(err_msg, err_cap, "Invalid document list or empty output path");
		return false;
	}

	EpubOptions opts;
	if (user_opts) {
		opts = *user_opts;
	} else {
		epub_options_init(&opts);
	}

	EpubBookContext *ctx = (EpubBookContext *)calloc(1, sizeof(EpubBookContext));
	if (!ctx) {
		set_str(err_msg, err_cap, "Out of memory allocating EPUB context");
		return false;
	}
	ctx->version = opts.version;

	/* Step 1: Parse metadata & front matter */
	report_progress(&opts, 1, 6, "Parsing Markdown & extracting metadata");

	size_t body_start = 0;
	EpubMetadata yaml_meta;
	memset(&yaml_meta, 0, sizeof(yaml_meta));
	bool has_yaml = epub_parse_front_matter(docs->nodes[0].buf, &yaml_meta, &body_start);
	ctx->has_title_page = has_yaml;
	ctx->titlepage_author = (has_yaml && yaml_meta.author[0]) || opts.meta.author[0];
	ctx->titlepage_date = (has_yaml && yaml_meta.date[0]) || opts.meta.date[0];

	/* Merge metadata: CLI/user_opts override YAML front matter */
	ctx->meta = has_yaml ? yaml_meta : opts.meta;
	if (opts.meta.title[0]) snprintf(ctx->meta.title, sizeof(ctx->meta.title), "%s", opts.meta.title);
	if (opts.meta.author[0]) snprintf(ctx->meta.author, sizeof(ctx->meta.author), "%s", opts.meta.author);
	if (opts.meta.language[0]) snprintf(ctx->meta.language, sizeof(ctx->meta.language), "%s", opts.meta.language);
	if (opts.meta.identifier[0]) snprintf(ctx->meta.identifier, sizeof(ctx->meta.identifier), "%s", opts.meta.identifier);
	if (opts.meta.date[0]) snprintf(ctx->meta.date, sizeof(ctx->meta.date), "%s", opts.meta.date);
	if (opts.meta.publisher[0]) snprintf(ctx->meta.publisher, sizeof(ctx->meta.publisher), "%s", opts.meta.publisher);
	if (opts.meta.rights[0]) snprintf(ctx->meta.rights, sizeof(ctx->meta.rights), "%s", opts.meta.rights);
	if (opts.meta.description[0]) snprintf(ctx->meta.description, sizeof(ctx->meta.description), "%s", opts.meta.description);
	if (opts.meta.cover_path[0]) snprintf(ctx->meta.cover_path, sizeof(ctx->meta.cover_path), "%s", opts.meta.cover_path);
	if (opts.meta.css_path[0]) snprintf(ctx->meta.css_path, sizeof(ctx->meta.css_path), "%s", opts.meta.css_path);

	/* Fallbacks */
	if (!ctx->meta.title[0]) {
		if (docs->nodes[0].title[0]) {
			snprintf(ctx->meta.title, sizeof(ctx->meta.title), "%s", docs->nodes[0].title);
		} else {
			snprintf(ctx->meta.title, sizeof(ctx->meta.title), "Untitled Document");
		}
	}
	if (!ctx->meta.author[0]) {
		const char *user = getenv("USER");
		snprintf(ctx->meta.author, sizeof(ctx->meta.author), "%s", user ? user : "Anonymous");
	}
	if (!ctx->meta.language[0]) {
		snprintf(ctx->meta.language, sizeof(ctx->meta.language), "en");
	}
	if (!ctx->meta.identifier[0]) {
		generate_uuid(ctx->meta.identifier, sizeof(ctx->meta.identifier));
	}
	if (!ctx->meta.date[0]) {
		time_t t = time(NULL);
		struct tm tm_utc;
		gmtime_r(&t, &tm_utc);
		strftime(ctx->meta.date, sizeof(ctx->meta.date), "%Y-%m-%d", &tm_utc);
	}

	/* Step 2: Two-pass chapter planning & XHTML conversion (enables forward links & cross-chapter footnotes) */
	report_progress(&opts, 2, 6, "Splitting document into chapters");

	if (!prescan_book_layout(ctx, docs, body_start, opts.split_h1)) {
		set_str(err_msg, err_cap, "Out of memory planning EPUB chapters");
		free_book_context(ctx, NULL, NULL, NULL, NULL);
		return false;
	}

	epub_set_warning(NULL);
	epub_collect_math(ctx, docs);
	if (ctx->math.count > 0) {
		char missing[128];
		if (export_math_missing_tools(missing, sizeof(missing))) {
			char warn[512];
			snprintf(warn, sizeof(warn),
				 "%s; exporting math as source instead of PNG images",
				 missing);
			epub_set_warning(warn);
			report_progress(&opts, 2, 6, "Skipping LaTeX math rendering (tools unavailable)");
		} else {
			report_progress(&opts, 2, 6, "Rendering LaTeX math to PNG images");
			(void)export_math_cache_render(&ctx->math);
			bool any_rendered = false;
			for (size_t i = 0; i < ctx->math.count; ++i) {
				if (ctx->math.items[i].rendered) {
					any_rendered = true;
					break;
				}
			}
			if (!any_rendered) {
				epub_set_warning("LaTeX math could not be rendered; exporting math as source instead of PNG images");
			}
		}
	}

	ctx->active_ch_idx = 0;
	for (size_t d = 0; d < docs->count; ++d) {
		process_doc_lines(ctx, docs, d, ctx->doc_start_line[d], opts.split_h1);
	}
	ensure_first_chapter_heading(ctx);

	if (ctx->chapter_count == 0) {
		set_str(err_msg, err_cap, "Document contains no content to export");
		free_book_context(ctx, NULL, NULL, NULL, NULL);
		return false;
	}

	/* Register cover image if specified and exists */
	if (ctx->meta.cover_path[0]) {
		bundle_image_file(ctx, docs->nodes[0].base_dir, ctx->meta.cover_path, strlen(ctx->meta.cover_path), true);
	}

	/* Step 3: Generate complete XHTML for each chapter */
	report_progress(&opts, 3, 6, "Generating XHTML chapter documents");

	char **chapter_htmls = (char **)calloc(ctx->chapter_count, sizeof(char *));
	if (!chapter_htmls) {
		set_str(err_msg, err_cap, "Out of memory generating chapter XHTML");
		free_book_context(ctx, NULL, NULL, NULL, NULL);
		return false;
	}
	for (size_t i = 0; i < ctx->chapter_count; ++i) {
		chapter_htmls[i] = build_chapter_complete_xhtml(ctx, i);
		if (!chapter_htmls[i]) {
			set_str(err_msg, err_cap, "Out of memory generating chapter XHTML");
			free_book_context(ctx, chapter_htmls, NULL, NULL, NULL);
			return false;
		}
	}

	/* Step 4: Generate Navigation, Cover & TOC */
	report_progress(&opts, 4, 6, "Generating navigation documents (nav.xhtml & toc.ncx)");

	const EpubBundledImage *cover_img = find_cover_image(ctx);
	char *cover_html = cover_img ? build_cover_xhtml(ctx, cover_img) : NULL;
	char *title_html = ctx->has_title_page ? build_titlepage_xhtml(ctx) : NULL;
	char *nav_html = (ctx->version == EPUB_VERSION_3) ? build_nav_xhtml(ctx) : NULL;
	char *toc_ncx = build_toc_ncx(ctx);

	/* Step 5: Build package.opf and container.xml */
	report_progress(&opts, 5, 6, "Building package manifest & metadata (package.opf)");

	char *package_opf = build_package_opf(ctx);
	if ((ctx->version == EPUB_VERSION_3 && !nav_html) || !toc_ncx || !package_opf ||
	    (ctx->has_title_page && !title_html)) {
		set_str(err_msg, err_cap, "Out of memory generating EPUB metadata");
		free(cover_html);
		free(title_html);
		free_book_context(ctx, chapter_htmls, nav_html, toc_ncx, package_opf);
		return false;
	}
	const char *container_xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
								"<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n"
								"  <rootfiles>\n"
								"    <rootfile full-path=\"EPUB/package.opf\" media-type=\"application/oebps-package+xml\"/>\n"
								"  </rootfiles>\n"
								"</container>\n";

	/* Step 6: Create ZIP archive using libzip */
	report_progress(&opts, 6, 6, "Packaging EPUB archive with libzip");

	int zerr = 0;
	zip_t *za = zip_open(out_path, ZIP_CREATE | ZIP_TRUNCATE, &zerr);
	if (!za) {
		zip_error_t ze;
		zip_error_init_with_code(&ze, zerr);
		set_str(err_msg, err_cap, zip_error_strerror(&ze));
		zip_error_fini(&ze);

		free(cover_html);
		free(title_html);
		free_book_context(ctx, chapter_htmls, nav_html, toc_ncx, package_opf);
		return false;
	}

	/* 1. mimetype: MUST be first entry, uncompressed */
	const char *mimetype_str = "application/epub+zip";
	if (!zip_add_memory(za, "mimetype", mimetype_str, 20, ZIP_CM_STORE)) {
		set_str(err_msg, err_cap, "Failed to write mimetype entry to zip");
		zip_discard(za);
		goto cleanup_fail;
	}

	/* 2. META-INF/container.xml */
	if (!zip_add_memory(za, "META-INF/container.xml", container_xml, strlen(container_xml), ZIP_CM_DEFLATE)) {
		set_str(err_msg, err_cap, "Failed to write container.xml entry to zip");
		zip_discard(za);
		goto cleanup_fail;
	}

	/* 3. EPUB/package.opf */
	if (!zip_add_memory(za, "EPUB/package.opf", package_opf, strlen(package_opf), ZIP_CM_DEFLATE)) {
		set_str(err_msg, err_cap, "Failed to write package.opf entry to zip");
		zip_discard(za);
		goto cleanup_fail;
	}

	/* 4. EPUB/nav.xhtml (for EPUB 3) */
	if (nav_html) {
		if (!zip_add_memory(za, "EPUB/nav.xhtml", nav_html, strlen(nav_html), ZIP_CM_DEFLATE)) {
			set_str(err_msg, err_cap, "Failed to write nav.xhtml entry to zip");
			zip_discard(za);
			goto cleanup_fail;
		}
	}

	/* 5. EPUB/toc.ncx */
	if (!zip_add_memory(za, "EPUB/toc.ncx", toc_ncx, strlen(toc_ncx), ZIP_CM_DEFLATE)) {
		set_str(err_msg, err_cap, "Failed to write toc.ncx entry to zip");
		zip_discard(za);
		goto cleanup_fail;
	}

	/* 6. EPUB/stylesheet.css */
	if (ctx->meta.css_path[0]) {
		char abs_css[PATH_MAX];
		bool css_path_ok = true;
		if (ctx->meta.css_path[0] == '/') {
			set_str(abs_css, sizeof(abs_css), ctx->meta.css_path);
		} else if (docs->nodes[0].base_dir[0] != '\0') {
			char combined[PATH_MAX * 2];
			int cn = snprintf(combined, sizeof(combined), "%s/%s", docs->nodes[0].base_dir, ctx->meta.css_path);
			if (cn < 0 || (size_t)cn >= sizeof(abs_css)) {
				css_path_ok = false;
			} else {
				set_str(abs_css, sizeof(abs_css), combined);
			}
		} else {
			set_str(abs_css, sizeof(abs_css), ctx->meta.css_path);
		}
		if (!css_path_ok || !zip_add_disk_file(za, "EPUB/stylesheet.css", abs_css)) {
			const char *def_css = get_default_epub_css();
			if (!zip_add_memory(za, "EPUB/stylesheet.css", def_css, strlen(def_css), ZIP_CM_DEFLATE)) {
				set_str(err_msg, err_cap, "Failed to write stylesheet.css entry to zip");
				zip_discard(za);
				goto cleanup_fail;
			}
		}
	} else {
		const char *def_css = get_default_epub_css();
		if (!zip_add_memory(za, "EPUB/stylesheet.css", def_css, strlen(def_css), ZIP_CM_DEFLATE)) {
			set_str(err_msg, err_cap, "Failed to write stylesheet.css entry to zip");
			zip_discard(za);
			goto cleanup_fail;
		}
	}

	/* 7. Cover Page (if cover image bundled), Title Page & Chapters */
	if (cover_html) {
		if (!zip_add_memory(za, "EPUB/cover.xhtml", cover_html, strlen(cover_html), ZIP_CM_DEFLATE)) {
			set_str(err_msg, err_cap, "Failed to write cover.xhtml entry to zip");
			zip_discard(za);
			goto cleanup_fail;
		}
	}
	if (title_html) {
		if (!zip_add_memory(za, "EPUB/titlepage.xhtml", title_html, strlen(title_html), ZIP_CM_DEFLATE)) {
			set_str(err_msg, err_cap, "Failed to write titlepage.xhtml entry to zip");
			zip_discard(za);
			goto cleanup_fail;
		}
	}
	for (size_t i = 0; i < ctx->chapter_count; ++i) {
		char ch_entry[128];
		snprintf(ch_entry, sizeof(ch_entry), "EPUB/%s", ctx->chapters[i].filename);
		if (!zip_add_memory(za, ch_entry, chapter_htmls[i], strlen(chapter_htmls[i]), ZIP_CM_DEFLATE)) {
			set_str(err_msg, err_cap, "Failed to write chapter entry to zip");
			zip_discard(za);
			goto cleanup_fail;
		}
	}

	/* 8. Bundled Images */
	for (size_t i = 0; i < ctx->image_count; ++i) {
		char img_entry[160];
		snprintf(img_entry, sizeof(img_entry), "EPUB/%s", ctx->images[i].filename);
		if (!zip_add_disk_file(za, img_entry, ctx->images[i].disk_path)) {
			set_str(err_msg, err_cap, "Failed to bundle image entry into EPUB zip");
			zip_discard(za);
			goto cleanup_fail;
		}
	}

	/* Close and flush archive to disk */
	if (zip_close(za) < 0) {
		set_str(err_msg, err_cap, "Failed to finalize and write EPUB zip archive");
		zip_discard(za);
		goto cleanup_fail;
	}

	free(cover_html);
	free(title_html);
	free_book_context(ctx, chapter_htmls, nav_html, toc_ncx, package_opf);
	return true;

cleanup_fail:
	free(cover_html);
	free(title_html);
	free_book_context(ctx, chapter_htmls, nav_html, toc_ncx, package_opf);
	return false;
}

bool epub_convert_buffer(const Buffer *buf, const char *out_path, const EpubOptions *opts,
						 char *err_msg, size_t err_cap)
{
	if (!buf || !out_path || !out_path[0]) {
		set_str(err_msg, err_cap, "Invalid buffer or empty destination path");
		return false;
	}

	EpubOptions real_opts;
	if (opts) real_opts = *opts;
	else epub_options_init(&real_opts);

	ExportDocList docs;
	if (!export_doc_list_collect(&docs, buf, real_opts.include_linked)) {
		set_str(err_msg, err_cap, "Failed to collect document and linked files");
		return false;
	}

	bool ok = export_builtin_epub(&docs, out_path, &real_opts, err_msg, err_cap);
	export_doc_list_free(&docs);
	return ok;
}

bool epub_convert_file(const char *in_md_path, const char *out_epub_path, const EpubOptions *opts,
					   char *err_msg, size_t err_cap)
{
	if (!in_md_path || !in_md_path[0]) {
		set_str(err_msg, err_cap, "Missing input Markdown file path");
		return false;
	}

	char default_out[PATH_MAX];
	if (!out_epub_path || !out_epub_path[0]) {
		export_default_path(in_md_path, EXPORT_EPUB, default_out, sizeof(default_out));
		out_epub_path = default_out;
	}

	Buffer buf;
	buffer_init(&buf);
	if (!buffer_load(&buf, in_md_path)) {
		set_str(err_msg, err_cap, "Cannot open or read input Markdown file");
		buffer_free(&buf);
		return false;
	}

	bool ok = epub_convert_buffer(&buf, out_epub_path, opts, err_msg, err_cap);
	buffer_free(&buf);
	return ok;
}
