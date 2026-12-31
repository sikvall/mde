/**
 * @file export_latex.c
 * @brief Built-in LaTeX export backend for single and multi-file documents.
 */

#define _POSIX_C_SOURCE 200809L
#include "export_internal.h"
#include <stdio.h>
#include <string.h>

/** @brief Write LaTeX-escaped text to the output stream. */
static void latex_escape(FILE *f, const char *s, size_t len)
{
	for (size_t i = 0; i < len; ++i) {
		switch (s[i]) {
		case '\\': fputs("\\textbackslash{}", f); break;
		case '{':  fputs("\\{", f);               break;
		case '}':  fputs("\\}", f);               break;
		case '$':  fputs("\\$", f);               break;
		case '&':  fputs("\\&", f);               break;
		case '#':  fputs("\\#", f);               break;
		case '^':  fputs("\\textasciicircum{}", f); break;
		case '_':  fputs("\\_", f);               break;
		case '%':  fputs("\\%", f);               break;
		case '~':  fputs("\\textasciitilde{}", f); break;
		default:   fputc(s[i], f);                break;
		}
	}
}

/** @brief Write a URL safely inside `\url{...}` or `\href{...}{...}` without breaking LaTeX syntax. */
static void latex_url_escape(FILE *f, const char *s, size_t len)
{
	for (size_t i = 0; i < len; ++i) {
		switch (s[i]) {
		case '\\': fputs("\\\\", f); break;
		case '{':  fputs("\\{", f);  break;
		case '}':  fputs("\\}", f);  break;
		case '%':  fputs("\\%", f);  break;
		case '#':  fputs("\\#", f);  break;
		default:   fputc(s[i], f);   break;
		}
	}
}

typedef struct {
	char **labels;
	size_t count;
	size_t cap;
} LatexFootnoteMap;

static void latex_fn_map_free(LatexFootnoteMap *map)
{
	for (size_t i = 0; i < map->count; ++i) free(map->labels[i]);
	free(map->labels);
	map->labels = NULL;
	map->count = 0;
	map->cap = 0;
}

static size_t latex_fn_map_get(LatexFootnoteMap *map, const char *label, size_t len)
{
	if (!map || !label || len == 0) return 1;
	for (size_t i = 0; i < map->count; ++i) {
		if (strlen(map->labels[i]) == len && memcmp(map->labels[i], label, len) == 0) {
			return i + 1;
		}
	}
	if (map->count >= map->cap) {
		size_t new_cap = map->cap == 0 ? 16 : map->cap * 2;
		char **nl = (char **)realloc(map->labels, new_cap * sizeof(char *));
		if (!nl) return map->count + 1;
		map->labels = nl;
		map->cap = new_cap;
	}
	char *copy = (char *)malloc(len + 1);
	if (!copy) return map->count + 1;
	memcpy(copy, label, len);
	copy[len] = '\0';
	map->labels[map->count++] = copy;
	return map->count;
}

