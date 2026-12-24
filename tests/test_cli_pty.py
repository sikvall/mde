#!/usr/bin/env python3
"""Non-interactive CLI, EPUB, and PTY smoke test suite for mde / md2epub."""

import os
import re
import pty
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import termios
import fcntl
import time
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MDE = os.path.join(ROOT, "bin", "mde")
MD2EPUB = os.path.join(ROOT, "bin", "md2epub")

passed = 0
failed = 0


def check(cond, msg):
    global passed, failed
    if cond:
        print(f"  [PASS] {msg}")
        passed += 1
    else:
        print(f"  [FAIL] {msg}")
        failed += 1


def read_version_h():
    vpath = os.path.join(ROOT, "src", "version.h")
    with open(vpath, "r", encoding="utf-8") as f:
        m = re.search(r'#define\s+MDE_VERSION_STRING\s+"([^"]+)"', f.read())
    if not m:
        raise RuntimeError(f"Could not parse MDE_VERSION_STRING from {vpath}")
    return m.group(1)


def test_cli():
    print("--- Testing CLI & Standalone md2epub Integration ---")
    expected_ver = read_version_h()
    r = subprocess.run([MDE, "--version"], capture_output=True, text=True, timeout=5)
    check(r.returncode == 0 and expected_ver in r.stdout,
          f"mde --version exits 0 and prints {expected_ver}")

    r = subprocess.run([MDE, "--no-such-flag"], capture_output=True, text=True, timeout=5)
    check(r.returncode != 0, "mde rejects unknown --no-such-flag with non-zero exit")

    r = subprocess.run([MD2EPUB, "--version"], capture_output=True, text=True, timeout=5)
    check(r.returncode == 0 and expected_ver in r.stdout,
          f"md2epub --version exits 0 and prints {expected_ver}")

    tmpdir = tempfile.mkdtemp(prefix="mde_cli_test_")
    try:
        out_epub = os.path.join(tmpdir, "book.epub")
        book_md = os.path.join(ROOT, "examples", "book", "main.md")
        r = subprocess.run([MD2EPUB, "-q", book_md, "-o", out_epub],
                           capture_output=True, text=True, timeout=10)
        check(r.returncode == 0 and os.path.isfile(out_epub), "md2epub builds examples/book/main.md")
        if os.path.isfile(out_epub):
            with zipfile.ZipFile(out_epub, "r") as zf:
                ch1 = zf.read("EPUB/ch001.xhtml").decode("utf-8", errors="replace")
                check('href="ch002.xhtml"' in ch1 and 'href="ch003.xhtml"' in ch1 and 'href="ch004.xhtml"' in ch1,
                      "Book EPUB ch001.xhtml links forward to ch002/ch003/ch004.xhtml")
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


def set_pty_size(fd, rows, cols):
    winsize = struct.pack("HHHH", rows, cols, 0, 0)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, winsize)


def drain_pty(fd, duration=0.15):
    end = time.time() + duration
    out = b""
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.03)
        if r:
            try:
                chunk = os.read(fd, 4096)
                if not chunk:
                    break
                out += chunk
            except OSError:
                break
    return out


def test_pty_smoke():
    print("--- Testing PTY TUI Smoke (Resize, Dialogs, Clean Exit) ---")
    tmpdir = tempfile.mkdtemp(prefix="mde_pty_test_")
    try:
        sample = os.path.join(tmpdir, "note.md")
        with open(sample, "w", encoding="utf-8") as f:
            f.write("# Hello\n\nSome text here.\n")

        env = os.environ.copy()
        env["TERM"] = "xterm-256color"
        env["XDG_CONFIG_HOME"] = tmpdir

        master, slave = pty.openpty()
        set_pty_size(slave, 15, 80)

        proc = subprocess.Popen(
            [MDE, sample],
            stdin=slave,
            stdout=slave,
            stderr=slave,
            env=env,
            close_fds=True,
        )
        os.close(slave)

        try:
            out = drain_pty(master, 0.25)
            check(len(out) > 0, "mde starts and renders TUI frame in 15x80 PTY")

            # Open Stats dialog (Alt+D), resize PTY to 13x70, close with Esc
            os.write(master, b"\x1bd")
            drain_pty(master, 0.15)
            set_pty_size(master, 13, 70)
            drain_pty(master, 0.1)
            os.write(master, b"\x1b")
            drain_pty(master, 0.15)

            # Open Export dialog (Alt+E) at small height 13, close with Esc
            os.write(master, b"\x1be")
            drain_pty(master, 0.15)
            os.write(master, b"\x1b")
            drain_pty(master, 0.15)

            # Quit cleanly with Ctrl+X
            os.write(master, b"\x18")
            try:
                rc = proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                rc = -1
            check(rc == 0, f"mde exited cleanly via Ctrl+X after dialogs & resize (rc={rc})")
        finally:
            os.close(master)
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


