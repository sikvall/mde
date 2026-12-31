/**
 * @file export_xml.c
 * @brief Built-in XML export backend for single and multi-file documents.
 */

#define _POSIX_C_SOURCE 200809L
#include "export_internal.h"
#include <stdio.h>
#include <string.h>

/** @brief Write XML-escaped text to the output stream. */
static void xml_escape(FILE *f, const char *s, size_t len)
{
	for (size_t i = 0; i < len; ++i) {
		switch (s[i]) {
		case '&':  fputs("&amp;", f);  break;
		case '<':  fputs("&lt;", f);   break;
		case '>':  fputs("&gt;", f);   break;
		case '"':  fputs("&quot;", f); break;
		case '\'': fputs("&apos;", f); break;
		default:   fputc(s[i], f);     break;
		}
	}
}

/** @brief Emit inline Markdown spans as structured XML elements, rewriting internal links. */
static void xml_write_spans(FILE *f, const char *raw, const MdParsedLine *pl,
							size_t start_idx, size_t end_idx,
							const ExportDocList *docs, size_t doc_idx,
							const ExportRefTable *refs)
{
	size_t s = start_idx;
	int bold = 0, italic = 0, bold_italic = 0, strike = 0;
	while (s < end_idx) {
		MdSpan sp = pl->spans[s];

		if (sp.type == MD_BOLD_MARKER) {
			fputs(bold > 0 ? "</bold>" : "<bold>", f);
			bold = bold > 0 ? bold - 1 : bold + 1;
			s++;
			continue;
		}
		if (sp.type == MD_ITALIC_MARKER) {
			fputs(italic > 0 ? "</italic>" : "<italic>", f);
			italic = italic > 0 ? italic - 1 : italic + 1;
			s++;
			continue;
		}
		if (sp.type == MD_BOLD_ITALIC_MARKER) {
			fputs(bold_italic > 0 ? "</bolditalic>" : "<bolditalic>", f);
			bold_italic = bold_italic > 0 ? bold_italic - 1 : bold_italic + 1;
			s++;
			continue;
		}
		if (sp.type == MD_STRIKE_MARKER) {
			fputs(strike > 0 ? "</strike>" : "<strike>", f);
			strike = strike > 0 ? strike - 1 : strike + 1;
			s++;
			continue;
		}

		if (is_skipped_export_marker(sp.type)) {
			s++;
			continue;
		}

		if (sp.type == MD_FOOTNOTE_REF) {
			const char *fn = raw + sp.start + 2;
			size_t fn_len = (sp.end > sp.start + 3) ? (sp.end - sp.start - 3) : 0;
			fputs("<footnoteref linkend=\"fn-", f);
			xml_escape(f, fn, fn_len);
			fputs("\"/>", f);
			s++;
			continue;
		}

		if (sp.type == MD_AUTO_LINK) {
			const char *url = raw + sp.start;
			size_t ulen = sp.end - sp.start;
			fputs("<link url=\"", f);
			xml_escape(f, url, ulen);
			fputs("\">", f);
			xml_escape(f, url, ulen);
			fputs("</link>", f);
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
			fputs("<image src=\"", f);
			xml_escape(f, url, url_len);
			fputs("\" alt=\"", f);
			xml_escape(f, alt, alt_len);
			fputs("\"/>", f);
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
			fputs("<link url=\"", f);
			if (target_idx >= 0) {
				fprintf(f, "#%s", docs->nodes[target_idx].anchor_id);
			} else {
				xml_escape(f, url, url_len);
			}
			fputs("\">", f);
			xml_escape(f, ltext, ltext_len);
			fputs("</link>", f);
			continue;
		}

		const char *txt = raw + sp.start;
		size_t tlen = sp.end - sp.start;
		switch (sp.type) {
		case MD_BOLD_TEXT:
		case MD_ITALIC_TEXT:
		case MD_BOLD_ITALIC_TEXT:
		case MD_STRIKE_TEXT:
			xml_escape(f, txt, tlen);
			break;
		case MD_INLINE_CODE_TEXT:
			fputs("<code>", f); xml_escape(f, txt, tlen); fputs("</code>", f);
			break;
		default:
			xml_escape(f, txt, tlen);
			break;
		}
		s++;
	}
	while (strike-- > 0) fputs("</strike>", f);
	while (bold_italic-- > 0) fputs("</bolditalic>", f);
	while (italic-- > 0) fputs("</italic>", f);
	while (bold-- > 0) fputs("</bold>", f);
}

typedef enum {
	XML_BLK_NONE, XML_BLK_PARA, XML_BLK_LIST, XML_BLK_QUOTE, XML_BLK_TABLE,
	XML_BLK_DL, XML_BLK_INDENT
} XmlBlockState;

typedef struct {
	XmlBlockState blk;
	size_t indent_level;
	bool def_open;
	bool indent_p_open;
} XmlBlockCtx;