/** @brief Emit inline Markdown spans as LaTeX commands, converting internal links to `\hyperlink`. */
static void latex_write_spans(FILE *f, const char *raw, const MdParsedLine *pl,
							  size_t start_idx, size_t end_idx,
							  const ExportDocList *docs, size_t doc_idx,
							  const ExportRefTable *refs, LatexFootnoteMap *fn_map)
{
	size_t s = start_idx;
	int bold = 0, italic = 0, bold_italic = 0, strike = 0;
	while (s < end_idx) {
		MdSpan sp = pl->spans[s];

		if (sp.type == MD_BOLD_MARKER) {
			fputs(bold > 0 ? "}" : "\\textbf{", f);
			bold = bold > 0 ? bold - 1 : bold + 1;
			s++;
			continue;
		}
		if (sp.type == MD_ITALIC_MARKER) {
			fputs(italic > 0 ? "}" : "\\textit{", f);
			italic = italic > 0 ? italic - 1 : italic + 1;
			s++;
			continue;
		}
		if (sp.type == MD_BOLD_ITALIC_MARKER) {
			fputs(bold_italic > 0 ? "}}" : "\\textbf{\\textit{", f);
			bold_italic = bold_italic > 0 ? bold_italic - 1 : bold_italic + 1;
			s++;
			continue;
		}
		if (sp.type == MD_STRIKE_MARKER) {
			fputs(strike > 0 ? "}" : "\\sout{", f);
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
			size_t fn_num = latex_fn_map_get(fn_map, fn, fn_len);
			fprintf(f, "\\footnotemark[%zu]", fn_num);
			s++;
			continue;
		}

		if (sp.type == MD_AUTO_LINK) {
			const char *url = raw + sp.start;
			size_t ulen = sp.end - sp.start;
			fputs("\\url{", f);
			latex_url_escape(f, url, ulen);
			fputs("}", f);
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
			fputs("\\texttt{[Image: ", f);
			latex_escape(f, alt, alt_len);
			fputs(" (", f);
			latex_escape(f, url, url_len);
			fputs(")]}", f);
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
			if (target_idx >= 0) {
				fprintf(f, "\\hyperlink{%s}{", docs->nodes[target_idx].anchor_id);
				latex_escape(f, ltext, ltext_len);
				fputs("}", f);
			} else {
				fputs("\\href{", f);
				latex_url_escape(f, url, url_len);
				fputs("}{", f);
				latex_escape(f, ltext, ltext_len);
				fputs("}", f);
			}
			continue;
		}

		const char *txt = raw + sp.start;
		size_t tlen = sp.end - sp.start;
		switch (sp.type) {
		case MD_BOLD_TEXT:
		case MD_ITALIC_TEXT:
		case MD_BOLD_ITALIC_TEXT:
		case MD_STRIKE_TEXT:
			latex_escape(f, txt, tlen);
			break;
		case MD_INLINE_CODE_TEXT:
			fputs("\\texttt{", f); latex_escape(f, txt, tlen); fputs("}", f);
			break;
		case MD_MATH_MARKER:
		case MD_MATH_INLINE:
		case MD_MATH_DISPLAY:
			fwrite(txt, 1, tlen, f);
			break;
		default:
			latex_escape(f, txt, tlen);
			break;
		}
		s++;
	}
	while (strike-- > 0) fputc('}', f);
	while (bold_italic-- > 0) fputs("}}", f);
	while (italic-- > 0) fputc('}', f);
	while (bold-- > 0) fputc('}', f);
}

typedef enum {
	LATEX_BLK_NONE, LATEX_BLK_PARA, LATEX_BLK_UL,
	LATEX_BLK_OL, LATEX_BLK_QUOTE, LATEX_BLK_TABLE,
	LATEX_BLK_DL, LATEX_BLK_INDENT
} LatexBlockState;

#define LATEX_LIST_MAX_DEPTH 16

typedef struct {
	LatexBlockState type;
	size_t indent;
} LatexListLevel;

typedef struct {
	LatexBlockState blk;
	LatexListLevel stack[LATEX_LIST_MAX_DEPTH];
	size_t depth;
	size_t indent_depth;
	bool indent_line_open;
	bool dl_term_pending;
	bool dl_has_def;
} LatexBlockCtx;

static void latex_open_indent_level(FILE *f)
{
	fputs("\\begin{list}{}"
		  "{\\setlength{\\leftmargin}{2em}\\setlength{\\topsep}{0pt}"
		  "\\setlength{\\partopsep}{0pt}\\setlength{\\parsep}{0pt}"
		  "\\setlength{\\itemsep}{0pt}}\\item\\relax\n", f);
}

/** @brief Close the currently open LaTeX environment (including nested lists) and reset state. */
static void latex_close_block(FILE *f, LatexBlockCtx *ctx)
{
	if (ctx->depth > 0) {
		while (ctx->depth > 0) {
			LatexBlockState t = ctx->stack[ctx->depth - 1].type;
			fputs(t == LATEX_BLK_OL ? "\\end{enumerate}\n" : "\\end{itemize}\n", f);
			ctx->depth--;
		}
		fputc('\n', f);
		ctx->blk = LATEX_BLK_NONE;
		return;
	}
	switch (ctx->blk) {
	case LATEX_BLK_PARA:  fputs("\n\n", f);                     break;
	case LATEX_BLK_UL:    fputs("\\end{itemize}\n\n", f);       break;
	case LATEX_BLK_OL:    fputs("\\end{enumerate}\n\n", f);     break;
	case LATEX_BLK_QUOTE: fputs("\\end{quote}\n\n", f);         break;
	case LATEX_BLK_TABLE: fputs("\\hline\n\\end{tabular}\n\n", f); break;
	case LATEX_BLK_DL:
		if (ctx->dl_term_pending) {
			fputs("\\mbox{}\n", f);
			ctx->dl_term_pending = false;
		}
		while (ctx->indent_depth > 0) {
			fputs("\\end{list}\n", f);
			ctx->indent_depth--;
		}
		ctx->indent_line_open = false;
		ctx->dl_has_def = false;
		fputs("\\end{description}\n\n", f);
		break;
	case LATEX_BLK_INDENT:
		while (ctx->indent_depth > 0) {
			fputs("\\end{list}\n", f);
			ctx->indent_depth--;
		}
		ctx->indent_line_open = false;
		fputc('\n', f);
		break;
	case LATEX_BLK_NONE:
	default:              break;
	}
	ctx->blk = LATEX_BLK_NONE;
}

