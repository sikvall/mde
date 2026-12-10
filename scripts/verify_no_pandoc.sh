#!/usr/bin/env bash
set -euo pipefail

echo "=========================================================="
echo " verifying all mde exports work without pandoc "
echo "=========================================================="

# Ensure Makefile is configured and binaries are built
if [ ! -f Makefile ]; then
    ./configure >/dev/null
fi
make -s check >/dev/null

# Create an isolated temporary workspace and bin directory without pandoc
WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/mde_verify_no_pandoc.XXXXXX")"
trap 'rm -rf "$WORK_DIR"' EXIT
ISOLATED_DIR="$WORK_DIR/bin"
mkdir -p "$ISOLATED_DIR"

# Link standard utilities but strictly exclude pandoc
for cmd in cc gcc ld as ar make sh bash rm cat mkdir sed grep unzip diff head ls wc awk python3; do
    cmd_path=$(type -P "$cmd" || true)
    if [ -n "$cmd_path" ]; then
        ln -sf "$cmd_path" "$ISOLATED_DIR/"
    fi
done

# Run strictly in the isolated environment
export PATH="$ISOLATED_DIR"

if type -P pandoc >/dev/null 2>&1; then
    echo "ERROR: pandoc is unexpectedly present on PATH!" >&2
    exit 1
fi
echo "[OK] Confirmed: pandoc is NOT on PATH."

echo ""
echo "--- 1. Running Comprehensive Unit Test Suite (C11) ---"
./bin/test_runner

echo ""
echo "--- 2. Testing Standalone md2epub CLI without pandoc ---"
OUT_EPUB="$WORK_DIR/demo_no_pandoc.epub"
./bin/md2epub examples/demo.md "$OUT_EPUB"
if [ ! -f "$OUT_EPUB" ]; then
    echo "ERROR: $OUT_EPUB was not generated!" >&2
    exit 1
fi
echo "[OK] $OUT_EPUB generated successfully ($(wc -c < "$OUT_EPUB") bytes)."

echo ""
echo "--- 3. Verifying EPUB OCF Archive Integrity (unzip -t) ---"
unzip -t "$OUT_EPUB"

echo ""
echo "--- 4. Checking First Zip Entry is Uncompressed mimetype ---"
python3 - "$OUT_EPUB" <<'PYEOF'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "r") as zf:
    infos = zf.infolist()
    if not infos:
        sys.exit("ERROR: EPUB archive is empty")
    first = infos[0]
    print(f"First entry: {first.filename} ({first.file_size} bytes, compress_type={first.compress_type})")
    if first.filename != "mimetype" or first.compress_type != zipfile.ZIP_STORED or first.file_size != 20:
        sys.exit("ERROR: First entry is not 20-byte Stored mimetype!")
PYEOF
echo "[OK] OCF mimetype compliance confirmed (20 bytes, Stored at offset 0)."

echo ""
echo "=========================================================="
echo " ALL EXPORTS VERIFIED: 100% OPERATIONAL WITHOUT PANDOC "
echo "=========================================================="
