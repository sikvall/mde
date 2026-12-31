/**
 * @file export_html.c
 * @brief Built-in HTML5 export backend supporting single- and multi-file Markdown documents.
 */

#define _POSIX_C_SOURCE 200809L
#include "export_internal.h"

/** @brief Write HTML5-escaped text to the output stream. */
static void html_escape(FILE *f, const char *s, size_t len)
{
	for (size_t i = 0; i < len; ++i) {
		switch (s[i]) {
		case '&':  fputs("&amp;", f);  break;
		case '<':  fputs("&lt;", f);   break;
		case '>':  fputs("&gt;", f);   break;
		case '"':  fputs("&quot;", f); break;
		default:   fputc(s[i], f);     break;
		}
	}
}

/** @brief Write smart-typography HTML5-escaped prose text. */
static void html_escape_smart(FILE *f, const char *s, size_t len)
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
		html_escape(f, dst, out_len);
	} else {
		html_escape(f, s, len);
	}
	free(heap_buf);
}

/** @brief Open or close HTML emphasis tags for a Markdown delimiter span. */
static bool html_toggle_emph_marker(FILE *f, MdTokenType type,
				    int *bold, int *italic, int *bold_italic, int *strike)
{
	if (type == MD_BOLD_MARKER) {
		if (*bold > 0) { fputs("</strong>", f); (*bold)--; }
		else { fputs("<strong>", f); (*bold)++; }
		return true;
	}
	if (type == MD_ITALIC_MARKER) {
		if (*italic > 0) { fputs("</em>", f); (*italic)--; }
		else { fputs("<em>", f); (*italic)++; }
		return true;
	}
	if (type == MD_BOLD_ITALIC_MARKER) {
		if (*bold_italic > 0) { fputs("</em></strong>", f); (*bold_italic)--; }
		else { fputs("<strong><em>", f); (*bold_italic)++; }
		return true;
	}
	if (type == MD_STRIKE_MARKER) {
		if (*strike > 0) { fputs("</del>", f); (*strike)--; }
		else { fputs("<del>", f); (*strike)++; }
		return true;
	}
	return false;
}

/** @brief Emit inline Markdown spans as HTML5 elements, rewriting internal linked `.md` URLs. */
static void html_write_spans(FILE *f, const char *raw, const MdParsedLine *pl,
							 size_t start_idx, size_t end_idx,
							 const ExportDocList *docs, size_t doc_idx,
							 const ExportRefTable *refs)
{
	size_t s = start_idx;
	int bold = 0, italic = 0, bold_italic = 0, strike = 0;
	while (s < end_idx) {
		MdSpan sp = pl->spans[s];

		if (html_toggle_emph_marker(f, sp.type, &bold, &italic, &bold_italic, &strike)) {
			s++;
			continue;
		}

		if (is_skipped_export_marker(sp.type)) {
			s++;
			continue;
		}

		if (sp.type == MD_FOOTNOTE_REF) {
			fputs("<sup><a href=\"#fn-", f);
			const char *fn = raw + sp.start + 2;
			size_t fn_len = (sp.end > sp.start + 3) ? (sp.end - sp.start - 3) : 0;
			html_escape(f, fn, fn_len);
			fputs("\">[", f);
			html_escape(f, fn, fn_len);
			fputs("]</a></sup>", f);
			s++;
			continue;
		}

		if (sp.type == MD_AUTO_LINK) {
			const char *url = raw + sp.start;
			size_t ulen = sp.end - sp.start;
			fputs("<a href=\"", f);
			html_escape(f, url, ulen);
			fputs("\">", f);
			html_escape(f, url, ulen);
			fputs("</a>", f);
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
				if (resolved) { url = resolved; url_len = strlen(resolved); }
			}
			fputs("<img src=\"", f);
			html_escape(f, url, url_len);
			fputs("\" alt=\"", f);
			html_escape(f, alt, alt_len);
			fputs("\">", f);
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
				if (resolved) { url = resolved; url_len = strlen(resolved); }
			}

			char frag[128] = {0};
			ssize_t target_idx = find_linked_doc_index(docs, doc_idx, url, url_len, frag, sizeof(frag));
			fputs("<a href=\"", f);
			if (target_idx >= 0) {
				if (frag[0]) {
					char slug[128];
					slugify_heading(frag, strlen(frag), slug, sizeof(slug));
					fputc('#', f);
					const char *anch = slug[0] ? slug : docs->nodes[target_idx].anchor_id;
					html_escape(f, anch, strlen(anch));
				} else {
					fprintf(f, "#%s", docs->nodes[target_idx].anchor_id);
				}
			} else {
				html_escape(f, url, url_len);
			}
			fputs("\">", f);
			html_escape(f, ltext, ltext_len);
			fputs("</a>", f);
			continue;
		}

		const char *txt = raw + sp.start;
		size_t tlen = sp.end - sp.start;

		switch (sp.type) {
		case MD_BOLD_TEXT:
		case MD_ITALIC_TEXT:
		case MD_BOLD_ITALIC_TEXT:
		case MD_STRIKE_TEXT:
			html_escape_smart(f, txt, tlen);
			break;
		case MD_INLINE_CODE_TEXT:
			fputs("<code>", f); html_escape(f, txt, tlen); fputs("</code>", f);
			break;
		default:
			html_escape_smart(f, txt, tlen);
			break;
		}
		s++;
	}
	while (strike-- > 0) fputs("</del>", f);
	while (bold_italic-- > 0) fputs("</em></strong>", f);
	while (italic-- > 0) fputs("</em>", f);
	while (bold-- > 0) fputs("</strong>", f);
}

