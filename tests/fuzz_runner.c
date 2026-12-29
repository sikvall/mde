/**
 * @file fuzz_runner.c
 * @brief Lightweight automated fuzz testing harness for Markdown lexer and UTF-8 helpers.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "markdown.h"
#include "utf8.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <locale.h>

static uint64_t g_rng_state = 0x9E3779B97F4A7C15ULL;

static uint64_t xorshift64(void)
{
	uint64_t x = g_rng_state;
	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	g_rng_state = x;
	return x;
}

static void fuzz_line(const char *buf, size_t len, MdFenceState *fence)
{
	/* 1. Markdown lexer with persistent fence state */
	MdParsedLine pl;
	md_parse_line_state(buf, len, fence, &pl);
	for (size_t i = 0; i < pl.span_count; ++i) {
		if (pl.spans[i].start > pl.spans[i].end || pl.spans[i].end > len) {
			fprintf(stderr, "FUZZ FAILURE: span out of bounds [%zu, %zu) for len=%zu\n",
				pl.spans[i].start, pl.spans[i].end, len);
			md_parsed_line_free(&pl);
			exit(1);
		}
	}
	md_parsed_line_free(&pl);

	/* 2. Heading slugifier (both UTF-8 and ASCII transliteration modes) */
	char slug[128];
	md_slug_set_ascii_translit(false);
	md_slugify_heading(buf, len, slug, sizeof(slug));
	md_slug_set_ascii_translit(true);
	md_slugify_heading(buf, len, slug, sizeof(slug));
	md_slug_set_ascii_translit(false);

	/* 3. Smart typography */
	char smart[512];
	size_t slen = md_smart_typography(buf, len, smart, sizeof(smart));
	if (slen >= sizeof(smart)) {
		fprintf(stderr, "FUZZ FAILURE: smart typography overflow\n");
		exit(1);
	}

	/* 4. UTF-8 helpers on arbitrary/degenerate byte sequences */
	(void)utf8_visual_width(buf, len);
	(void)utf8_visual_width_tabs(buf, len, 4);
	(void)utf8_codepoint_count(buf, len);
	size_t off = 0;
	size_t steps = 0;
	while (off < len) {
		size_t next = utf8_next_char(buf, off, len);
		if (next <= off || next > len) {
			fprintf(stderr, "FUZZ FAILURE: utf8_next_char invalid advance %zu -> %zu (len=%zu)\n",
				off, next, len);
			exit(1);
		}
		off = next;
		if (++steps > len + 1) {
			fprintf(stderr, "FUZZ FAILURE: utf8_next_char infinite loop\n");
			exit(1);
		}
	}
	off = len;
	steps = 0;
	while (off > 0) {
		size_t prev = utf8_prev_char(buf, off);
		if (prev >= off) {
			fprintf(stderr, "FUZZ FAILURE: utf8_prev_char invalid retreat %zu -> %zu\n",
				off, prev);
			exit(1);
		}
		off = prev;
		if (++steps > len + 1) {
			fprintf(stderr, "FUZZ FAILURE: utf8_prev_char infinite loop\n");
			exit(1);
		}
	}
	for (int col = 0; col <= 16; col += 4) {
		size_t b = utf8_col_to_byte(buf, col);
		if (b > len) {
			fprintf(stderr, "FUZZ FAILURE: utf8_col_to_byte out of range %zu > %zu\n", b, len);
			exit(1);
		}
		(void)utf8_byte_to_col(buf, b);
	}
}

int main(int argc, char **argv)
{
	setlocale(LC_ALL, "");
	size_t iterations = 20000;
	if (argc > 1) {
		long v = strtol(argv[1], NULL, 10);
		if (v > 0 && v <= 1000000) iterations = (size_t)v;
	}

	static const char *const k_corpus[] = {
		"",
		"#",
		"###### Heading --- with \"quotes\" and 'apostrophe'...",
		"```c",
		"~~~~python",
		"***___~~~```[[[((()))]]]<<<>>>",
		"[link](http://example.com/(a)(b))",
		"![alt](img.png) [^fn1]: footnote",
		"| a \\| b | c |",
		"| :---: | ---: |",
		": Indented block line",
		":: Double indented :: still body",
		": : Spaced multi-colon indent",
		":emoji: plain paragraph",
		"\xEF\xBB\xBF---",
		"\xFF\xFE\x80\xC0\xE0\xF0\xF8\xFC",
		"ÅÄÖ åäö éèêë ß æ œ 日本語",
		"\\\\\\\\\\\\\\\\\\\\\\\\\\\\\\\\",
		"[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[",
		"********************************"
	};

	MdFenceState fence;
	memset(&fence, 0, sizeof(fence));

	for (size_t i = 0; i < sizeof(k_corpus) / sizeof(k_corpus[0]); ++i) {
		fuzz_line(k_corpus[i], strlen(k_corpus[i]), &fence);
	}

	static const char k_md_chars[] =
		"abcABC0123 \t#*_-~`[]()!<>|\\\"'.,:/^@\xC3\xA5\xE2\x80\x94\xFF\x80";
	const size_t k_md_len = sizeof(k_md_chars) - 1;

	char buf[513];
	for (size_t iter = 0; iter < iterations; ++iter) {
		size_t len = (size_t)(xorshift64() % 256);
		int mode = (int)(xorshift64() % 3);
		for (size_t j = 0; j < len; ++j) {
			if (mode == 0) {
				/* Markdown-heavy bias */
				buf[j] = k_md_chars[xorshift64() % k_md_len];
			} else if (mode == 1) {
				/* Arbitrary non-NUL bytes (including invalid UTF-8) */
				buf[j] = (char)(1 + (xorshift64() % 255));
			} else {
				/* Mixed ASCII + high-bit UTF-8 stress */
				if (xorshift64() & 1) {
					buf[j] = (char)(0x80u + (xorshift64() % 128u));
				} else {
					buf[j] = k_md_chars[xorshift64() % k_md_len];
				}
			}
		}
		buf[len] = '\0';
		if (iter % 64 == 0) {
			memset(&fence, 0, sizeof(fence));
		}
		fuzz_line(buf, len, &fence);
	}

	printf("Fuzz harness passed %zu randomized + corpus iterations with 0 failures.\n", iterations);
	return 0;
}
