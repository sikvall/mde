# mde — Markdown Editor (TUI)

`mde` is a full-screen terminal editor for writing, previewing, and publishing Markdown (`.md`) documents. It is written in C11 using `ncursesw` and `libzip`, with Pandoc supported only as an optional export backend.

```
┌──────────────────────────────────────────────┬──────────────────────────────────────────────┐
│ COL │ ····+···10···+···20···+···30···+···40  │   PREVIEW                                    │
│ ▶ 1 │ # Project Roadmap                      │   Project Roadmap                            │
│   2 │                                        │   ═══════════════════════════════════════    │
│   3 │ ## Current Sprint                      │   Current Sprint                             │
│   4 │ - [x] Core line buffer & UTF-8 engine  │   ───────────────────────────────────────    │
│   5 │ - [x] Markdown lexer & parser          │   ☑  Core line buffer & UTF-8 engine         │
│   6 │ - [ ] Export to HTML / PDF             │   ☑  Markdown lexer & parser                 │
│   7 │                                        │   ☐  Export to HTML / PDF                    │
│   8 │ ```c                                   │   ┌── [ c ] ─────────────────────────────    │
│   9 │ printf("Hello mde!\n");                │   │ printf("Hello mde!\n");                  │
│  10 │ ```                                    │   └──                                        │
│   ~ │                                        │                                              │
├─────┴────────────────────────────────────────┴──────────────────────────────────────────────┤
│ [ SPLIT ]  demo.md [*]                    INS | W:68 | Ln 1, Col 1 | 38 words | UTF-8       │
│  ^G Help      ^W Save As   ^F Find      ^K Cut       ^T Task      ^C Location               │
│  ^X Exit      ^O Open      ^S Save      ^U Paste     ^R Replace   F2 View                   │
└─────────────────────────────────────────────────────────────────────────────────────────────┘
```

For a complete interactive walkthrough, open [MANUAL.md](MANUAL.md) inside `mde` (`mde MANUAL.md`).

---

## Features

- Three view modes (`F2` / `Alt+P`): Dual-Pane Split, In-Place Rich, and Fullscreen Rendered Preview.
- Nano-compatible keybindings with context-aware, clickable grouped bottom shortcut rows (`F10` cycles Full / Compact / Hidden) and a 3-tab interactive help overlay (`F1` / `Ctrl+G`).
- Three line-wrap modes (`F4` / `Alt+L`): Soft wrap (default), Hard wrap (68 columns), and Off (horizontal scroll), plus Markdown-aware reflow/unflow (`M-q` / `Alt+J`).
- Fenced code block syntax highlighting (`c`/`cpp`, `sh`/`bash`, `python`, `json`, `markdown`/`md`, `html`/`xml`), dead-link & `#anchor` validator (`Alt+V`), and 7 built-in color themes (plus custom themes under `~/.config/mde/themes/`) selectable in Settings (`Alt+.`).
- Markdown authoring helpers: smart list and `:` indentation continuation, definition lists (`Term` / `: Definition`), task checkboxes (`Ctrl+T`), inline formatting (`Alt+B`, `Alt+*`, `Alt+C`, `Alt+S`), ATX heading cycling (`Alt+#`, `Alt+1`–`5`), Table of Contents generation (`Alt+N`), pipe table cell navigation (`Tab`/`Shift+Tab`), and bracket/delimiter jumping (`M-M` / `F11` / `Ctrl+]`).
- Multi-file hypertext authoring: file picker link insertion (`F6` / `Alt+H`), following local links, `#heading` anchors, and footnotes (`F7` / `Alt+O`), navigation history (`F8` / `Alt+-`), and document outline (`F9` / `Alt+T`).
- Built-in C11 export (`F5` / `Alt+X`) to HTML5 (with custom `--css` / `export_css` support), XML, EPUB 2/3 (with EPUB 3 `landmarks` nav), LaTeX, and UNIX `man(7)` pages — plus direct PDF export via optional `pandoc` (`xelatex`/`pdflatex`/`weasyprint`) — with recursive linked-file bundling, YAML front-matter editor (`Alt+I`), smart typographical punctuation, UTF-8 BOM ingestion, and standalone `md2epub` CLI. When YAML front matter is present, HTML and EPUB exports include a title page built from that metadata, and the document title is used as the first section heading when the body has no H1. EPUB export renders LaTeX math (`$...$`, `$$...$$`, `\(...\)`, `\[...\]`) to bundled PNG images when `latex` and `dvipng` are installed. If those tools are missing, export warns and keeps the original math source.
- Data safety: atomic saves preserving permissions, symlinks, CRLF/LF endings, and trailing blank lines; multi-level grouped undo/redo; tilde backups (`~`); throttled `#file#` autosave with crash recovery; automatic background file-change detection (silent reload preserving cursor position on clean buffers, or reload/keep prompt on modified buffers); and persistent settings (`Alt+.`) in `~/.config/mde/config`.
- Full UTF-8 support, mouse selection and OSC 52 clipboard sync, bracketed paste, case-sensitive and POSIX ERE regex search/replace, and live document statistics (`Alt+D`).

