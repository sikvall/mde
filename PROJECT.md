# mde — Project Overview & Developer Guide

> Current release: **v0.3.3** (2026-12-31) — pure C11 codebase
> compiling warning-free with `gcc`, `ncursesw`, and `libzip`.  See
> [`CHANGELOG.md`](CHANGELOG.md) for release history and
> [`PLAN.md`](PLAN.md) for prioritized upcoming work.

---

## 1. What `mde` Is

**mde** ("Markdown Editor") is a full-screen, text-mode (TUI) editor
specialized for writing, navigating, previewing, and publishing
Markdown (`.md`) documents. It is written in **pure C11** on top of
**`ncursesw`** and **`libzip`**, with Pandoc supported only as an
optional external export engine.

- **Author / owner:** Täpp Anders Sikvall
- **Repository:** `git@github.com:sikvall/mde.git` (branch `main`)
- **License:** MIT
- **Version:** `0.3.3` (single source of truth: `src/version.h`)
- **Platform:** Linux/Unix terminals (including WSL)

### Core Product Tenets
1. **Distraction-Free Writing & Live Dual-Pane Preview**: Flicker-free terminal rendering with steady non-flashing cursors (`█` insert, `_` overwrite) across Split, In-Place Rich, and Fullscreen Preview modes.
2. **Familiar Control Shortcuts**: Intuitive shortcuts (`^X` exit, `^S` save, `^W` write out / save as, `^O` open, `^F` find, `^R` replace, `^K` cut, `^U` paste, `^G` help, `M-U`/`M-E` undo/redo) plus Markdown authoring and navigation shortcuts.
3. **Multi-File Document & Book Authoring**: Local link following (`F7`/`Alt+O`), link/footnote history (`F8`/`Alt+-`), outline navigation (`F9`/`Alt+T`), and built-in multi-file export (HTML5, XML/DocBook 5, EPUB 2/3, LaTeX, and UNIX man pages).
4. **Data Safety First**: Atomic temp-file saves with symlink resolution and permission preservation, CRLF/LF and trailing-newline fidelity, exact dirty tracking, background file-change detection (silent reload preserving cursor position on clean buffers; reload/keep prompt on dirty buffers), save/discard prompts, async-signal-safe shutdown, and Emacs-style `~` backup and `#file#` recovery files.
5. **Minimal Runtime Dependencies**: Pure C11 standard library + `libncursesw` + `libzip`.

---

## 2. Quick Reference for Developers

```bash
./configure          # Detect C11 compiler, ncursesw, libzip, and generate Makefile
make                 # Build binaries -> bin/mde, bin/md2epub (objects in obj/ with .d deps)
make check           # Build & run C11 unit test suite -> bin/test_runner (1127 assertions)
make fuzz            # Build & run automated lexer/UTF-8 fuzz harness -> bin/fuzz_runner
python3 tests/test_cli_pty.py  # Run non-interactive CLI, EPUB, and PTY smoke tests
make sanitize        # Build and test with AddressSanitizer & UBSan
./scripts/verify_no_pandoc.sh  # Verify all exports succeed without Pandoc on PATH
make check-packaging # Validate packaging manifests, archives, and distro configure profiles
make clean           # Remove build outputs (preserves packaged release artifacts in bin/)
make distclean       # Also remove Makefile, config.log, config.status
sudo make install    # Install binaries, man pages, and docs to $(prefix) (/usr/local)
make dist            # Create distributable source tarball -> mde-<version>.tar.gz

# Running mde
./bin/mde examples/demo.md    # Default responsive visual soft wrap
./bin/mde -w soft notes.md    # Responsive visual soft wrapping
./bin/mde -w 100 notes.md     # Custom 100-column hard line wrap
./bin/mde --wrap=off notes.md # Disable line wrapping (horizontal scrolling)
./bin/mde --css style.css doc.md # Custom CSS stylesheet for HTML5 export
./bin/mde -- -literal.md      # End of options; open filename starting with '-'
./bin/mde -h | -v             # Usage / version metadata
```