typedef enum {
	HTML_BLK_NONE, HTML_BLK_PARA, HTML_BLK_UL, HTML_BLK_OL,
	HTML_BLK_TASK, HTML_BLK_QUOTE, HTML_BLK_TABLE,
	HTML_BLK_DL, HTML_BLK_INDENT
} HtmlBlockState;

#define HTML_LIST_MAX_DEPTH 16

typedef struct {
	HtmlBlockState type;
	size_t indent;
} HtmlListLevel;

typedef struct {
	HtmlBlockState blk;
	HtmlListLevel stack[HTML_LIST_MAX_DEPTH];
	size_t depth;
	bool li_open;
	size_t indent_depth;
	bool indent_p_open;
	bool dd_open;
} HtmlBlockCtx;

static void html_open_list_tag(FILE *f, HtmlBlockState type)
{
	if (type == HTML_BLK_TASK) fputs("<ul class=\"task-list\">\n", f);
	else if (type == HTML_BLK_OL) fputs("<ol>\n", f);
	else fputs("<ul>\n", f);
}

static void html_close_list_tag(FILE *f, HtmlBlockState type)
{
	if (type == HTML_BLK_OL) fputs("</ol>\n", f);
	else fputs("</ul>\n", f);
}

/** @brief Close the currently open HTML block element (including nested lists) and reset state. */
static void html_close_block(FILE *f, HtmlBlockCtx *ctx)
{
	if (ctx->depth > 0) {
		while (ctx->depth > 0) {
			if (ctx->li_open) {
				fputs("</li>\n", f);
				ctx->li_open = false;
			}
			html_close_list_tag(f, ctx->stack[ctx->depth - 1].type);
			ctx->depth--;
			if (ctx->depth > 0) {
				fputs("</li>\n", f);
			}
		}
		ctx->blk = HTML_BLK_NONE;
		return;
	}
	switch (ctx->blk) {
	case HTML_BLK_PARA:  fputs("</p>\n", f);              break;
	case HTML_BLK_UL:
	case HTML_BLK_TASK:  fputs("</ul>\n", f);             break;
	case HTML_BLK_OL:    fputs("</ol>\n", f);             break;
	case HTML_BLK_QUOTE: fputs("</blockquote>\n", f);     break;
	case HTML_BLK_TABLE: fputs("</tbody>\n</table>\n", f); break;
	case HTML_BLK_DL:
		if (ctx->indent_p_open) {
			fputs("</p>\n", f);
			ctx->indent_p_open = false;
		}
		while (ctx->indent_depth > 0) {
			fputs("    </div>\n", f);
			ctx->indent_depth--;
		}
		if (ctx->dd_open) {
			fputs("</dd>\n", f);
			ctx->dd_open = false;
		}
		fputs("</dl>\n", f);
		break;
	case HTML_BLK_INDENT:
		if (ctx->indent_p_open) {
			fputs("</p>\n", f);
			ctx->indent_p_open = false;
		}
		while (ctx->indent_depth > 0) {
			fputs("</div>\n", f);
			ctx->indent_depth--;
		}
		break;
	case HTML_BLK_NONE:
	default:             break;
	}
	ctx->blk = HTML_BLK_NONE;
}