def test_pty_background_reload():
    print("--- Testing PTY Background Silent Reload & Dirty Prompt ---")
    tmpdir = tempfile.mkdtemp(prefix="mde_pty_reload_")
    try:
        sample = os.path.join(tmpdir, "watch.md")
        with open(sample, "w", encoding="utf-8") as f:
            f.write("# Heading\n\nOriginal line one\nOriginal line two\n")

        env = os.environ.copy()
        env["TERM"] = "xterm-256color"
        env["XDG_CONFIG_HOME"] = tmpdir

        master, slave = pty.openpty()
        set_pty_size(slave, 24, 140)

        proc = subprocess.Popen(
            [MDE, sample],
            stdin=slave,
            stdout=slave,
            stderr=slave,
            env=env,
            close_fds=True,
        )
        os.close(slave)

        try:
            drain_pty(master, 0.3)

            # Switch from Preview mode to Split edit mode with Alt+P
            os.write(master, b"\x1bp")
            drain_pty(master, 0.2)

            # 1. Clean buffer: modify file in background -> silent reload
            with open(sample, "w", encoding="utf-8") as f:
                f.write("# Heading\n\nSILENT_RELOAD_TOKEN\nOriginal line two\n")
            out = drain_pty(master, 0.6)
            check(b"SILENT_RELOAD_TOKEN" in out,
                  "Clean buffer silently reloads background file changes")

            # 2. Make buffer dirty by typing a character
            os.write(master, b"Z")
            drain_pty(master, 0.2)

            # Modify file in background while buffer is dirty -> expect prompt
            with open(sample, "w", encoding="utf-8") as f:
                f.write("# Heading\n\nDISK_CHANGE_ONE\n")
            out = drain_pty(master, 0.6)
            check(b"changed on disk" in out,
                  "Dirty buffer prompts user when file changes in background")

            # Keep buffer ('k')
            os.write(master, b"k")
            out = drain_pty(master, 0.3)
            check(b"Kept" in out and b"DISK_CHANGE_ONE" not in out,
                  "Choosing Keep ('k') keeps modified buffer and does not load disk change")

            # Modify file again -> prompt appears again
            with open(sample, "w", encoding="utf-8") as f:
                f.write("# Heading\n\nDISK_CHANGE_TWO\n")
            out = drain_pty(master, 0.6)
            check(b"changed on disk" in out,
                  "Subsequent background change prompts again on dirty buffer")

            # Reload from disk ('r') -> reloads and clears dirty flag
            os.write(master, b"r")
            out = drain_pty(master, 0.4)
            check(b"DISK_CHANGE_TWO" in out,
                  "Choosing Reload ('r') reloads latest file content from disk")

            # Clean exit via Ctrl+X (no unsaved-changes prompt because reload cleared dirty)
            os.write(master, b"\x18")
            try:
                rc = proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                rc = -1
            check(rc == 0, f"mde exited cleanly via Ctrl+X after dirty reload (rc={rc})")
        finally:
            os.close(master)
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


def main():
    test_cli()
    test_pty_smoke()
    test_pty_background_reload()
    print(f"CLI/PTY Smoke Results: {passed} / {passed + failed} passed")
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