- **Build System:** GNU-style `./configure` + `Makefile.in` supporting out-of-tree VPATH builds, `--prefix`, `--enable-debug`, `--enable-sanitize`, `--disable-werror`, `DESTDIR`, `install-strip`, `uninstall`, and `dist`.
- **Compiler & Flags:** `-std=c11 -MMD -MP` with strict warning flags + `-Werror`, `-O2`, and `-lncursesw -lzip`.

---

## 3. Project Structure

```
mde/
├── configure                 # GNU-style POSIX configure script
├── Makefile.in               # Build, check, install, dist, and packaging template
├── README.md                 # User documentation and keybindings guide
├── MANUAL.md                 # Interactive user manual (installed to $(docdir))
├── CHANGELOG.md              # Release history (0.1.0 to 0.3.3)
├── PLAN.md                   # Prioritized future roadmap and open tasks
├── PROJECT.md                # Architecture overview and developer guide
├── LICENSE                   # Software license
├── packaging/                # Linux packaging (debian, rpm, arch, alpine, void, gentoo, nix, snap)
├── examples/                 # Interactive sample documents (demo.md, advanced.md, book/)
├── man/                      # UNIX manual pages (mde.1, md2epub.1)
├── scripts/                  # Build, packaging, keybinding, and no-pandoc verification scripts
├── src/
│   ├── version.h             # Centralized version macros and app metadata
│   ├── config.h / .c         # Configuration loader/saver (~/.config/mde/config)
│   ├── backup.h / .c         # Atomic tilde (~) backups and #file# autosave recovery
│   ├── buffer.h / .c         # Dynamic line buffer, CRLF fidelity, atomic saves, disk-stat watching
│   ├── undo.h / .c           # Multi-level grouped undo/redo action stacks
│   ├── utf8.h / .c           # UTF-8 boundary, codepoint, and tab-aware visual width math
│   ├── markdown.h / .c       # Streaming Markdown lexer, MdFenceState, and slug generator
│   ├── renderer.h / .c       # Preview renderer with soft-wrap, tables, and cursor mapping
│   ├── editor.h / .c         # Core editor state, soft-wrap geometry, navigation, reflow
│   ├── editor_link.c         # Hypertext links, footnote jumps, history, and TOC generator
│   ├── editor_search.c       # Substring and POSIX ERE regex search & replace
│   ├── epub.h                # Native EPUB 2/3 converter API and metadata structures
│   ├── export.h / .c         # Export dispatcher, link graph crawler, reference-link resolver
│   ├── export_internal.h     # Shared export document structures and helpers
│   ├── export_epub.c         # Two-pass native C11 EPUB 2/3 builder (libzip)
│   ├── export_math.c         # LaTeX math to PNG renderer for EPUB export
│   ├── export_html.c         # Built-in standalone HTML5 exporter
│   ├── export_xml.c          # Built-in structured XML / DocBook 5 exporter
│   ├── export_latex.c        # Built-in LaTeX exporter
│   ├── export_man.c          # Built-in UNIX man(7) roff exporter
│   ├── md2epub_main.c        # Standalone md2epub CLI entry point
│   ├── theme.h / .c          # 256-color and 16-color ncurses palette & token styles
│   ├── ui.h / .c             # Screen layout, ruler, gutter, status/hint bars, prompts
│   ├── ui_internal.h         # Shared modal box drawing and UTF-8 input helpers
│   ├── ui_dialog_*.c         # Modals: file, help, export, metadata, outline, settings, stats
│   └── main.c                # Event loop, CLI parsing, signal handling, key & mouse dispatch
└── tests/
    ├── test_runner.c         # C11 unit test suite (1127 assertions)
    ├── fuzz_runner.c         # Automated Markdown lexer & UTF-8 fuzz harness (make fuzz)
    └── test_cli_pty.py       # Non-interactive CLI, EPUB, and PTY smoke test suite
```

---

