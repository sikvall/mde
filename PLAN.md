# Future Development Plan (`mde`)

Prioritized roadmap of upcoming features and improvements moved from `PROJECT.md` following the `v0.2.2` release.

Items are sorted strictly by **importance of implementation**:
- **P1 — High Impact**: File compatibility, document diagnostics, and standards compliance.
- **P2 — Medium Impact**: Authoring productivity, visual customization, syntax highlighting, and export options.
- **P3 — Low / Polish & Hardening**: Typographical rendering, slug transliteration options, and fuzz testing.

---

## Priority Overview

| Order | Priority | Item | Primary Files |
|---|---|---|---|
| 1 | P1 | UTF-8 Byte Order Mark (BOM) ingestion | `src/buffer.c`, `src/export_epub.c` |
| 2 | P1 | Link integrity & dead link validator modal | `src/editor_link.c`, `src/ui_dialog_*.c` |
| 3 | P1 | EPUB 3 landmark navigation (`epub:type="landmarks"`) | `src/export_epub.c` |
| 4 | P2 | In-place TOC refresher (`[TOC]` & `<!-- toc -->` blocks) | `src/editor_link.c` |
| 5 | P2 | Built-in color themes & interactive theme editor | `src/theme.c`, `src/config.c`, `src/ui_dialog_*.c` |
| 6 | P2 | Fenced code block syntax highlighting | `src/markdown.c`, `src/renderer.c`, `src/ui.c` |
| 7 | P2 | Custom CSS for HTML export & direct PDF export backend | `src/export_html.c`, `src/export.c`, `src/ui_dialog_export.c` |
| 8 | P3 | Smart typographical punctuation rendering | `src/renderer.c`, `src/export*.c` |
| 9 | P3 | Optional ASCII transliteration for heading slugs | `src/markdown.c`, `src/export.c` |
| 10 | P3 | Automated fuzz testing harness (`make fuzz`) | `Makefile.in`, `tests/` |

---

## P1 — High Impact

### 1. UTF-8 Byte Order Mark (BOM) Ingestion
- **Locations**: `src/buffer.c`, `src/export_epub.c`.
- **Goal**: Detect and strip a leading 3-byte UTF-8 BOM (`0xEF 0xBB 0xBF`) on line 0 during `buffer_load()` and `epub_parse_front_matter()` so files created by Windows editors parse opening `---` YAML front matter and `#` H1 headings reliably.

### 2. Link Integrity & Dead Link Validator
- **Locations**: `src/editor_link.c`, `src/ui.h`, `src/ui_dialog_*.c`.
- **Goal**: Provide an in-editor diagnostic scan of all inline `[text](target)` and reference `[ref]: target` links in the active document:
  - Verify local target file existence on disk via `stat()`.
  - Validate `#anchor` fragments against heading slugs in the current or target file.
  - Display broken or missing targets in a navigable modal popup with line numbers and `Enter` to jump directly to the offending link.

### 3. EPUB 3 Landmark Navigation Elements
- **Locations**: `src/export_epub.c`.
- **Goal**: Emit a standard `<nav epub:type="landmarks">` section in `EPUB/nav.xhtml` identifying the cover page, table of contents, and start of body content for EPUB 3 accessibility compliance.

---

## P2 — Medium Impact

### 4. In-Place TOC Refresher (`[TOC]` & `<!-- toc -->` Delimiters)
- **Locations**: `src/editor_link.c`.
- **Goal**: Extend the existing `Alt+N` Table of Contents generator so that:
  - If the cursor is on a `[TOC]` placeholder line, it replaces it with the generated hierarchy.
  - If the document contains `<!-- toc -->...<!-- /toc -->` markers, it refreshes the TOC block in-place without disturbing surrounding content.

### 5. Built-in Color Themes & Interactive Theme Editor
- **Locations**: `src/theme.h`, `src/theme.c`, `src/config.c`, `src/ui_dialog_*.c`.
- **Goal**:
  - Add curated built-in dark, light, and high-contrast themes (Default, Solarized Dark, Solarized Light, Nord, Dracula, Gruvbox, High-Contrast) with `theme = <name>` persistence and 256/16-color terminal fallback.
  - Add an interactive visual theme editor modal with live side-by-side Markdown preview and user theme persistence under `~/.config/mde/themes/<name>.conf`.

### 6. Fenced Code Block Syntax Highlighting
- **Locations**: `src/markdown.c`, `src/renderer.c`, `src/ui.c`.
- **Goal**: Add lightweight language-aware tokenization (keywords, strings, comments, numbers) inside fenced code blocks for common languages (`c`, `python`, `sh`, `json`, `markdown`, `html`).

### 7. Custom CSS for HTML Export & Direct PDF Export Backend
- **Locations**: `src/export_html.c`, `src/export.c`, `src/ui_dialog_export.c`, `src/config.c`.
- **Goal**:
  - Support custom external or inlined CSS stylesheets in HTML5 export via `--css=<file>` or `export_css = <path>`.
  - Add PDF as an export target in `ui_dialog_export.c` and the export dispatcher, delegating to optional Pandoc (`pdflatex`, `xelatex`, or `weasyprint`).

---

## P3 — Low / Polish & Hardening

### 8. Smart Typographical Punctuation Rendering
- **Locations**: `src/renderer.c`, `src/export*.c`.
- **Goal**: Render curly quotes (`“”` / `‘’`), en-dash (`--` → `–`), em-dash (`---` → `—`), and ellipsis (`...` → `…`) in the preview renderer and export backends without modifying raw source text.

### 9. Optional ASCII Transliteration for Heading Slugs
- **Locations**: `src/markdown.c`, `src/export.c`.
- **Goal**: Add optional Latin diacritic transliteration (e.g., `å`/`ä` → `a`, `ö` → `o`, `é` → `e`) for ASCII-only URL slug compatibility alongside current UTF-8 slug preservation.

### 10. Automated Fuzz Testing Harness (`make fuzz`)
- **Locations**: `Makefile.in`, `tests/`.
- **Goal**: Add a lightweight fuzz test target feeding randomized and degenerate byte sequences into `md_parse_line_state()` and `utf8_*` helpers to guarantee crash immunity against pathological input.


