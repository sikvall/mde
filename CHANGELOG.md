# Changelog

## Unreleased
- Fixed inline `$...$` / `\(...\)` math nested in emphasis (`*$...$*`, `**$...$**`, and the underscore forms) so the lexer still emits math spans, EPUB export can render the formulas, and `*` inside math no longer closes the surrounding italic or bold span.

## 0.3.3 - 2026-12-31
- Added HTML and EPUB title pages generated from YAML front matter (`EPUB/titlepage.xhtml`, TOC and landmark entries, and EPUB 2 guide metadata), and used the document title as the first section heading on export when the Markdown body has no H1.

## 0.3.2 - 2026-12-31
- Added LaTeX math rendering for EPUB export: inline `$...$` / `\(...\)` and display `$$...$$` / `\[...\]` are compiled to PNG images with `latex` and `dvipng`, bundled under `EPUB/images/`, and inserted as `<img>` elements instead of printing the math source. Currency amounts such as `$5` remain plain text. If `latex` or `dvipng` is unavailable, export warns and continues with the original math codes.
- Reassigned keybindings for clarity and ergonomics: `Ctrl+O` now opens the file browser (was Write Out), `Ctrl+W` now opens Write Out / Save As (was Search forward), `Ctrl+F` now triggers Find / Search forward (replacing the duplicate right-arrow alias), and `Ctrl+R` now opens Search & Replace (keeping `Alt+R` and `Ctrl+\` as aliases); updated the metadata file-browser shortcut from `^R` to `^O` (`F6` unchanged), bottom shortcut hint bars, online help, man page, and documentation.
- Added support for leading `:` block indentation (`: `, `:: `, `: : ` followed by space or tab, rejecting `:emoji:` at line start) and definition lists (`Term` followed by `: Definition`) across the lexer, theme highlighter, preview renderer (4 spaces per `:` level and bold terms), cursor column mapper, Smart Enter continuation/exit, soft/hard-wrap hanging indentation, `M-q` smart reflow, and all built-in exporters (HTML5, EPUB 2/3, LaTeX, UNIX `man(7)`, and XML).
- Added background file-change detection (`MDE_FILE_WATCH_INTERVAL_MS` = 250 ms) using nanosecond `mtime`, size, inode, and device tracking (`buffer_file_changed_on_disk()` / `buffer_refresh_disk_stat()`).
- Added silent reload (`editor_reload()`) when the open file changes externally while the buffer is clean, preserving active view mode, scroll offsets, and cursor position (tracking the cursor line even when lines are inserted or deleted above it, and clamping safely to UTF-8 boundaries).
- Added an interactive conflict prompt (`ui_confirm_reload()`) when the open file changes on disk while the buffer has unsaved edits, allowing the user to reload from disk (`r`/`y`) or keep the modified buffer (`k`/`n`/`Esc`), as well as pre-save conflict detection on `Ctrl+S`.
- Added unit tests in `tests/test_runner.c` and PTY integration tests in `tests/test_cli_pty.py` covering silent reload, cursor tracking, and dirty-buffer prompts.

## 0.3.1 - 2026-12-13
- Added UTF-8 BOM detection and stripping on load in `buffer_load()` and `epub_parse_front_matter()`.
- Added EPUB 3 landmark navigation (`<nav epub:type="landmarks">`) in `EPUB/nav.xhtml`.
- Extended `Alt+N` Table of Contents generation to replace `[TOC]` placeholders and refresh `<!-- toc -->...<!-- /toc -->` blocks in-place.
- Added the Dracula built-in theme and custom user theme persistence under `~/.config/mde/themes/<name>.conf`.
- Added Markdown (`md`/`markdown`) fenced code block syntax highlighting, smart typographical punctuation rendering in preview/HTML/EPUB, and optional ASCII transliteration for heading slugs.
- Added custom CSS support for HTML5 export (`--css <file>` / `export_css`) and direct PDF export via optional Pandoc.
- Added an automated fuzz testing harness (`make fuzz`, `tests/fuzz_runner.c`), expanded unit tests, and fixed assorted bugs across docs and dialogs.

## 0.3.0 - 2026-12-11
- Reorganized the 5-row bottom shortcut hint bar into context-aware, clickable grouped categories (`FILE`, `EDIT`, `NAV`, `MD`, `MISC`, switching automatically to `READ`/`FIND` in Preview mode and `SEL`/`FMT` when text is selected) with aligned fixed-width key badges.
- Upgraded `F10` / `F12` / `Alt+K` to a 3-state hint bar cycle (`Full` 5 rows → `Compact` 2 rows → `Hidden`), persisted via `hint_bar_mode` in `~/.config/mde/config`.
- Added 6 built-in color themes (`Default`, `Solarized Dark`, `Solarized Light`, `Nord`, `Gruvbox Dark`, `High Contrast`) selectable with live preview in Settings (`Alt+.`) and persisted via `theme`.
- Added fenced code block syntax highlighting for `c`/`cpp`, `sh`/`bash`, `python`, `json`, and `html`/`xml` in both the editor and live preview panes.
- Added an interactive Dead-Link & Heading Anchor Validator modal (`Alt+V`) scanning inline and reference local links and `#heading` anchors with jump-to-line navigation.
- Set default line wrapping to responsive visual Soft wrap (`WRAP_MODE_SOFT`), opened existing non-empty files directly in Reading (`VIEW_PREVIEW`) mode, and improved bottom-of-document scrolling across all view modes.
- Upgraded `make release` to build all available distro packages and tarballs, auto-extract `RELEASE_NOTES.md`, bundle all documentation, and generate a verified `SHA256SUMS` manifest inside `mde-0.3.0/`.

## 0.2.2 - 2026-12-10
- Hardened buffer memory safety, atomic backups and autosaves, async-signal-safe shutdown, undo grouping, configuration validation, and CLI option parsing.
- Fixed trailing empty line and CRLF line-ending preservation across saves and autosaves.
- Fixed EPUB forward cross-chapter links, cross-chapter footnotes, XML escaping, EPUB 2 compliance, image deduplication, and archive error handling.
- Improved HTML, XML, LaTeX, and Man exports with YAML front-matter stripping, reference-link resolution, heading anchors, LaTeX escaping/tables/footnotes, and `md2epub` UTF-8 locale initialization.
- Fixed soft-wrap viewport scrolling and cursor positioning, tab-width alignment across editor rendering and column ruler, wide-character horizontal scrolling, modal dialog layouts and resize handling, bottom prompt editing, search UTF-8/regex edge cases, and large-file preview re-rendering.
- Improved Markdown parsing, preview rendering, and structured editing (code fences, intraword underscores, balanced URL parentheses, nested lists, escaped table pipes, multi-line format wrapping, YAML escaping, and TOC/slug handling).
- Expanded the automated test suite with unit, CLI, EPUB, and PTY checks, and updated the build, packaging scripts, and documentation.

## 0.2.1 - 2026-12-06
- Added `Alt+N` in-editor Markdown Table of Contents generator inserting a multi-level numbered list (`#`, `##`, `###`) with clickable `#slug` links at the cursor.
- Added a pedagogic, interactive `MANUAL.md` user manual showcasing all editor features and keybindings (installed to `$(docdir)`).
- Added `M-q` Markdown-aware reflow for paragraphs, lists, blockquotes, footnotes, pipe tables, and selections, with soft unflow and CR/CRLF cleanup when no wrap column is active.
- Set default line wrapping to Hard wrap at 68 columns and added an interactive Settings & Preferences modal (`Alt+.`).
- Added a 5th bottom shortcut hint row, a scrollable `3: User Guide` tab with UTF-8 word-wrapping in the online help modal, bracketed paste mode, inline Markdown & heading shortcuts, multi-line indent/unindent, smart table cell navigation, `Shift+F3` backward repeat, and case-sensitive/POSIX ERE regex search toggles.
- Fixed GCC 15 `-Werror=restrict` build errors, EPUB footnote rendering, and added `EPUB/cover.xhtml` generation.
- Throttled `#file#` autosaves to 15s with crash-recovery prompts on open and honored `make_backup` and `tab_size` settings.
- Reformatted all C source and header files to Linux kernel coding style.

## 0.2.0 - 2026-11-24
- Added built-in UNIX/Linux manual page (`.1` roff) export backend and menu option.
- Stepped minor release version to 0.2.0.

## 0.1.3 - 2026-11-24
- Added a cross-platform prerequisite installer for major Linux distributions and macOS.
- Upgraded the build system to GNU-style `./configure` and `make` with standard installation paths and out-of-tree build support.
- Added multi-distribution Linux packaging support for Debian, Ubuntu, RHEL/Fedora/openSUSE, Arch, Alpine, Void, Gentoo, Nix, Snap, and portable release tarballs.
- Enabled strict C11 compile-time warnings, sanitizer build support, and string-safety hardening across the codebase.
- Hardened string, buffer, UTF-8, path, and exporter bounds handling to prevent potential buffer overruns and over-reads.

## 0.1.2 - 2026-11-22
- Added a native EPUB 2/3 e-book publishing engine with chapter splitting, multi-file book bundling, local image embedding, and table of contents generation without requiring Pandoc.
- Added the standalone `md2epub` command-line converter, manual page, multi-chapter book showcase, and pandoc-free export verification script.
- Added an interactive Document Metadata editor with cover image selection and YAML front-matter synchronization.
- Added three-mode line wrapping (Soft by default, Hard, and Off) plus context-sensitive paragraph reflow and unflow.
- Defaulted HTML, XML, LaTeX, and EPUB exports to the built-in C11 converters while keeping Pandoc as an optional backend.

## 0.1.1 - 2026-11-22
- Added extended Markdown support including footnotes with bidirectional navigation, nested lists, reference links, autolinks, and table column alignment.
- Added document statistics, bracket/delimiter matching, dual-pane mouse navigation, and a synchronized preview cursor indicator.
- Added persistent configuration, a toggleable shortcut bar, CRLF line-ending preservation, and Emacs-style backup and recovery files.
- Improved performance and readability on large files with viewport-scoped rendering and responsive preview soft-wrapping.
- Added MIT licensing, modularized core subsystems, and added Doxygen and project documentation.

## 0.1.0 - 2026-11-21
- Initial release with dual-pane split preview, in-place rich syntax styling, and fullscreen reader mode.
- Added a UTF-8 text buffer with multi-level undo/redo and nano-compatible controls.
- Added the column ruler, outline navigator, hypertext file linking, and multi-file export to HTML, XML, LaTeX, and EPUB.