## 4. Key Subsystems & Architecture

- **Buffer, Undo & Backups (`buffer.c`, `undo.c`, `backup.c`)**: Dynamic line array with `Buffer.has_crlf_endings` and shared `buffer_write_stream()` preserving CRLF/LF and trailing empty lines. Saves and backups write to sibling temp files (`mkstemp`), preserve permissions, refuse symlinks, and atomically `rename()`. `buffer_file_changed_on_disk()` tracks nanosecond `mtime`, size, inode, and device IDs for background reload detection. Undo actions use monotonic group IDs separating typing batches, cursor moves, and composite edits.
- **Configuration (`config.c`)**: Loads and persists settings (`wrap_mode`, `wrap_col`, `tab_size`, `make_backup`, `view_mode`, `show_keybindings`) in `~/.config/mde/config` (or `$XDG_CONFIG_HOME/mde/config`, falling back to `~/.mde/config`).
- **Markdown Lexer & Renderer (`markdown.c`, `renderer.c`)**: Single-pass streaming line lexer with explicit `MdFenceState` fence matching, colon (`:` / `::` / `: :`) block indentation and definition-term detection (`md_detect_colon_indent`, `md_is_def_term_at`), intraword `_` rules, balanced URL parentheses, `O(N)` delimiter bounds, and `md_slugify_heading()`. `render_document_range()` renders viewport-scoped previews on large (`>1000`-line) files with responsive wrapping, aligned Unicode box tables, and synchronized cursor mapping (`renderer_get_cursor_vcol`).
- **Editor & Soft-Wrap Geometry (`editor.c`, `editor_link.c`, `editor_search.c`)**: Shared visual-wrap helpers (`editor_line_visual_rows`, `editor_soft_wrap_locate`, `editor_soft_wrap_col_to_byte`, `scroll_subline`) and `tab_size`-aware column math keep editor navigation, rendering, column ruler, and mouse clicks aligned 1:1.
- **Native Exporters & EPUB Engine (`export*.c`, `md2epub_main.c`)**: Built-in C11 converters for HTML5, XML, LaTeX, Man, and EPUB 2/3 (strict OCF `mimetype` at offset 0, two-pass cross-chapter link/footnote resolution, YAML front-matter parsing and title-page generation, document title used as the first section heading when the body has no H1, canonical image bundling via `libzip`, and LaTeX math rendered to PNG via optional `latex` + `dvipng`, with a warning and source fallback when those tools are missing).
- **TUI & Modals (`ui.c`, `ui_dialog_*.c`, `main.c`)**: Wide-character `ncursesw` UI with `attr_set` attribute safety, OSC 52 mouse clipboard integration, bracketed paste, `KEY_RESIZE` handling, and staging-buffer bottom prompts.

---

## 5. Development Workflow & Project Constraints

1. **Pure C11 & Minimal Dependencies**: Keep the codebase pure C11 with no external library dependencies beyond `ncursesw` and `libzip` (Pandoc remains strictly optional).
2. **Warning-Free Compilation**: Strict C11 flags with `-Werror` must pass cleanly at all times.
3. **Verification**: Run `make check`, `python3 tests/test_cli_pty.py`, and out-of-tree `--enable-sanitize` tests after code changes, and add unit tests in `tests/test_runner.c` for new features or bug fixes.
4. **Commit & Push Protocol**: Propose git commit messages and wait for explicit user confirmation before committing; only the user pushes to the remote repository.
5. **File Permissions**: Keep directories, scripts, and executables at `0755`, and regular files (source, headers, docs, configs, packaging manifests) at `0644`.
6. **License Safety**: Never quote or output verbatim MIT license text in responses.
7. **Documentation Synchronization**: Whenever keybindings, features, or CLI options change, keep `README.md`, `MANUAL.md`, `man/mde.1`, `man/md2epub.1`, `CHANGELOG.md`, `scripts/generate_keybindings.py`, `src/ui_dialog_help.c`, and `PROJECT.md` in sync.