/** @brief Return true when the document body contains at least one H1 heading. */
static bool html_doc_has_h1(const Buffer *buf, size_t body_start)
{
	if (!buf) return false;
	bool in_code = false;
	char lang[32] = {0};
	size_t nlines = buffer_line_count(buf);
	for (size_t r = body_start; r < nlines; ++r) {
		const char *raw = buffer_line(buf, r);
		size_t len = buffer_line_len(buf, r);
		MdParsedLine pl;
		md_parse_line(raw, len, &in_code, lang, sizeof(lang), &pl);
		bool is_h1 = (pl.header_level == 1);
		md_parsed_line_free(&pl);
		if (is_h1) return true;
	}
	return false;
}

/** @brief Emit one optional title-page metadata line. */
static void html_emit_title_meta(FILE *f, const char *cls, const char *text)
{
	if (!f || !text || !text[0]) return;
	fprintf(f, "    <p class=\"%s\">", cls);
	html_escape(f, text, strlen(text));
	fputs("</p>\n", f);
}

/** @brief Write a publication title page from YAML front-matter fields. */
static void html_emit_title_page(FILE *f, const EpubMetadata *meta, const char *title)
{
	if (!f || !title) return;
	fputs("<section class=\"titlepage\">\n  <h1>", f);
	html_escape(f, title, strlen(title));
	fputs("</h1>\n", f);
	if (meta) {
		html_emit_title_meta(f, "description", meta->description);
		html_emit_title_meta(f, "author", meta->author);
		html_emit_title_meta(f, "publisher", meta->publisher);
		html_emit_title_meta(f, "date", meta->date);
		html_emit_title_meta(f, "rights", meta->rights);
	}
	fputs("</section>\n", f);
}