---

## Building and Installing

### Prerequisites

- C11 compiler (`gcc` or `clang`) and `make`
- `ncursesw` development headers (`libncurses-dev` / `ncurses-devel` / `ncurses`)
- `libzip` development headers (`libzip-dev` / `libzip-devel` / `libzip`)

Install prerequisites automatically on supported systems:

```bash
./scripts/install_prerequisites.sh
```

### Compile, Test, and Install

```bash
./configure
make
make check
sudo make install
```

Compiled binaries are placed at `bin/mde` and `bin/md2epub`.

Common `./configure` options:
- `--prefix=/usr` — install under `/usr` instead of `/usr/local`
- `--enable-debug` — build with `-g -O0 -DDEBUG`
- `--enable-sanitize` — build with AddressSanitizer and UndefinedBehaviorSanitizer
- `--disable-werror` — do not treat compiler warnings as errors
- `--with-ncursesw=DIR` / `--with-libzip=DIR` — custom library prefixes

Additional test and install targets:

```bash
python3 tests/test_cli_pty.py    # CLI, EPUB, and PTY smoke tests
./scripts/verify_no_pandoc.sh    # Verify exports without Pandoc on PATH
sudo make install-strip          # Install stripped binaries
sudo make uninstall              # Remove installed files
```

---

## Usage

```bash
mde MANUAL.md                    # Open the interactive user manual
mde notes.md                     # Default soft wrap (non-empty files open in Reading mode; F2 to edit)
mde -w soft notes.md             # Visual soft wrapping
mde -w 100 notes.md              # Hard wrap at 100 columns
mde --wrap=off notes.md          # Disable wrapping
mde -- -file.md                  # Open a filename starting with '-'
mde --help
mde --version
```

### `mde` Command-Line Options

| Option | Description |
|---|---|
| `-h`, `--help` | Show usage and keybindings summary |
| `-v`, `--version` | Show version and build metadata |
| `-w <spec>`, `--wrap <spec>`, `--wrap=<spec>` | Set wrap mode (`hard`, `soft`, `off`, or `20`–`255`) |
| `--css <file>`, `--css=<file>` | Custom CSS file (inlined) or URL for HTML5 export |
| `--` | End of options; treat remaining arguments as file paths |

---

## Exporting and `md2epub`

Press `F5` or `Alt+X` inside `mde` to export to HTML5 (`.html`), XML (`.xml`), EPUB 2/3 (`.epub`), LaTeX (`.tex`), UNIX man page (`.1`), or PDF (`.pdf`, via optional `pandoc`). Within the menu, press `L` to toggle linked-file bundling, `E` to switch between Built-in and Pandoc engines, `M` to edit document metadata (`Alt+I`), and `Tab` to edit the output path. Custom HTML stylesheets can be passed via `--css <file>` or persisted with `export_css = <path>` in `~/.config/mde/config`.

The standalone `md2epub` binary compiles single files or linked multi-chapter books (see `examples/book/main.md`) directly into OCF-compliant EPUB 2/3 archives. LaTeX math is rendered to PNG pictures and packed into the e-book (`latex` + `dvipng`). If those tools are not installed, `md2epub` prints a warning and writes the original math source:

```bash
md2epub notes.md
md2epub examples/book/main.md -o book.epub
md2epub -2 --cover cover.jpg --title "My Book" --author "Jane Doe" manuscript.md
md2epub -q -o dist/handbook.epub handbook.md
```

Run `md2epub --help` or `man md2epub` for the full option list and YAML front-matter keys (`title`, `author`, `language`, `date`, `publisher`, `identifier`, `rights`, `description`, `cover`, `css`).

