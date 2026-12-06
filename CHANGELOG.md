# Changelog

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
- Enabled strict C11 compile-time warnings across the codebase.
- Hardened string, buffer, UTF-8, path, and exporter bounds handling to prevent potential buffer overruns and over-reads.

## 0.1.2 - 2026-11-22
- Added a native EPUB 2/3 e-book publishing engine with chapter splitting, multi-file book bundling, local image embedding, and table of contents generation without requiring Pandoc.
- Added the standalone `md2epub` command-line converter, manual page, and multi-chapter book showcase.
- Added an interactive Document Metadata editor with cover image selection and YAML front-matter synchronization.
- Added three-mode line wrapping (Soft by default, Hard, and Off) plus context-sensitive paragraph reflow and unflow.
- Defaulted HTML, XML, LaTeX, and EPUB exports to the built-in C11 converters while keeping Pandoc as an optional backend.

## 0.1.1 - 2026-11-22
- Added extended Markdown support including footnotes with bidirectional navigation, nested lists, reference links, autolinks, and table column alignment.
- Added document statistics, bracket/delimiter matching, dual-pane mouse navigation, and a synchronized preview cursor indicator.
- Added persistent configuration, a toggleable shortcut bar, CRLF line-ending preservation, and Emacs-style backup and recovery files.
- Improved performance and readability on large files with viewport-scoped rendering and responsive preview soft-wrapping.
- Added MIT licensing and project documentation.

## 0.1.0 - 2026-11-21
- Initial release with dual-pane split preview, in-place rich syntax styling, and fullscreen reader mode.
- Added a UTF-8 text buffer with multi-level undo/redo and nano-compatible controls.
- Added the column ruler, outline navigator, hypertext file linking, and multi-file export to HTML, XML, LaTeX, and EPUB.
