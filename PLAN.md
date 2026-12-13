# Future Development Plan (`mde`)

Prioritized roadmap of upcoming features and improvements moved from `PROJECT.md` following the `v0.2.2` release.

Items are sorted strictly by **importance of implementation**:
- **P1 — High Impact**: File compatibility, document diagnostics, and standards compliance.
- **P2 — Medium Impact**: Authoring productivity, visual customization, syntax highlighting, and export options.
- **P3 — Low / Polish & Hardening**: Typographical rendering, slug transliteration options, and fuzz testing.

---

## Priority Overview

| Order | Priority | Status | Item | Primary Files |
|---|---|---|---|---|
| 1 | P1 | Done | UTF-8 Byte Order Mark (BOM) ingestion | `src/buffer.c`, `src/export_epub.c` |
| 2 | P1 | Done | Link integrity & dead link validator modal | `src/editor_link.c`, `src/ui_dialog_links.c` |
| 3 | P1 | Done | EPUB 3 landmark navigation (`epub:type="landmarks"`) | `src/export_epub.c` |
| 4 | P2 | Done | In-place TOC refresher (`[TOC]` & `<!-- toc -->` blocks) | `src/editor_link.c` |
| 5 | P2 | Done | Built-in color themes & custom theme persistence | `src/theme.c`, `src/config.c`, `src/ui_dialog_settings.c` |
| 6 | P2 | Done | Fenced code block syntax highlighting | `src/markdown.c`, `src/renderer.c`, `src/ui.c` |
| 7 | P2 | Done | Custom CSS for HTML export & direct PDF export backend | `src/export_html.c`, `src/export.c`, `src/ui_dialog_export.c` |
| 8 | P3 | Done | Smart typographical punctuation rendering | `src/markdown.c`, `src/renderer.c`, `src/export_html.c`, `src/export_epub.c` |
| 9 | P3 | Done | Optional ASCII transliteration for heading slugs | `src/markdown.c`, `src/export.c` |
| 10 | P3 | Done | Automated fuzz testing harness (`make fuzz`) | `Makefile.in`, `tests/fuzz_runner.c` |

---

## P1 — High Impact

### 1. [x] UTF-8 Byte Order Mark (BOM) Ingestion
- **Status**: Implemented.
- **Locations**: `src/buffer.c`, `src/export_epub.c`.
- **Goal**: Detect and strip a leading 3-byte UTF-8 BOM (`0xEF 0xBB 0xBF`) on line 0 during `buffer_load()` and `epub_parse_front_matter()` so files created by Windows editors parse opening `---` YAML front matter and `#` H1 headings reliably.

### 2. [x] Link Integrity & Dead Link Validator
- **Status**: Implemented (`Alt+V`).
- **Locations**: `src/editor_link.c`, `src/ui.h`, `src/ui_dialog_links.c`.
- **Goal**: Provide an in-editor diagnostic scan of all inline `[text](target)` and reference `[ref]: target` links in the active document:
  - Verify local target file existence on disk via `stat()`.
  - Validate `#anchor` fragments against heading slugs in the current or target file.
  - Display broken or missing targets in a navigable modal popup with line numbers and `Enter` to jump directly to the offending link.

### 3. [x] EPUB 3 Landmark Navigation Elements
- **Status**: Implemented.
- **Locations**: `src/export_epub.c`.
- **Goal**: Emit a standard `<nav epub:type="landmarks">` section in `EPUB/nav.xhtml` identifying the cover page, table of contents, and start of body content for EPUB 3 accessibility compliance.

---

## P2 — Medium Impact

### 4. [x] In-Place TOC Refresher (`[TOC]` & `<!-- toc -->` Delimiters)
- **Status**: Implemented (`Alt+N`).
- **Locations**: `src/editor_link.c`.
- **Goal**: Extend the existing `Alt+N` Table of Contents generator so that:
  - If the cursor is on a `[TOC]` placeholder line, it replaces it with the generated hierarchy.
  - If the document contains `<!-- toc -->...<!-- /toc -->` markers, it refreshes the TOC block in-place without disturbing surrounding content.

### 5. [x] Built-in Color Themes & Custom Theme Persistence
- **Status**: Implemented (7 built-in themes incl. Dracula + `~/.config/mde/themes/<name>.conf` save/load).
- **Locations**: `src/theme.h`, `src/theme.c`, `src/config.c`, `src/ui_dialog_settings.c`.
- **Goal**:
  - Add curated built-in dark, light, and high-contrast themes (Default, Solarized Dark, Solarized Light, Nord, Dracula, Gruvbox, High-Contrast) with `theme = <name>` persistence and 256/16-color terminal fallback.
  - Support user theme persistence under `~/.config/mde/themes/<name>.conf`.

### 6. [x] Fenced Code Block Syntax Highlighting
- **Status**: Implemented (`c`/`cpp`, `python`, `sh`/`bash`, `json`, `markdown`/`md`, `html`/`xml`).
- **Locations**: `src/markdown.c`, `src/renderer.c`, `src/ui.c`.
- **Goal**: Add lightweight language-aware tokenization (keywords, strings, comments, numbers) inside fenced code blocks for common languages (`c`, `python`, `sh`, `json`, `markdown`, `html`).

### 7. [x] Custom CSS for HTML Export & Direct PDF Export Backend
- **Status**: Implemented (`--css <file>`, `export_css = <path>`, and `6. PDF (.pdf)` via Pandoc).
- **Locations**: `src/export_html.c`, `src/export.c`, `src/ui_dialog_export.c`, `src/config.c`, `src/main.c`.
- **Goal**:
  - Support custom external or inlined CSS stylesheets in HTML5 export via `--css=<file>` or `export_css = <path>`.
  - Add PDF as an export target in `ui_dialog_export.c` and the export dispatcher, delegating to optional Pandoc (`pdflatex`, `xelatex`, or `weasyprint`).

---

## P3 — Low / Polish & Hardening

### 8. [x] Smart Typographical Punctuation Rendering
- **Status**: Implemented.
- **Locations**: `src/markdown.c`, `src/renderer.c`, `src/export_html.c`, `src/export_epub.c`.
- **Goal**: Render curly quotes (`“”` / `‘’`), en-dash (`--` → `–`), em-dash (`---` → `—`), and ellipsis (`...` → `…`) in the preview renderer and export backends without modifying raw source text.

### 9. [x] Optional ASCII Transliteration for Heading Slugs
- **Status**: Implemented (`md_slug_set_ascii_translit()`).
- **Locations**: `src/markdown.c`, `src/export.c`.
- **Goal**: Add optional Latin diacritic transliteration (e.g., `å`/`ä` → `a`, `ö` → `o`, `é` → `e`) for ASCII-only URL slug compatibility alongside current UTF-8 slug preservation.

### 10. [x] Automated Fuzz Testing Harness (`make fuzz`)
- **Status**: Implemented (`tests/fuzz_runner.c`).
- **Locations**: `Makefile.in`, `tests/fuzz_runner.c`.
- **Goal**: Add a lightweight fuzz test target feeding randomized and degenerate byte sequences into `md_parse_line_state()` and `utf8_*` helpers to guarantee crash immunity against pathological input.