/** @brief Render a single document node's body lines inside a unified LaTeX document. */
static void export_builtin_latex_body(FILE *f, const ExportDocList *docs, size_t doc_idx,
									  LatexFootnoteMap *fn_map)
{
	const Buffer *buf = docs->nodes[doc_idx].buf;
	EpubMetadata fm_meta;
	memset(&fm_meta, 0, sizeof(fm_meta));
	size_t body_start = 0;
	(void)epub_parse_front_matter(buf, &fm_meta, &body_start);

	ExportRefTable refs;
	export_ref_table_collect(&refs, buf, body_start);

	LatexBlockCtx ctx;
	memset(&ctx, 0, sizeof(ctx));
	ctx.blk = LATEX_BLK_NONE;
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
			latex_close_block(f, &ctx);
			if (!was_in_code && in_code) {
				fputs("\\begin{verbatim}\n", f);
				code_open = true;
			} else if (was_in_code && !in_code) {
				fputs("\\end{verbatim}\n\n", f);
				code_open = false;
			}
			md_parsed_line_free(&pl);
			continue;
		}

		if (code_open) {
			fwrite(raw, 1, len, f);
			fputc('\n', f);
			md_parsed_line_free(&pl);
			continue;
		}

		if (len == 0 || pl.is_link_ref_def) {
			if (len == 0) latex_close_block(f, &ctx);
			md_parsed_line_free(&pl);
			continue;
		}

		if (pl.header_level > 0) {
			latex_close_block(f, &ctx);
			const char *cmd = "\\section";
			if (pl.header_level == 2) cmd = "\\subsection";
			else if (pl.header_level == 3) cmd = "\\subsubsection";
			else if (pl.header_level == 4) cmd = "\\paragraph";
			else if (pl.header_level >= 5) cmd = "\\subparagraph";

			fprintf(f, "%s{", cmd);
			latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
			fputs("}\n\n", f);
		} else if (pl.is_hrule) {
			latex_close_block(f, &ctx);
			fputs("\\noindent\\rule{\\textwidth}{0.4pt}\n\n", f);
		} else if (pl.is_footnote_def) {
			latex_close_block(f, &ctx);
			const char *raw_fn = "";
			size_t id_len = 0;
			if (pl.span_count > 0) {
				extract_footnote_def_id(raw, &pl.spans[0], &raw_fn, &id_len);
			}
			size_t fn_num = latex_fn_map_get(fn_map, raw_fn, id_len);
			fprintf(f, "\\footnotetext[%zu]{", fn_num);
			latex_write_spans(f, raw, &pl, 1, pl.span_count, docs, doc_idx, &refs, fn_map);
			fputs("}\n\n", f);
		} else if (pl.is_blockquote) {
			if (ctx.blk != LATEX_BLK_QUOTE) {
				latex_close_block(f, &ctx);
				fputs("\\begin{quote}\n", f);
				ctx.blk = LATEX_BLK_QUOTE;
			}
			latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
			fputs("\n", f);
		} else if (pl.is_indent) {
			if (ctx.blk == LATEX_BLK_DL) {
				if (pl.indent_level == 1) {
					while (ctx.indent_depth > 0) {
						fputs("\\end{list}\n", f);
						ctx.indent_depth--;
					}
					ctx.indent_line_open = false;
					if (ctx.dl_term_pending) {
						fputc(' ', f);
						ctx.dl_term_pending = false;
						ctx.dl_has_def = true;
					} else {
						fputs("  \\item[] ", f);
					}
					latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
					fputc('\n', f);
				} else {
					if (ctx.dl_term_pending) {
						fputs("\\mbox{}\n", f);
						ctx.dl_term_pending = false;
						ctx.dl_has_def = true;
					}
					size_t want_sub = pl.indent_level - 1;
					if (ctx.indent_depth == want_sub && ctx.indent_line_open) {
						fputs("\\par\n", f);
					}
					while (ctx.indent_depth < want_sub) {
						latex_open_indent_level(f);
						ctx.indent_depth++;
						ctx.indent_line_open = false;
					}
					while (ctx.indent_depth > want_sub) {
						fputs("\\end{list}\n", f);
						ctx.indent_depth--;
						ctx.indent_line_open = false;
					}
					latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
					fputc('\n', f);
					ctx.indent_line_open = true;
				}
			} else {
				if (ctx.blk != LATEX_BLK_INDENT) {
					latex_close_block(f, &ctx);
					ctx.blk = LATEX_BLK_INDENT;
				}
				if (ctx.indent_depth == pl.indent_level && ctx.indent_line_open) {
					fputs("\\par\n", f);
				}
				while (ctx.indent_depth < pl.indent_level) {
					latex_open_indent_level(f);
					ctx.indent_depth++;
					ctx.indent_line_open = false;
				}
				while (ctx.indent_depth > pl.indent_level) {
					fputs("\\end{list}\n", f);
					ctx.indent_depth--;
					ctx.indent_line_open = false;
				}
				latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
				fputc('\n', f);
				ctx.indent_line_open = true;
			}
		} else if (pl.is_list_item) {
			LatexBlockState want = (!pl.is_task && is_ordered_bullet(raw, len))
									   ? LATEX_BLK_OL : LATEX_BLK_UL;
			if (ctx.depth == 0) {
				latex_close_block(f, &ctx);
				fputs(want == LATEX_BLK_OL ? "\\begin{enumerate}\n" : "\\begin{itemize}\n", f);
				ctx.stack[0].type = want;
				ctx.stack[0].indent = pl.list_indent;
				ctx.depth = 1;
				ctx.blk = want;
			} else if (pl.list_indent > ctx.stack[ctx.depth - 1].indent && ctx.depth < LATEX_LIST_MAX_DEPTH) {
				fputs(want == LATEX_BLK_OL ? "\\begin{enumerate}\n" : "\\begin{itemize}\n", f);
				ctx.stack[ctx.depth].type = want;
				ctx.stack[ctx.depth].indent = pl.list_indent;
				ctx.depth++;
				ctx.blk = want;
			} else {
				while (ctx.depth > 1 && pl.list_indent < ctx.stack[ctx.depth - 1].indent) {
					LatexBlockState t = ctx.stack[ctx.depth - 1].type;
					fputs(t == LATEX_BLK_OL ? "\\end{enumerate}\n" : "\\end{itemize}\n", f);
					ctx.depth--;
				}
				if (ctx.stack[ctx.depth - 1].type != want) {
					LatexBlockState t = ctx.stack[ctx.depth - 1].type;
					fputs(t == LATEX_BLK_OL ? "\\end{enumerate}\n" : "\\end{itemize}\n", f);
					fputs(want == LATEX_BLK_OL ? "\\begin{enumerate}\n" : "\\begin{itemize}\n", f);
					ctx.stack[ctx.depth - 1].type = want;
				}
				ctx.blk = want;
			}
			if (pl.is_task) {
				fprintf(f, "  \\item[$%s$] ", pl.task_checked ? "\\boxtimes" : "\\square");
			} else {
				fputs("  \\item ", f);
			}
			latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
			fputc('\n', f);
		} else if (pl.is_table_row) {
			if (is_table_sep_row(raw, len)) {
				fputs("\\hline\n", f);
				md_parsed_line_free(&pl);
				continue;
			}
			if (ctx.blk != LATEX_BLK_TABLE) {
				latex_close_block(f, &ctx);
				size_t ncols = count_table_cols(raw, len);
				TableAlign aligns[64];
				for (size_t c = 0; c < 64; ++c) aligns[c] = ALIGN_LEFT;
				if (r + 1 < nlines &&
					is_table_sep_row(buffer_line(buf, r + 1), buffer_line_len(buf, r + 1))) {
					(void)parse_table_col_aligns(buffer_line(buf, r + 1), buffer_line_len(buf, r + 1),
												 aligns, 64);
				}
				fputs("\\begin{tabular}{|", f);
				for (size_t c = 0; c < ncols; ++c) {
					char ac = 'l';
					if (c < 64) {
						if (aligns[c] == ALIGN_CENTER) ac = 'c';
						else if (aligns[c] == ALIGN_RIGHT) ac = 'r';
					}
					fprintf(f, "%c|", ac);
				}
				fputs("}\n\\hline\n", f);
				ctx.blk = LATEX_BLK_TABLE;
			}
			size_t s = 0;
			bool first_cell = true;
			while (s < pl.span_count) {
				if (pl.spans[s].type == MD_TABLE_BORDER) { s++; continue; }
				size_t cell_end = s;
				while (cell_end < pl.span_count && pl.spans[cell_end].type != MD_TABLE_BORDER) cell_end++;
				if (!first_cell) fputs(" & ", f);
				first_cell = false;
				latex_write_spans(f, raw, &pl, s, cell_end, docs, doc_idx, &refs, fn_map);
				s = cell_end;
			}
			fputs(" \\\\\n", f);
		} else {
			if (ctx.depth > 0 && (raw[0] == ' ' || raw[0] == '\t')) {
				size_t first_s = export_trim_leading_ws_spans(raw, len, &pl);
				fputs("  ", f);
				latex_write_spans(f, raw, &pl, first_s, pl.span_count, docs, doc_idx, &refs, fn_map);
				fputc('\n', f);
			} else if ((raw[0] == ' ' || raw[0] == '\t') &&
					   (ctx.blk == LATEX_BLK_INDENT || (ctx.blk == LATEX_BLK_DL && !ctx.dl_term_pending))) {
				size_t first_s = export_trim_leading_ws_spans(raw, len, &pl);
				fputs("  ", f);
				latex_write_spans(f, raw, &pl, first_s, pl.span_count, docs, doc_idx, &refs, fn_map);
				fputc('\n', f);
			} else if (export_is_def_term_row(buf, r, nlines, was_in_code)) {
				if (ctx.blk != LATEX_BLK_DL) {
					latex_close_block(f, &ctx);
					fputs("\\begin{description}\n", f);
					ctx.blk = LATEX_BLK_DL;
				} else {
					while (ctx.indent_depth > 0) {
						fputs("\\end{list}\n", f);
						ctx.indent_depth--;
					}
					ctx.indent_line_open = false;
					if (ctx.dl_term_pending) {
						fputs("\\mbox{}\n", f);
					}
				}
				fputs("  \\item[{", f);
				latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
				fputs("}]", f);
				ctx.dl_term_pending = true;
				ctx.dl_has_def = false;
			} else {
				if (ctx.blk != LATEX_BLK_PARA) {
					latex_close_block(f, &ctx);
					ctx.blk = LATEX_BLK_PARA;
				} else {
					fputc(' ', f);
				}
				latex_write_spans(f, raw, &pl, 0, pl.span_count, docs, doc_idx, &refs, fn_map);
			}
		}

		md_parsed_line_free(&pl);
	}

	if (code_open) fputs("\\end{verbatim}\n\n", f);
	latex_close_block(f, &ctx);
	export_ref_table_free(&refs);
}

