---
title: "mde User Manual & Interactive Guide"
author: "Täpp Anders Sikvall"
language: en
date: 2026-12-31
publisher: "mde Project"
rights: "MIT License"
description: "A hands-on, pedagogic manual for mde — the full-screen C11 Markdown editor. Open this file inside mde to try every feature live."
---

# mde User Manual & Interactive Guide

Welcome to **mde** (`v0.3.2`) — a fast, full-screen terminal Markdown
editor written in pure C11 and `ncursesw`.

> **Tip: Open this manual inside `mde`!**
> Run `mde MANUAL.md` in your terminal. Every section below doubles as
> a live playground: you can toggle checkboxes with `Ctrl+T`, follow
> links and footnotes with `F7`, navigate tables with `Tab`, reflow
> paragraphs and lists with `M-q`, and undo any experiment with
> `Alt+U`.[^live]

## Table of Contents

1. [Getting Started & Workspace Tour](#1-getting-started--workspace-tour)
2. [View Modes & Visual Aids](#2-view-modes--visual-aids)
3. [Essential Editing, Selection & Clipboard](#3-essential-editing-selection--clipboard)
4. [Markdown Formatting & Structure](#4-markdown-formatting--structure)
5. [Line Wrapping & Smart Reflow (`M-q`)](#5-line-wrapping--smart-reflow-m-q)
6. [Working with Markdown Tables](#6-working-with-markdown-tables)
7. [Search, Replace & Navigation](#7-search-replace--navigation)
8. [Hypertext Links, Footnotes & Multi-File Books](#8-hypertext-links-footnotes--multi-file-books)
9. [Metadata & Multi-Format Exporting](#9-metadata--multi-format-exporting)
10. [Settings, Backups & Crash Recovery](#10-settings-backups--crash-recovery)
11. [Complete Keybindings Reference](#11-complete-keybindings-reference)
12. [Interactive Practice Checklist](#12-interactive-practice-checklist)

---

## 1. Getting Started & Workspace Tour

Launch `mde` from the shell with an optional filename and wrap
specification:

```bash
mde MANUAL.md                # Open with default Soft wrap (Reading mode; F2 to edit)
mde -w 80 notes.md           # Start with Hard wrap at 80 columns
mde -w hard notes.md         # Start with Hard wrap at 68 columns
mde --wrap=off notes.md      # Disable line wrapping completely
mde --help                   # Print CLI usage and shortcuts
mde --version                # Print version and build metadata
```

When `mde` opens, the screen is organized into four clean areas:

- **Top Column Ruler**: Displays column ticks (`·`), 5-column pluses
  (`+`), 10-column numbers, a vertical wrap guide (`┆`) at your active
  Hard wrap column, and a live cursor pointer (`▼`).
- **Editor & Preview Panes**: Line numbers sit in the left gutter with
  an active-line arrow (`▶`). In Split View (the default), a live
  rendered preview scrolls in sync on the right.
- **Status Bar**: Shows view mode (`[ SPLIT ]`), filename, dirty flag
  (`[*]`), input mode (`INS` / `OVR`), wrap state (`W:68`, `W:SOFT`,
  or `W:OFF`), cursor position (`Ln`, `Col`), word count, and encoding.
- **Bottom Shortcut Hint Rows**: Up to five grouped, context-aware,
  clickable Nano-style shortcut rows (`FILE`, `EDIT`, `NAV`, `MD`,
  `MISC`, switching automatically to `READ`/`FIND` in Preview mode and
  `SEL`/`FMT` when text is selected). Press **`F10`**, **`F12`**, or
  **`Alt+K`** to cycle **Full (5 rows) → Compact (2 rows) → Hidden**.

> **Need quick help while editing?**
> Press **`Ctrl+G`** or **`F1`** to open the word-wrapped three-tab
> Help overlay (`1: Cheat Sheet`, `2: Markdown Guide`,
> `3: User Guide`). Switch tabs with `1`–`3`, `Tab`, or `←`/`→`.

---

## 2. View Modes & Visual Aids

Press **`F2`** or **`Alt+P`** to cycle through three view modes:

1. **Split View (Default)**: Raw Markdown on the left, live rendered
   preview on the right. Clicking in the preview jumps the editor
   cursor to the corresponding source line (and follows links!).
2. **In-Place Rich View**: Full-width editor with syntax highlighting
   and prominent active-line Markdown markers so `#`, `**`, and `` ` ``
   glow while you edit them.
3. **Preview View**: Fullscreen rendered reader that still supports
   live editing and cursor navigation.

### Cursor & Input Modes

- The cursor is always **steady** (never flashes).
- Press **`Ins`** to switch between **Insert mode** (steady block `█`)
  and **Overwrite mode** (steady underscore `_`).
- Press **`Ctrl+L`** to force a clean screen redraw if terminal output
  is ever disturbed.

---

## 3. Essential Editing, Selection & Clipboard

`mde` uses familiar GNU `nano`-compatible control keys:

- **Save & File Operations**: `Ctrl+S` saves immediately (opening the
  file picker if untitled), `Ctrl+W` opens **Write Out (Save As)** with
  overwrite protection, `Ctrl+O` opens **Open**, and `Ctrl+X`
  exits (prompting if unsaved changes exist).
- **Undo & Redo**: Press **`Alt+U`** to undo and **`Alt+E`** to redo.
  Compound operations (paste, reflow, multi-line indent, replace-all)
  undo in a single atomic step, and undoing back to your saved state
  automatically clears `[*]`.
- **Selection Mark**: Press **`Alt+A`**, **`Ctrl+6`**, or
  **`Ctrl+Space`** to drop a selection anchor, then move the cursor
  with arrow keys, `Ctrl+A`/`Ctrl+E`, or mouse drag. Press **`Esc`**
  to clear the mark.
- **Cut, Copy & Paste**: **`Ctrl+K`** cuts the selection (or the
  entire current line if nothing is selected), **`Alt+6`** copies the
  selection (or line), and **`Ctrl+U`** pastes. Copy and cut sync with
  your host terminal clipboard via **ANSI OSC 52**.
- **Terminal Bracketed Paste**: Pasting multi-line text directly from
  your terminal is automatically captured as one atomic undo group with
  CR/CRLF normalized — no duplicate list bullets or broken code blocks!
- **Multi-Line Indent & Unindent**: Select several lines and press
  **`Tab`** (or `Alt+}`) to indent all of them by `tab_size` spaces, or
  **`Shift+Tab`** (or `Alt+{`) to unindent them atomically.

---

## 4. Markdown Formatting & Structure

### Headings (H1 through H6)

Press **`Alt+#`** (or **`Alt+0`**) to cycle the current line through
plain text and `H1`–`H6`, or press **`Alt+1`** through **`Alt+5`** to
set or toggle a specific heading level directly. Press **`Alt+N`** at
any time to generate and insert a multi-level numbered **Table of
Contents** for `#`, `##`, and `###` headings right at the cursor
position (with clickable `#slug` links navigable via `F7` / `Alt+O`).
If your cursor is on a `[TOC]` placeholder line, `Alt+N` replaces it
in-place; if your document contains `<!-- toc -->` and `<!-- /toc -->`
delimiters, `Alt+N` refreshes the enclosed TOC block automatically
without disturbing surrounding text.

#### Example H4 Subheading
##### Example H5 Subheading
###### Example H6 Subheading

### Inline Emphasis & Code

With no selection, formatting shortcuts insert a matched pair and place
your cursor in the middle. With a selection active, they wrap the
selected text:

| Shortcut | Syntax | Rendered Result |
| :--- | :--- | :--- |
| `Alt+B` | `**bold**` | **bold text** |
| `Alt+*` / `Alt+_` | `*italic*` | *italic text* |
| *(combine both)* | `***both***` | ***bold and italic*** |
| `Alt+C` / ``Alt+` `` | `` `code` `` | `inline_code()` |
| `Alt+S` / `Alt+~` | `~~strike~~` | ~~strikethrough~~ |

### Lists & Task Checkboxes

Pressing **`Enter`** on a bullet (`-`, `*`, `+`), numbered item
(`1.`), or task (`- [ ]`) automatically continues the list with
matching indentation and incremented numbering. Press **`Enter`** on an
empty bullet to exit the list.

- Unordered item one
  - Nested unordered child item (indented with `Tab`)
- Unordered item two

1. First ordered step
2. Second ordered step
   1. Nested ordered sub-step

Press **`Ctrl+T`** on any line to toggle a task checkbox (or turn a
plain line into `- [ ] `):

- [x] Opened `MANUAL.md` in `mde`
- [ ] Try pressing `Ctrl+T` on this line to check it off!

### Blockquotes, Colon Indentation, Definition Lists & Code Blocks

> A single-level blockquote renders with a vertical bar in preview.
>
> > Nested blockquotes (`> >`) preserve their exact nesting prefix
> > even when reflowed with `M-q`.

Leading `:` markers (followed by a space or tab) indent blocks cleanly
without a vertical quote bar (4 spaces per `:` level in preview).
Pressing **`Enter`** auto-continues the `: ` (or `:: `) prefix, and
pressing **`Enter`** on an empty `: ` line exits indentation mode:

: Single-level indented paragraph using `: `.
:: Double-indented paragraph using `:: ` (or `: : `).

Placing an unindented term line immediately above `: Definition` creates
a **Definition List** (`<dl>/<dt>/<dd>` in HTML/EPUB, `description` in
LaTeX, `.TP` in UNIX man pages):

Markdown
: A lightweight plain-text markup language.
mde
: A full-screen C11 terminal Markdown editor.

Fenced code blocks use triple backticks (```` ``` ````) or tildes
(`~~~`) with an optional language tag:

```c
#include <stdio.h>

int main(void)
{
	printf("Hello from mde!\n");
	return 0;
}
```

---

## 5. Line Wrapping & Smart Reflow (`M-q`)

`mde` starts in **Soft wrap mode** by default (unless
customized in `~/.config/mde/config` or via `-w`). Press **`F4`** or
**`Alt+L`** at any time to cycle wrap modes:

1. **Soft (`W:SOFT`)**: Wraps long lines visually inside the viewport
   with subtle gutter dots (`·`) without inserting physical newlines.
2. **Hard (`W:68`)**: Automatically breaks lines at word boundaries as
   you type past `wrap_col` (default 68 columns), preserving indentation
   and `> ` prefixes.
3. **Off (`W:OFF`)**: Disables wrapping; long lines scroll
   horizontally.

### Smart Markdown Reflow (`M-q` / `Alt+Q` / `Alt+J`)

Press **`M-q`** (or `Alt+J`) to reflow the Markdown object under the
cursor — or every reflowable block inside an active selection:

- **When Hard wrap has a column set** (`wrap_col > 0`): Wraps text to
  `wrap_col` with proper hanging indentation.
- **When no break column is active** (Soft wrap, Off, or
  `wrap_col == 0`): Soft-reflows (**unflows**) multi-line text into a
  single continuous line and strips unnecessary CR/CRLF breaks.
- **Supported objects**:
  - Plain and indented paragraphs
  - Unordered (`-`, `*`, `+`), ordered (`1.`, `10.`), task (`- [ ]`),
    and nested list items (from either the bullet or any continuation
    line)
  - Single and nested blockquotes (including lists, footnotes, and
    tables inside blockquotes)
  - Colon-indented blocks (`: `, `:: `, `: : `) and definition lists
    (`Term` followed by `: Definition`)
  - Footnote definitions (`[^note]: ...` with 4-space continuation
    indent)
  - Markdown pipe tables (realigning columns and `:---:` markers)
- **Protected objects** (never mangled): YAML front matter, fenced code
  blocks, headings, horizontal rules, Setext underlines, and link
  reference definitions.

### Reflow Playground (Try `M-q` Here!)

Place your cursor on the jagged paragraph or list item below and press
**`M-q`** (then press **`Alt+U`** to undo):

This short
practice paragraph
was deliberately broken across
too many jagged lines so you can test M-q reflow.

- Practice bullet item
  that wraps awkwardly
  across three short lines.

---

## 6. Working with Markdown Tables

`mde` makes Markdown pipe tables effortless to edit and read:

- **Cell Navigation**: Inside any pipe table row (without a selection),
  press **`Tab`** to jump to the next cell or row, and **`Shift+Tab`**
  to jump backward. Pressing **`Tab`** in the last cell of the last row
  automatically appends a new empty row with the same column count!
- **Auto-Alignment**: Press **`M-q`** anywhere inside a table to
  realign every column by UTF-8 visual width while preserving left
  (`:---`), center (`:---:`), and right (`---:`) alignment markers and
  escaped pipes (`\|`).
- **Live Preview**: Tables render with clean Unicode box-drawing
  borders (`┌─┬─┐`).

Try pressing `Tab`, `Shift+Tab`, and `M-q` on this practice table:

| Feature | Alignment | Shortcut |
| :--- | :---: | ---: |
| Jump next cell | center | `Tab` |
| Jump prev cell | center | `Shift+Tab` |
| Realign table | center | `M-q` |

---

## 7. Search, Replace & Navigation

### Search & Replace (Literal, Case-Sensitive & Regex)

- **`Ctrl+F`**: Find / search forward.
- **`Ctrl+Q`**: Search backward.
- **`Ctrl+R`**, **`Alt+R`**, or **`Ctrl+\`**: Interactive Search & Replace (`Y`
  Replace, `N` Skip, `A` Replace All, `Esc`/`Ctrl+C` Cancel).
- **Live Search Toggles**: Inside any search prompt, press **`Alt+C`**
  to toggle **Case-Sensitive** (`[Aa]` vs `[aa]`) and **`Alt+X`** to
  toggle **POSIX Extended Regular Expressions** (`[.*]`).
- **Repeat Matches**: **`Alt+W`** repeats forward, **`F3`** repeats in
  the last direction, and **`Shift+F3`** repeats backward.

Try searching this sample line with `Ctrl+F`, `Alt+X`, and `item-[0-9]+`:

> Sample tokens: `Alpha`, `alpha`, `item-42`, `item-108`, `item-999`.

### Fast Navigation & Matching Delimiters

- **`F9` / `Alt+T`**: Open the **Document Outline** modal listing all
  `H1`–`H6` headings; press `Enter` to jump directly to any section.
- **`Alt+G` / `Alt+:` / `Ctrl+/`**: Jump to `line` or `line, col`.
- **`Alt+M` / `F11` / `Ctrl+]` / `Alt+]`**: Jump between matching
  brackets `()`, `[]`, `{}`, `<>` or Markdown delimiters (`**`, `~~`,
  `` ` ``, ```` ``` ````). Try it on: `( outer [ inner { core } ] )`.
- **`Alt+D`**: Open the **Document & Selection Statistics** modal
  (lines, words, characters, and estimated reading time).
- **`Ctrl+C`**: Show current cursor position, percentage, and counts on
  the status bar.

---

## 8. Hypertext Links, Footnotes & Multi-File Books

`mde` turns plain Markdown folders into navigable hypertext books:

- **Insert Link (`F6` / `Alt+H`)**: Opens the file picker, computes a
  portable relative path, derives the label from your selection or the
  target file's H1 heading, and inserts `[Label](relative/path.md)`.
- **Follow Link or Footnote (`F7` / `Alt+O`)**:
  - On a local file link like [Demo Document](examples/demo.md) or
    [Showcase Book](examples/book/main.md): opens the target file
    (prompting to save if modified).
  - On an internal anchor like [Keybindings](#11-complete-keybindings-reference):
    jumps straight to that heading.
  - On a footnote reference[^nav] or definition: jumps bidirectionally
    between the reference and its definition!
- **Navigate Back (`F8` / `Alt+-`)**: Pops the navigation history stack
  and restores your previous file and exact cursor position.
- External autolinks like https://commonmark.org are highlighted with
  a `↗` indicator in preview.

---

## 9. Metadata & Multi-Format Exporting

### Document & Book Metadata (`Alt+I`)

Press **`Alt+I`** (or **`M`** inside the Export Menu) to edit 10 book
metadata fields (`Title`, `Author`, `Language`, `Date`, `Publisher`,
`Identifier`, `Rights`, `Description`, `Cover Picture`, and
`Custom CSS`). Use `^O` / `F6` on Cover or CSS to browse files. Saving
synchronizes directly to the YAML front matter at the top of the file.

### Interactive Export Menu (`F5` / `Alt+X`)

Press **`F5`** or **`Alt+X`** to export your document using native C11
converters (zero external dependencies) or optional `pandoc`:

| Key | Format | Highlights |
| :---: | :--- | :--- |
| `1` | **HTML5** (`.html`) | Clean standalone page; YAML title page; custom `--css` / `export_css`; bundles linked `.md` files |
| `2` | **XML** (`.xml`) | Structured DocBook 5 XML with linked sections |
| `3` | **EPUB** (`.epub`) | Native OCF EPUB 2/3 via `libzip`, TOC, `landmarks`, images, `cover.xhtml`, YAML `titlepage.xhtml`; LaTeX math rendered to PNG |
| `4` | **LaTeX** (`.tex`) | Unified LaTeX document combining linked chapters |
| `5` | **Man** (`.1`–`.9`) | UNIX/Linux `man(7)` roff with `tbl` tables (`man -l out.1`) |
| `6` | **PDF** (`.pdf`) | Direct PDF export via optional `pandoc` (`xelatex`, `pdflatex`, `weasyprint`) |

Inside the Export Menu: press **`L`** to toggle recursive linked-file
bundling, **`E`** to switch between Built-in and Pandoc engines,
**`M`** to edit metadata, and **`Tab`** to customize the output path.

### Standalone `md2epub` CLI

LaTeX math in the Markdown source (`$E=mc^2$`, `$$...$$`, `\(...\)`,
`\[...\]`) is rendered to PNG pictures and embedded in the EPUB so
e-readers show the formula rather than the raw codes. This uses the
system `latex` and `dvipng` tools. Currency amounts such as `$5` are
left as ordinary text. If `latex` or `dvipng` is not installed, export
prints a warning and keeps the original math source.

You can also compile EPUB books directly from scripts or the shell:[^epub]

```bash
md2epub MANUAL.md -o mde-manual.epub
md2epub -2 --cover cover.jpg examples/book/main.md -o book.epub
```

---

## 10. Settings, Backups & Crash Recovery

Press **`Alt+.`** to open the **Settings & Preferences** modal:

- **Wrap Mode**: `Soft` (default), `Hard`, or `Off`
- **Wrap Column**: `0` (off) or `20`–`255` (default `68`)
- **Tab / Indent Size**: `1`–`8` spaces (default `2`)
- **Tilde Backup (`~`)**: Enable or disable single-session `filename~`
  backups on first save
- **Shortcut Hint Rows**: `Full` (5 rows), `Compact` (2 rows), or `Hidden`
- **Color Theme**: 7 built-in themes (`Default`, `Solarized Dark`,
  `Solarized Light`, `Nord`, `Dracula`, `Gruvbox Dark`, `High Contrast`),
  plus optional custom overrides under `~/.config/mde/themes/<name>.conf`
- **Search Defaults**: Case-Sensitive and POSIX ERE Regex toggles

Press **`Enter`** or **`Ctrl+S`** to apply and save your settings to
`~/.config/mde/config` (respecting `$XDG_CONFIG_HOME`, falling back to
`~/.mde/config`):

```ini
# ~/.config/mde/config
wrap_mode=soft
wrap_col=68
tab_size=2
make_backup=true
view_mode=0
hint_bar_mode=full
theme=default
export_css=
```
show_keybindings=true
```

### Automatic Crash Recovery

While you have unsaved edits in a named file, `mde` writes a throttled
autosave copy (`#filename#`) every 15 seconds and deletes it on clean
save or clean exit. If a crash or disconnect leaves a newer `#filename#`
on disk, reopening the file prompts you to **(y) Recover**, **(d)
Discard**, or **(n) Ignore** it.

### Background File Reloading

`mde` monitors the currently open file for external modifications in the
background (for example, edits made by another tool or script):

- **Unmodified buffer**: `mde` performs a **silent reload** automatically
  while keeping your active view mode and trying to preserve your exact
  cursor and viewport position (following your line if lines were
  inserted or removed above it, and clamping cleanly on UTF-8 boundaries
  if the line or file shrank).
- **Modified (dirty) buffer**: `mde` prompts you on the status bar to
  either **Reload from disk** (`r` / `y`, discarding buffer edits) or
  **Keep buffer** (`k` / `n` / `Esc`). Choosing to keep the buffer
  suppresses repeat prompts until the file changes again on disk. Pressing
  `Ctrl+S` also checks for unseen external changes before overwriting.

---

## 11. Complete Keybindings Reference

### Files, Session & Modals

| Shortcut | Action |
| :--- | :--- |
| `Ctrl+G` / `F1` | Open 3-tab Help overlay (Cheat Sheet, Markdown, User Guide) |
| `Ctrl+S` | Save current file (prompts Save As if untitled) |
| `Ctrl+O` | Open file browser (checks for autosave recovery) |
| `Ctrl+W` | Write Out (Save As file browser with overwrite check) |
| `Ctrl+X` | Exit editor (prompts to save unsaved changes) |
| `F5` / `Alt+X` | Open Export Menu (HTML, XML, EPUB, LaTeX, Man, PDF) |
| `Alt+I` | Open Document & EPUB Metadata editor |
| `Alt+.` | Open Settings & Preferences modal |
| `Alt+D` | Open Document & Selection Statistics modal |
| `F9` / `Alt+T` | Open Document Outline (H1–H6 heading navigator) |

### View, Wrapping & Display

| Shortcut | Action |
| :--- | :--- |
| `F2` / `Alt+P` | Cycle View Mode (`Split` → `In-Place` → `Preview`) |
| `F4` / `Alt+L` | Cycle Wrap Mode (`Hard (68)` → `Off` → `Soft`) |
| `F10` / `F12` / `Alt+K` | Toggle bottom shortcut hint rows |
| `Ctrl+L` | Refresh / redraw screen |
| `Ins` | Toggle Insert (`█`) / Overwrite (`_`) mode |

### Editing, Formatting & Selection

| Shortcut | Action |
| :--- | :--- |
| `Alt+U` / `Alt+E` | Undo / Redo (atomic groups) |
| `M-q` / `Alt+Q` / `Alt+J` | Smart reflow (or soft unflow if no wrap col active) |
| `Alt+A` / `Ctrl+6` / `Ctrl+Space` | Toggle selection mark anchor (`Esc` clears) |
| `Ctrl+K` / `Alt+6` / `Ctrl+U` | Cut / Copy / Paste (selection or line, OSC 52 sync) |
| `Ctrl+T` | Toggle task checkbox (`- [ ]` ↔ `- [x]`) |
| `Alt+B` | Bold markers (`**`) or wrap selection |
| `Alt+*` / `Alt+_` | Italic markers (`*`) or wrap selection |
| `Alt+C` / ``Alt+` `` | Inline code markers (`` ` ``) or wrap selection |
| `Alt+S` / `Alt+~` | Strikethrough markers (`~~`) or wrap selection |
| `Alt+#` / `Alt+0` / `Alt+1`–`5` | Cycle heading (`H1`–`H6`) or toggle `H1`–`H5` |
| `Alt+N` | Insert or refresh numbered TOC (`[TOC]` / `<!-- toc -->`) |
| `Enter` | Smart list, task, and indent continuation |
| `Tab` / `Alt+}` | Indent line/selection; next cell inside pipe tables |
| `Shift+Tab` / `Alt+{` | Unindent line/selection; prev cell inside pipe tables |
| `Ctrl+H` / `Bksp`, `Ctrl+D` / `Del` | Delete char before / under cursor |

### Search, Navigation & Hypertext

| Shortcut | Action |
| :--- | :--- |
| `Ctrl+F` / `Ctrl+Q` | Find forward / Search backward (`Alt+C`: Case, `Alt+X`: Regex) |
| `Ctrl+R` / `Alt+R` / `Ctrl+\` | Interactive Search & Replace (`Y` / `N` / `A`) |
| `Alt+W` / `F3` / `Shift+F3` | Repeat search (forward / last direction / backward) |
| `Alt+G` / `Alt+:` / `Ctrl+/` | Go to `line[, col]` |
| `Alt+M` / `F11` / `Ctrl+]` / `Alt+]` | Jump matching brackets or Markdown delimiters |
| `Ctrl+C` | Report cursor line, column, percentage, words, chars |
| `F6` / `Alt+H` | Insert relative file hyperlink `[Label](file.md)` |
| `F7` / `Alt+O` | Follow file link, `#anchor`, or footnote ref/def |
| `F8` / `Alt+-` | Navigate back in link & footnote history |
| `Ctrl+A` / `Home`, `Ctrl+E` / `End` | Start / end of current line |
| `Ctrl+←` / `Ctrl+→` | Jump backward / forward by word |
| `Ctrl+Y` / `PgUp`, `Ctrl+V` / `PgDn` | Previous / next page |
| `Ctrl+Home` / `Alt+\`, `Ctrl+End` / `Alt+/` | Start / end of document |
| `Ctrl+B` / `P` / `N` | Move Left / Up / Down (or Arrow keys) |

---

## 12. Interactive Practice Checklist

Check off each task with **`Ctrl+T`** as you try it inside `mde`:

- [ ] Press `F2` to cycle Split, In-Place, and Preview views
- [ ] Press `F9` to open the Document Outline and jump to Section 5
- [ ] Press `Alt+N` on a blank line to generate a numbered TOC (and `Alt+U` to undo)
- [ ] Reflow the practice paragraph and bullet list in Section 5 with `M-q`
- [ ] Step through the practice table in Section 6 with `Tab` and align it with `M-q`
- [ ] Search with `Ctrl+F`, toggle Regex via `Alt+X`, and find `item-[0-9]+`
- [ ] Press `F7` on a footnote reference below, then `F8` to jump back
- [ ] Open Settings with `Alt+.` and inspect your wrap column and tab size
- [ ] Press `Alt+I` to view this manual's YAML metadata
- [ ] Press `F5` to export `MANUAL.md` to HTML, EPUB, or a UNIX man page

---

[^live]: Pressing `F7` on this footnote definition jumps right back to the reference in the opening paragraph!
[^nav]: Bidirectional footnote navigation pushes your previous position onto the same history stack as file links, so `F8` (`Alt+-`) always brings you back.
[^epub]: Try running `md2epub MANUAL.md -o /tmp/mde-manual.epub` — this manual's YAML front matter, H1/H2 chapters, tables, code blocks, and footnotes export directly into a valid EPUB 3 e-book.