/** @brief Close the currently open XML block element and reset state to XML_BLK_NONE. */
static void xml_close_block(FILE *f, XmlBlockCtx *ctx)
{
	switch (ctx->blk) {
	case XML_BLK_PARA:  fputs("</paragraph>\n", f);    break;
	case XML_BLK_LIST:  fputs("  </list>\n", f);       break;
	case XML_BLK_QUOTE: fputs("  </blockquote>\n", f); break;
	case XML_BLK_TABLE: fputs("  </table>\n", f);      break;
	case XML_BLK_DL:
		if (ctx->def_open) {
			fputs("</definition>\n", f);
			ctx->def_open = false;
		}
		fputs("  </deflist>\n", f);
		break;
	case XML_BLK_INDENT:
		if (ctx->indent_p_open) {
			fputs("</paragraph>\n", f);
			ctx->indent_p_open = false;
		}
		fputs("  </indent>\n", f);
		ctx->indent_level = 0;
		break;
	case XML_BLK_NONE:
	default:            break;
	}
	ctx->blk = XML_BLK_NONE;
}

/** @brief Render a single document node's body lines as structured XML elements. */
static void export_builtin_xml_body(FILE *f, const ExportDocList *docs, size_t doc_idx)
{
	const Buffer *buf = docs->nodes[doc_idx].buf;
	EpubMetadata fm_meta;
	memset(&fm_meta, 0, sizeof(fm_meta));
	size_t body_start = 0;
	(void)epub_parse_front_matter(buf, &fm_meta, &body_start);

	ExportRefTable refs;
	export_ref_table_collect(&refs, buf, body_start);

	XmlBlockCtx ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.blk = XML_BLK_NONE;
	bool in_code = false;
	bool code_open = false;
	char lang[32] = {0};

	size_t nlines = buffer_line_count(buf);
	for (size_t r = body_start; r < nlines; ++r) {
		const char *raw = buffer_line(buf, r);
		size_t len = buffer_line_len(buf, r);
		bool was_in_code = in_code;

		MdParsedLine pl;
		md_parse_line(raw, len, &in_code, lang, sizeof(lang), &pl);

		if (pl.is_code_block && pl.span_count > 0 && pl.spans[0].type == MD_CODE_FENCE) {
			xml_close_block(f, &ctx);
			if (!was_in_code && in_code) {
				if (lang[0]) {
					fputs("  <codeblock language=\"", f);
					xml_escape(f, lang, strlen(lang));
					fputs("\">", f);
				} else {
					fputs("  <codeblock>", f);
				}
				code_open = true;
			} else if (was_in_code && !in_code) {
				fputs("</codeblock>\n", f);
				code_open = false;
			}
			md_parsed_line_free(&pl);
			continue;
		}

		if (code_open) {
			xml_escape(f, raw, len);
			fputc('\n', f);
			md_parsed_line_free(&pl);
			continue;
		}

		if (len == 0 || pl.is_link_ref_def) {
			if (len == 0) xml_close_block(f, &ctx);
			md_parsed_line_free(&pl);
			continue;
		}

		if (pl.header_level > 0) {
			xml_close_block(f, &ctx);
			fprintf(f, "  <heading level=\"%d\">", pl.header_level);
			xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
			fputs("</heading>\n", f);
		} else if (pl.is_hrule) {
			xml_close_block(f, &ctx);
			fputs("  <hrule/>\n", f);
		} else if (pl.is_blockquote) {
			if (ctx.blk != XML_BLK_QUOTE) {
				xml_close_block(f, &ctx);
				fputs("  <blockquote>\n", f);
				ctx.blk = XML_BLK_QUOTE;
			}
			fputs("    <paragraph>", f);
			xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
			fputs("</paragraph>\n", f);
		} else if (pl.is_indent) {
			if (ctx.blk == XML_BLK_DL) {
				if (ctx.def_open) {
					fputs("</definition>\n", f);
					ctx.def_open = false;
				}
				if (pl.indent_level > 1) {
					fprintf(f, "    <definition level=\"%zu\">", pl.indent_level);
				} else {
					fputs("    <definition>", f);
				}
				xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
				ctx.def_open = true;
			} else {
				if (ctx.blk != XML_BLK_INDENT || ctx.indent_level != pl.indent_level) {
					xml_close_block(f, &ctx);
					fprintf(f, "  <indent level=\"%zu\">\n", pl.indent_level);
					ctx.blk = XML_BLK_INDENT;
					ctx.indent_level = pl.indent_level;
				} else if (ctx.indent_p_open) {
					fputs("</paragraph>\n", f);
					ctx.indent_p_open = false;
				}
				fputs("    <paragraph>", f);
				xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
				ctx.indent_p_open = true;
			}
		} else if (pl.is_footnote_def) {
			xml_close_block(f, &ctx);
			const char *raw_fn = "";
			size_t id_len = 0;
			if (pl.span_count > 0) {
				extract_footnote_def_id(raw, &pl.spans[0], &raw_fn, &id_len);
			}
			fputs("  <footnote id=\"fn-", f);
			xml_escape(f, raw_fn, id_len);
			fputs("\">", f);
			xml_write_spans(f, raw, &pl, 1, pl.span_count, docs, doc_idx, &refs);
			fputs("</footnote>\n", f);
		} else if (pl.is_list_item) {
			if (ctx.blk != XML_BLK_LIST) {
				xml_close_block(f, &ctx);
				const char *ltype = pl.is_task ? "task"
											   : (is_ordered_bullet(raw, len) ? "ordered" : "unordered");
				fprintf(f, "  <list type=\"%s\">\n", ltype);
				ctx.blk = XML_BLK_LIST;
			}
			if (pl.is_task) {
				fprintf(f, "    <task checked=\"%s\">", pl.task_checked ? "true" : "false");
				xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
				fputs("</task>\n", f);
			} else {
				fputs("    <item>", f);
				xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
				fputs("</item>\n", f);
			}
		} else if (pl.is_table_row) {
			if (is_table_sep_row(raw, len)) {
				md_parsed_line_free(&pl);
				continue;
			}
			bool is_hdr = false;
			if (ctx.blk != XML_BLK_TABLE) {
				xml_close_block(f, &ctx);
				fputs("  <table>\n", f);
				ctx.blk = XML_BLK_TABLE;
				if (r + 1 < nlines &&
					is_table_sep_row(buffer_line(buf, r + 1), buffer_line_len(buf, r + 1))) {
					is_hdr = true;
				}
			}
			fprintf(f, "    <row%s>", is_hdr ? " header=\"true\"" : "");
			size_t s = 0;
			while (s < pl.span_count) {
				if (pl.spans[s].type == MD_TABLE_BORDER) { s++; continue; }
				size_t cell_end = s;
				while (cell_end < pl.span_count && pl.spans[cell_end].type != MD_TABLE_BORDER) cell_end++;
				fputs("<cell>", f);
				xml_write_spans(f, raw, &pl, s, cell_end, docs, doc_idx, &refs);
				fputs("</cell>", f);
				s = cell_end;
			}
			fputs("</row>\n", f);
		} else {
			if ((raw[0] == ' ' || raw[0] == '\t') &&
				((ctx.blk == XML_BLK_DL && ctx.def_open) ||
				 (ctx.blk == XML_BLK_INDENT && ctx.indent_p_open))) {
				fputc(' ', f);
				size_t first_s = export_trim_leading_ws_spans(raw, len, &pl);
				xml_write_spans(f, raw, &pl, first_s, pl.span_count, docs, doc_idx, &refs);
			} else if (export_is_def_term_row(buf, r, nlines, was_in_code)) {
				if (ctx.blk != XML_BLK_DL) {
					xml_close_block(f, &ctx);
					fputs("  <deflist>\n", f);
					ctx.blk = XML_BLK_DL;
				} else if (ctx.def_open) {
					fputs("</definition>\n", f);
					ctx.def_open = false;
				}
				fputs("    <term>", f);
				xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
				fputs("</term>\n", f);
			} else {
				if (ctx.blk != XML_BLK_PARA) {
					xml_close_block(f, &ctx);
					fputs("  <paragraph>", f);
					ctx.blk = XML_BLK_PARA;
				} else {
					fputc(' ', f);
				}
				xml_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs);
			}
		}

		md_parsed_line_free(&pl);
	}

	if (code_open) fputs("</codeblock>\n", f);
	xml_close_block(f, &ctx);
	export_ref_table_free(&refs);
}