---

## Keybindings

| Shortcut | Action |
|---|---|
| `Ctrl+G` / `F1` | Open Help overlay (Cheat Sheet, Markdown Guide, User Guide) |
| `Ctrl+X` | Exit editor (prompts if unsaved changes exist) |
| `Ctrl+S` | Save current file |
| `Ctrl+O` | Open file dialogue |
| `Ctrl+W` | Write Out (Save As dialogue) |
| `F2` / `Alt+P` | Cycle view modes (Split, In-Place, Preview) |
| `F4` / `Alt+L` | Cycle wrap modes (Hard, Off, Soft) |
| `F5` / `Alt+X` | Open Export Menu (HTML, XML, EPUB, LaTeX, Man, PDF) |
| `Alt+I` | Edit document & EPUB metadata (YAML front matter) |
| `Alt+.` | Open Settings & Preferences (wrap, tab size, theme, hints) |
| `F6` / `Alt+H` | Insert relative file link `[Label](file.md)` |
| `F7` / `Alt+O` | Follow link, `#heading` anchor, or footnote |
| `F8` / `Alt+-` | Navigate back in link/footnote history |
| `F9` / `Alt+T` | Open Document Outline (H1–H6) |
| `Alt+V` | Validate local file links & `#heading` anchors |
| `Alt+D` | Show document and selection statistics |
| `F10` / `F12` / `Alt+K` | Cycle bottom shortcut hint rows (Full / Compact / Hidden) |
| `M-M` / `F11` / `Ctrl+]` | Jump to matching bracket or Markdown delimiter |
| `Ctrl+F` / `Ctrl+Q` | Find forward / Search backward (`Alt+C` Case, `Alt+X` Regex) |
| `Ctrl+R` / `Alt+R` / `Ctrl+\` | Search and Replace (Yes / No / All) |
| `Alt+W` / `F3` / `Shift+F3` | Repeat search (forward / last direction / backward) |
| `M-G` / `Alt+:` / `Ctrl+/` | Go to line (and optional column) |
| `Alt+A` / `Ctrl+6` / `Ctrl+Space` | Toggle selection mark |
| `Ctrl+K` / `Alt+6` / `Ctrl+U` | Cut / Copy / Paste (OSC 52 clipboard sync) |
| `Alt+U` / `Alt+E` | Undo / Redo |
| `M-q` / `Alt+J` | Reflow paragraph, list, `:` indent, blockquote, or table (unflow if Soft/Off) |
| `Ctrl+T` | Toggle task checkbox `[ ]` / `[x]` |
| `Alt+B`, `Alt+*`, `Alt+C`, `Alt+S` | Bold, Italic, Inline Code, Strikethrough |
| `Alt+#`, `Alt+0`–`5` | Cycle or toggle ATX heading levels |
| `Alt+N` | Insert or refresh Table of Contents (`[TOC]` / `<!-- toc -->`) |
| `Tab` / `Shift+Tab` | Indent / unindent line or selection; jump cells inside tables |
| `Ins` | Toggle Insert / Overwrite mode |
| `Esc` | Clear selection mark or cancel prompt/dialog |

---

## Packaging

Native recipes for Debian/Ubuntu, RHEL/Fedora/openSUSE, Arch, Alpine, Void, Gentoo, Nix, Snap, and portable tarballs are in [packaging/README.md](packaging/README.md).

| Target | Output |
|---|---|
| `make deb` | Debian / Ubuntu `.deb` package |
| `make rpm` | RPM package via `packaging/rpm/mde.spec` |
| `make arch` | Arch Linux `.pkg.tar.zst` |
| `make alpine` | Alpine Linux `.apk` |
| `make pkg-tarball` | Portable Linux binary tarball with `install.sh` |
| `make release` | Build all available packages/tarballs + docs + `SHA256SUMS` into `mde-<VERSION>/` for GitHub Release upload |
| `make check-packaging` | Verify packaging manifests, archives, and build profiles |

---

## Documentation and License

- [MANUAL.md](MANUAL.md) — interactive user manual
- [CHANGELOG.md](CHANGELOG.md) — release history
- [PROJECT.md](PROJECT.md) — architecture and developer guide
- [man/mde.1](man/mde.1) and [man/md2epub.1](man/md2epub.1) — manual pages

Released under the MIT License ([LICENSE](LICENSE)).