/** @brief Render a single document node's body lines as HTML5 markup. */
static void export_builtin_html_body(FILE *f, const ExportDocList *docs, size_t doc_idx)
{
	const Buffer *buf = docs->nodes[doc_idx].buf;
	EpubMetadata fm_meta;
	memset(&fm_meta, 0, sizeof(fm_meta));
	size_t body_start = 0;
	(void)epub_parse_front_matter(buf, &fm_meta, &body_start);

	ExportRefTable refs;
	export_ref_table_collect(&refs, buf, body_start);

	HtmlBlockCtx ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.blk = HTML_BLK_NONE;
	bool in_code = false;
	bool code_tag_open = false;
	char lang[32] = {0};

	size_t nlines = buffer_line_count(buf);
	for (size_t r = body_start; r < nlines; ++r) {
		const char *raw = buffer_line(buf, r);
		size_t len = buffer_line_len(buf, r);
		bool was_in_code = in_code;

		MdParsedLine pl;
		md_parse_line(raw, len, &in_code, lang, sizeof(lang), &pl);

		/* Code fence transitions */
		if (pl.is_code_block && pl.span_count > 0 && pl.spans[0].type == MD_CODE_FENCE) {
			html_close_block(f, &ctx);
			if (!was_in_code && in_code) {
				if (lang[0]) {
					fputs("<pre><code class=\"language-", f);
					html_escape(f, lang, strlen(lang));
					fputs("\">", f);
				} else {
					fputs("<pre><code>", f);
				}
				code_tag_open = true;
			} else if (was_in_code && !in_code) {
				fputs("</code></pre>\n", f);
				code_tag_open = false;
			}
			md_parsed_line_free(&pl);
			continue;
		}

		if (code_tag_open) {
			html_escape(f, raw, len);
			fputc('\n', f);
			md_parsed_line_free(&pl);
			continue;
		}

		if (len == 0 || pl.is_link_ref_def) {
			if (len == 0) html_close_block(f, &ctx);
			md_parsed_line_free(&pl);
			continue;
		}

		if (pl.header_level > 0) {
			html_close_block(f, &ctx);
			char htxt[256];
			size_t hpos = 0;
			for (size_t s = 0; s < pl.span_count; ++s) {
				if (md_is_header_marker(pl.spans[s].type)) continue;
				size_t sl = pl.spans[s].end - pl.spans[s].start;
				if (hpos + sl >= sizeof(htxt) - 1) sl = sizeof(htxt) - 1 - hpos;
				if (sl > 0) { memcpy(htxt + hpos, raw + pl.spans[s].start, sl); hpos += sl; }
			}
			htxt[hpos] = '\0';
			char slug[128];
			slugify_heading(htxt, hpos, slug, sizeof(slug));
			if (slug[0]) {
				fputs("<a id=\"", f);
				html_escape(f, slug, strlen(slug));
				fputs("\"></a>", f);
			}
			fprintf(f, "<h%d>", pl.header_level);
			html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
			fprintf(f, "</h%d>\n", pl.header_level);
		} else if (pl.is_hrule) {
			html_close_block(f, &ctx);
			fputs("<hr>\n", f);
		} else if (pl.is_footnote_def) {
			html_close_block(f, &ctx);
			const char *raw_fn = "";
			size_t id_len = 0;
			if (pl.span_count > 0) {
				extract_footnote_def_id(raw, &pl.spans[0], &raw_fn, &id_len);
			}
			fputs("<div class=\"footnote\" id=\"fn-", f);
			html_escape(f, raw_fn, id_len);
			fputs("\"><sup>[", f);
			html_escape(f, raw_fn, id_len);
			fputs("]</sup> ", f);
			html_write_spans(f, raw, &pl, 1, pl.span_count, docs, doc_idx, &refs);
			fputs("</div>\n", f);
		} else if (pl.is_blockquote) {
			if (ctx.blk != HTML_BLK_QUOTE) {
				html_close_block(f, &ctx);
				fputs("<blockquote>\n", f);
				ctx.blk = HTML_BLK_QUOTE;
			}
			fputs("  <p>", f);
			html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
			fputs("</p>\n", f);
		} else if (pl.is_indent) {
			if (ctx.blk == HTML_BLK_DL) {
				if (pl.indent_level == 1) {
					if (ctx.indent_p_open) {
						fputs("</p>\n", f);
						ctx.indent_p_open = false;
					}
					while (ctx.indent_depth > 0) {
						fputs("    </div>\n", f);
						ctx.indent_depth--;
					}
					if (ctx.dd_open) {
						fputs("</dd>\n", f);
					}
					fputs("  <dd>", f);
					html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
					ctx.dd_open = true;
				} else {
					if (!ctx.dd_open) {
						fputs("  <dd>\n", f);
						ctx.dd_open = true;
					} else if (ctx.indent_depth == 0) {
						fputc('\n', f);
					}
					if (ctx.indent_p_open) {
						fputs("</p>\n", f);
						ctx.indent_p_open = false;
					}
					size_t want_sub = pl.indent_level - 1;
					while (ctx.indent_depth < want_sub) {
						fputs("    <div class=\"mde-indent\">\n", f);
						ctx.indent_depth++;
					}
					while (ctx.indent_depth > want_sub) {
						fputs("    </div>\n", f);
						ctx.indent_depth--;
					}
					fputs("    <p>", f);
					html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
					ctx.indent_p_open = true;
				}
			} else {
				if (ctx.blk != HTML_BLK_INDENT) {
					html_close_block(f, &ctx);
					ctx.blk = HTML_BLK_INDENT;
				}
				if (ctx.indent_p_open) {
					fputs("</p>\n", f);
					ctx.indent_p_open = false;
				}
				while (ctx.indent_depth < pl.indent_level) {
					fputs("<div class=\"mde-indent\">\n", f);
					ctx.indent_depth++;
				}
				while (ctx.indent_depth > pl.indent_level) {
					fputs("</div>\n", f);
					ctx.indent_depth--;
				}
				fputs("  <p>", f);
				html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
				ctx.indent_p_open = true;
			}
		} else if (pl.is_list_item) {
			HtmlBlockState want = pl.is_task ? HTML_BLK_TASK
											 : (is_ordered_bullet(raw, len) ? HTML_BLK_OL : HTML_BLK_UL);
			if (ctx.depth == 0) {
				html_close_block(f, &ctx);
				html_open_list_tag(f, want);
				ctx.stack[0].type = want;
				ctx.stack[0].indent = pl.list_indent;
				ctx.depth = 1;
				ctx.blk = want;
			} else if (pl.list_indent > ctx.stack[ctx.depth - 1].indent && ctx.depth < HTML_LIST_MAX_DEPTH) {
				/* Open nested sublist inside currently open <li> */
				fputc('\n', f);
				html_open_list_tag(f, want);
				ctx.stack[ctx.depth].type = want;
				ctx.stack[ctx.depth].indent = pl.list_indent;
				ctx.depth++;
				ctx.li_open = false;
				ctx.blk = want;
			} else {
				/* Close current <li>, pop any deeper nested lists */
				if (ctx.li_open) {
					fputs("</li>\n", f);
					ctx.li_open = false;
				}
				while (ctx.depth > 1 && pl.list_indent < ctx.stack[ctx.depth - 1].indent) {
					html_close_list_tag(f, ctx.stack[ctx.depth - 1].type);
					ctx.depth--;
					fputs("</li>\n", f);
				}
				/* If list type changed at the same level, switch list container */
				if (ctx.stack[ctx.depth - 1].type != want) {
					html_close_list_tag(f, ctx.stack[ctx.depth - 1].type);
					html_open_list_tag(f, want);
					ctx.stack[ctx.depth - 1].type = want;
				}
				ctx.blk = want;
			}

			if (pl.is_task) {
				fprintf(f, "  <li><input type=\"checkbox\" disabled%s> ",
						pl.task_checked ? " checked" : "");
			} else {
				fputs("  <li>", f);
			}
			html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
			ctx.li_open = true;
		} else if (pl.is_table_row) {
			if (is_table_sep_row(raw, len)) {
				md_parsed_line_free(&pl);
				continue;
			}
			bool is_hdr = false;
			if (ctx.blk != HTML_BLK_TABLE) {
				html_close_block(f, &ctx);
				fputs("<table>\n", f);
				ctx.blk = HTML_BLK_TABLE;
				if (r + 1 < nlines &&
					is_table_sep_row(buffer_line(buf, r + 1), buffer_line_len(buf, r + 1))) {
					is_hdr = true;
				}
				fputs(is_hdr ? "<thead>\n" : "<tbody>\n", f);
			}
			const char *cell_tag = is_hdr ? "th" : "td";
			fputs("  <tr>", f);
			size_t s = 0;
			while (s < pl.span_count) {
				if (pl.spans[s].type == MD_TABLE_BORDER) { s++; continue; }
				size_t cell_end = s;
				while (cell_end < pl.span_count && pl.spans[cell_end].type != MD_TABLE_BORDER) cell_end++;
				fprintf(f, "<%s>", cell_tag);
				html_write_spans(f, raw, &pl, s, cell_end, docs, doc_idx, &refs);
				fprintf(f, "</%s>", cell_tag);
				s = cell_end;
			}
			fputs("</tr>\n", f);
			if (is_hdr) fputs("</thead>\n<tbody>\n", f);
		} else {
			if (ctx.depth > 0 && ctx.li_open && (raw[0] == ' ' || raw[0] == '\t')) {
				/* Continuation line of an open list item */
				fputc(' ', f);
				size_t first_s = export_trim_leading_ws_spans(raw, len, &pl);
				html_write_spans(f, raw, &pl, first_s, pl.span_count, docs, doc_idx, &refs);
			} else if ((raw[0] == ' ' || raw[0] == '\t') &&
					   ((ctx.blk == HTML_BLK_INDENT && ctx.indent_p_open) ||
						(ctx.blk == HTML_BLK_DL && (ctx.dd_open || ctx.indent_p_open)))) {
				/* Continuation line of an open ':' indented paragraph or <dd> */
				fputc(' ', f);
				size_t first_s = export_trim_leading_ws_spans(raw, len, &pl);
				html_write_spans(f, raw, &pl, first_s, pl.span_count, docs, doc_idx, &refs);
			} else if (export_is_def_term_row(buf, r, nlines, was_in_code)) {
				if (ctx.blk != HTML_BLK_DL) {
					html_close_block(f, &ctx);
					fputs("<dl>\n", f);
					ctx.blk = HTML_BLK_DL;
				} else {
					if (ctx.indent_p_open) {
						fputs("</p>\n", f);
						ctx.indent_p_open = false;
					}
					while (ctx.indent_depth > 0) {
						fputs("    </div>\n", f);
						ctx.indent_depth--;
					}
					if (ctx.dd_open) {
						fputs("</dd>\n", f);
						ctx.dd_open = false;
					}
				}
				fputs("  <dt>", f);
				html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
				fputs("</dt>\n", f);
			} else {
				if (ctx.blk != HTML_BLK_PARA) {
					html_close_block(f, &ctx);
					fputs("<p>", f);
					ctx.blk = HTML_BLK_PARA;
				} else {
					fputc(' ', f);
				}
				html_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
			}
		}

		md_parsed_line_free(&pl);
	}

	if (code_tag_open) fputs("</code></pre>\n", f);
	html_close_block(f, &ctx);
	export_ref_table_free(&refs);
}