/** @brief Export all collected document nodes to a structured XML file. */
bool export_builtin_xml(const ExportDocList *docs, const char *out_path,
						char *err_msg, size_t err_cap)
{
	FILE *f = fopen(out_path, "wb");
	if (!f) {
		set_str(err_msg, err_cap, "Cannot open output XML file for writing");
		return false;
	}

	EpubMetadata root_meta;
	memset(&root_meta, 0, sizeof(root_meta));
	size_t dummy_start = 0;
	(void)epub_parse_front_matter(docs->nodes[0].buf, &root_meta, &dummy_start);
	const char *doc_title = root_meta.title[0] ? root_meta.title : docs->nodes[0].title;

	fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n", f);
	fputs("<document title=\"", f);
	xml_escape(f, doc_title, strlen(doc_title));
	fputs("\">\n", f);

	export_builtin_xml_body(f, docs, 0);

	for (size_t i = 1; i < docs->count; ++i) {
		fprintf(f, "  <linked-document id=\"%s\" title=\"", docs->nodes[i].anchor_id);
		xml_escape(f, docs->nodes[i].title, strlen(docs->nodes[i].title));
		fputs("\" source=\"", f);
		xml_escape(f, docs->nodes[i].display_name, strlen(docs->nodes[i].display_name));
		fputs("\">\n", f);
		export_builtin_xml_body(f, docs, i);
		fputs("  </linked-document>\n", f);
	}

	fputs("</document>\n", f);
	bool ok = (ferror(f) == 0);
	if (fclose(f) != 0) ok = false;
	if (!ok) {
		set_str(err_msg, err_cap, "I/O error while writing XML file");
	}
	return ok;
}