/** @brief Export all collected document nodes into one unified standalone LaTeX document. */
bool export_builtin_latex(const ExportDocList *docs, const char *out_path,
						  char *err_msg, size_t err_cap)
{
	FILE *f = fopen(out_path, "wb");
	if (!f) {
		set_str(err_msg, err_cap, "Cannot open output LaTeX file for writing");
		return false;
	}

	EpubMetadata root_meta;
	memset(&root_meta, 0, sizeof(root_meta));
	size_t dummy_start = 0;
	bool has_fm = epub_parse_front_matter(docs->nodes[0].buf, &root_meta, &dummy_start);
	const char *doc_title = root_meta.title[0] ? root_meta.title : docs->nodes[0].title;

	fputs("\\documentclass[a4paper,11pt]{article}\n", f);
	fputs("\\usepackage[utf8]{inputenc}\n", f);
	fputs("\\usepackage[T1]{fontenc}\n", f);
	fputs("\\usepackage{hyperref}\n", f);
	fputs("\\usepackage[normalem]{ulem}\n", f);
	fputs("\\usepackage{amssymb}\n", f);
	fputs("\\title{", f);
	latex_escape(f, doc_title, strlen(doc_title));
	fputs("}\n", f);
	if (root_meta.author[0]) {
		fputs("\\author{", f);
		latex_escape(f, root_meta.author, strlen(root_meta.author));
		fputs("}\n", f);
	}
	fputs("\\date{", f);
	if (root_meta.date[0]) {
		latex_escape(f, root_meta.date, strlen(root_meta.date));
	}
	fputs("}\n\n\\begin{document}\n", f);
	if (has_fm || docs->nodes[0].title[0]) {
		fputs("\\maketitle\n\n", f);
	}

	LatexFootnoteMap fn_map = { NULL, 0, 0 };

	/* Emit root and all linked documents inside ONE unified LaTeX document */
	for (size_t i = 0; i < docs->count; ++i) {
		if (docs->count > 1) {
			if (i > 0) {
				fprintf(f, "%% --- Linked source: %s ---\n", docs->nodes[i].display_name);
			}
			fprintf(f, "\\hypertarget{%s}{}\n", docs->nodes[i].anchor_id);
		}
		export_builtin_latex_body(f, docs, i, &fn_map);
	}

	latex_fn_map_free(&fn_map);

	fputs("\\end{document}\n", f);
	bool ok = (ferror(f) == 0);
	if (fclose(f) != 0) ok = false;
	if (!ok) {
		set_str(err_msg, err_cap, "I/O error while writing LaTeX file");
	}
	return ok;
}