/** @brief Export all collected document nodes to a standalone HTML5 file. */
bool export_builtin_html(const ExportDocList *docs, const char *out_path,
						 char *err_msg, size_t err_cap)
{
	FILE *f = fopen(out_path, "wb");
	if (!f) {
		set_str(err_msg, err_cap, "Cannot open output HTML file for writing");
		return false;
	}

	EpubMetadata root_meta;
	memset(&root_meta, 0, sizeof(root_meta));
	size_t root_body_start = 0;
	bool has_yaml = epub_parse_front_matter(docs->nodes[0].buf, &root_meta, &root_body_start);
	const char *page_title = root_meta.title[0] ? root_meta.title : docs->nodes[0].title;

	fputs("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n", f);
	fputs("  <meta charset=\"UTF-8\">\n", f);
	fputs("  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n", f);
	fputs("  <title>", f);
	html_escape(f, page_title, strlen(page_title));
	fputs("</title>\n", f);
	fputs("  <style>\n"
		  "    body { font-family: system-ui, -apple-system, sans-serif; line-height: 1.6; max-width: 820px; margin: 2rem auto; padding: 0 1.25rem; color: #222; }\n"
		  "    pre { background: #f4f4f6; padding: 1rem; border-radius: 6px; overflow-x: auto; }\n"
		  "    code { background: #f4f4f6; padding: 0.15rem 0.35rem; border-radius: 4px; font-family: monospace; }\n"
		  "    pre code { background: none; padding: 0; }\n"
		  "    blockquote { border-left: 4px solid #4a90d9; margin: 1rem 0; padding: 0.25rem 1rem; color: #555; }\n"
		  "    dl { margin: 1rem 0; }\n"
		  "    dt { font-weight: 600; margin-top: 0.5rem; }\n"
		  "    dd { margin-left: 2rem; margin-bottom: 0.25rem; }\n"
		  "    div.mde-indent { margin-left: 2rem; }\n"
		  "    ul, ol { padding-left: 1.5rem; }\n"
		  "    ul ul, ol ol, ul ol, ol ul { margin-top: 0.25rem; margin-bottom: 0.25rem; }\n"
		  "    li { margin: 0.2rem 0; }\n"
		  "    table { border-collapse: collapse; margin: 1rem 0; width: 100%; }\n"
		  "    th, td { border: 1px solid #ccc; padding: 0.45rem 0.75rem; text-align: left; }\n"
		  "    th { background: #f4f4f6; }\n"
		  "    ul.task-list { list-style: none; padding-left: 1.2rem; }\n"
		  "    hr.mde-doc-divider { border: none; border-top: 2px solid #d0d7de; margin: 2.5rem 0; }\n"
		  "    section.titlepage { margin: 3rem 0 2.5rem; text-align: center; }\n"
		  "    section.titlepage h1 { font-size: 2.2rem; margin-bottom: 0.6rem; }\n"
		  "    section.titlepage p { margin: 0.35rem 0; }\n"
		  "    section.titlepage .description { font-style: italic; margin: 1rem 1.5rem; }\n"
		  "  </style>\n", f);
	const char *custom_css = export_get_html_css();
	if (custom_css && custom_css[0]) {
		bool is_url = (strncmp(custom_css, "http://", 7) == 0 ||
			       strncmp(custom_css, "https://", 8) == 0);
		FILE *cf = is_url ? NULL : fopen(custom_css, "rb");
		if (cf) {
			fputs("  <style>\n", f);
			char cbuf[1024];
			size_t nread;
			while ((nread = fread(cbuf, 1, sizeof(cbuf), cf)) > 0) {
				fwrite(cbuf, 1, nread, f);
			}
			fputs("\n  </style>\n", f);
			fclose(cf);
		} else {
			fputs("  <link rel=\"stylesheet\" href=\"", f);
			html_escape(f, custom_css, strlen(custom_css));
			fputs("\">\n", f);
		}
	}
	fputs("</head>\n<body>\n", f);

	if (has_yaml) {
		html_emit_title_page(f, &root_meta, page_title);
	}

	bool root_has_h1 = html_doc_has_h1(docs->nodes[0].buf, root_body_start);

	for (size_t i = 0; i < docs->count; ++i) {
		if (docs->count > 1) {
			if (i > 0) fputs("<hr class=\"mde-doc-divider\">\n", f);
			fprintf(f, "<section id=\"%s\">\n", docs->nodes[i].anchor_id);
		}
		if (i == 0 && !root_has_h1 && page_title && page_title[0]) {
			char slug[128];
			slugify_heading(page_title, strlen(page_title), slug, sizeof(slug));
			if (slug[0]) {
				fputs("<a id=\"", f);
				html_escape(f, slug, strlen(slug));
				fputs("\"></a>", f);
			}
			fputs("<h1>", f);
			html_escape(f, page_title, strlen(page_title));
			fputs("</h1>\n", f);
		}
		export_builtin_html_body(f, docs, i);
		if (docs->count > 1) {
			fputs("</section>\n", f);
		}
	}

	fputs("</body>\n</html>\n", f);
	bool ok = (ferror(f) == 0);
	if (fclose(f) != 0) ok = false;
	if (!ok) {
		set_str(err_msg, err_cap, "I/O error while writing HTML file");
	}
	return ok;
}
