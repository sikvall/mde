#!/usr/bin/env bash
set -euo pipefail

# build_packages.sh - Build native Linux packages and portable archives for mde.

SRCDIR="${SRCDIR:-.}"
BUILDDIR="${BUILDDIR:-.}"
BIN_DIR="${BIN_DIR:-$BUILDDIR/bin}"
STRIP_BIN="${MDE_STRIP:-strip}"
GZIP_BIN="${MDE_GZIP:-gzip}"

TARGET="all"
SOURCE_ONLY=false

usage() {
    cat <<'EOF'
Usage: build_packages.sh [OPTIONS]

Build distribution packages and portable archives for mde.

Options:
  -t, --target TARGET   Target to build: deb, deb-src, rpm, arch, alpine, tarball, release, all
                        (default: all)
      --source-only     For deb-src, pass -S to dpkg-buildpackage
  -h, --help            Show this help message and exit
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        -t|--target)
            [ "$#" -ge 2 ] || { echo "Error: --target requires an argument" >&2; exit 1; }
            TARGET="$2"
            shift 2
            ;;
        --target=*)
            TARGET="${1#*=}"
            shift
            ;;
        --source-only)
            SOURCE_ONLY=true
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Error: Unknown option '$1'" >&2
            usage >&2
            exit 1
            ;;
    esac
done

abs_path() {
    local p="$1"
    if [ -d "$p" ]; then
        (cd "$p" && pwd)
    else
        local dir base
        dir=$(dirname "$p")
        base=$(basename "$p")
        printf '%s/%s\n' "$(cd "$dir" && pwd)" "$base"
    fi
}

SRCDIR_ABS=$(abs_path "$SRCDIR")
BUILDDIR_ABS=$(abs_path "$BUILDDIR")
mkdir -p "$BIN_DIR"
BIN_DIR_ABS=$(abs_path "$BIN_DIR")

VERSION="${VERSION:-$(awk -F'"' '/#define[[:space:]]+MDE_VERSION_STRING/{print $2; exit}' "$SRCDIR_ABS/src/version.h")}"
if [ -z "$VERSION" ]; then
    echo "Error: could not parse MDE_VERSION_STRING from $SRCDIR_ABS/src/version.h" >&2
    exit 1
fi

if [ -f "$SRCDIR_ABS/LICENSE" ]; then
    LICENSE_SRC="$SRCDIR_ABS/LICENSE"
    LICENSE_BASE="LICENSE"
else
    LICENSE_SRC="$SRCDIR_ABS/LICENSE.md"
    LICENSE_BASE="LICENSE.md"
fi

resolve_deb_arch() {
    local arch_raw
    arch_raw=$(dpkg --print-architecture 2>/dev/null || uname -m)
    case "$arch_raw" in
        x86_64)  printf 'amd64\n' ;;
        aarch64) printf 'arm64\n' ;;
        armv7l)  printf 'armhf\n' ;;
        *)       printf '%s\n' "$arch_raw" ;;
    esac
}

resolve_deb_depends() {
    local mde_bin="$1"
    local md2epub_bin="$2"
    local work_dir
    work_dir=$(mktemp -d "${TMPDIR:-/tmp}/mde_shlib.XXXXXX")

    if command -v dpkg-shlibdeps >/dev/null 2>&1; then
        mkdir -p "$work_dir/debian"
        cp "$SRCDIR_ABS/packaging/debian/control" "$work_dir/debian/control"
        local shlib_out
        if shlib_out=$(cd "$work_dir" && LC_ALL=C dpkg-shlibdeps -O "$mde_bin" "$md2epub_bin" 2>/dev/null); then
            local deps
            deps=$(printf '%s\n' "$shlib_out" | sed -n 's/^shlibs:Depends=//p' | head -n 1)
            if [ -n "$deps" ]; then
                rm -rf "$work_dir"
                printf '%s\n' "$deps"
                return 0
            fi
        fi
    fi

    rm -rf "$work_dir"
    # Fallback when dpkg-shlibdeps is unavailable: match host packages if possible
    if command -v ldd >/dev/null 2>&1 && command -v dpkg >/dev/null 2>&1; then
        local pkg_list="" soname pkg
        for bin in "$mde_bin" "$md2epub_bin"; do
            while read -r soname; do
                [ -n "$soname" ] || continue
                pkg=$(dpkg -S "*${soname}" 2>/dev/null | awk -F: '{print $1; exit}' || true)
                if [ -n "$pkg" ]; then
                    case ",$pkg_list," in
                        *",$pkg,"*) ;;
                        *) pkg_list="${pkg_list:+$pkg_list, }$pkg" ;;
                    esac
                fi
            done < <(ldd "$bin" 2>/dev/null | awk '/=>/ {print $1}' | xargs -r -n1 basename)
        done
        if [ -n "$pkg_list" ]; then
            printf '%s\n' "$pkg_list"
            return 0
        fi
    fi

    printf 'libc6, libncursesw6 (>= 6) | libncursesw5, libzip5 | libzip4t64 | libzip4\n'
}

strip_if_available() {
    local bin_path="$1"
    if [ -n "$STRIP_BIN" ] && [ "$STRIP_BIN" != "true" ] && command -v "$STRIP_BIN" >/dev/null 2>&1; then
        "$STRIP_BIN" "$bin_path"
    fi
}

ensure_binaries_built() {
    if [ ! -x "$BIN_DIR_ABS/mde" ] || [ ! -x "$BIN_DIR_ABS/md2epub" ]; then
        make -C "$BUILDDIR_ABS" all
    fi
}

ensure_dist_tarball() {
    if [ ! -f "$BUILDDIR_ABS/mde-${VERSION}.tar.gz" ]; then
        make -C "$BUILDDIR_ABS" dist
    fi
}

write_sha256() {
    local file_path="$1"
    if command -v sha256sum >/dev/null 2>&1; then
        (cd "$(dirname "$file_path")" && sha256sum "$(basename "$file_path")" > "$(basename "$file_path").sha256")
    fi
}

build_deb() {
    if ! command -v dpkg-deb >/dev/null 2>&1; then
        echo "Error: dpkg-deb not found (install dpkg)" >&2
        return 1
    fi

    ensure_binaries_built

    local deb_arch deb_pkg_name staging out_deb deps installed_kb
    deb_arch=$(resolve_deb_arch)
    deb_pkg_name="mde_${VERSION}_${deb_arch}"
    staging="$BIN_DIR_ABS/${deb_pkg_name}.staging"
    out_deb="$BIN_DIR_ABS/${deb_pkg_name}.deb"

    echo "==> Packaging Debian/Ubuntu binary package ${deb_pkg_name}.deb..."
    rm -rf "$staging" "$out_deb"
    mkdir -p "$staging/DEBIAN" \
             "$staging/usr/bin" \
             "$staging/usr/share/man/man1" \
             "$staging/usr/share/doc/mde"

    install -m 755 "$BIN_DIR_ABS/mde" "$staging/usr/bin/mde"
    install -m 755 "$BIN_DIR_ABS/md2epub" "$staging/usr/bin/md2epub"
    strip_if_available "$staging/usr/bin/mde"
    strip_if_available "$staging/usr/bin/md2epub"

    "$GZIP_BIN" -9 -n -c "$SRCDIR_ABS/man/mde.1" > "$staging/usr/share/man/man1/mde.1.gz"
    "$GZIP_BIN" -9 -n -c "$SRCDIR_ABS/man/md2epub.1" > "$staging/usr/share/man/man1/md2epub.1.gz"
    chmod 644 "$staging/usr/share/man/man1/mde.1.gz" "$staging/usr/share/man/man1/md2epub.1.gz"

    install -m 644 "$SRCDIR_ABS/README.md" "$staging/usr/share/doc/mde/README.md"
    install -m 644 "$SRCDIR_ABS/CHANGELOG.md" "$staging/usr/share/doc/mde/changelog.md"
    install -m 644 "$LICENSE_SRC" "$staging/usr/share/doc/mde/$LICENSE_BASE"
    cp "$SRCDIR_ABS/packaging/debian/copyright" "$staging/usr/share/doc/mde/copyright"
    chmod 644 "$staging/usr/share/doc/mde/copyright"

    deps=$(resolve_deb_depends "$staging/usr/bin/mde" "$staging/usr/bin/md2epub")
    installed_kb=$(du -sk "$staging/usr" | awk '{print $1}')

    cat > "$staging/DEBIAN/control" <<EOF
Package: mde
Version: ${VERSION}
Section: editors
Priority: optional
Architecture: ${deb_arch}
Installed-Size: ${installed_kb}
Maintainer: Täpp Anders Sikvall <anders@sikvall.se>
Homepage: https://github.com/sikvall/mde
Depends: ${deps}
Suggests: pandoc
Description: Full-screen text-mode Markdown editor with native EPUB exporter
 mde is a specialized terminal text editor written in pure C11 and ncursesw
 for editing and viewing Markdown (.md) documents with dual-pane live preview,
 in-place rich syntax styling, fullscreen rendered editing, column ruler,
 task checkboxes, UTF-8 support, hypertext file linking, and native EPUB 2/3
 e-book export alongside the standalone md2epub command-line tool.
EOF

    (cd "$staging" && find usr -type f | LC_ALL=C sort | xargs md5sum > DEBIAN/md5sums)

    find "$staging" -type d -exec chmod 755 {} +
    find "$staging" -type f -exec chmod 644 {} +
    chmod 755 "$staging/usr/bin/mde" "$staging/usr/bin/md2epub"

    dpkg-deb --build --root-owner-group "$staging" "$out_deb"
    rm -rf "$staging"
    write_sha256 "$out_deb"
    echo "[OK] Built $out_deb"
}

build_deb_src() {
    if ! command -v dpkg-buildpackage >/dev/null 2>&1; then
        echo "Error: dpkg-buildpackage not found (install dpkg-dev)" >&2
        return 1
    fi
    if ! command -v dh >/dev/null 2>&1; then
        echo "Error: debhelper ('dh') not found (install debhelper to build full Debian/Ubuntu source/binary packages)" >&2
        return 1
    fi

    ensure_dist_tarball

    local work_dir="$BIN_DIR_ABS/deb-build"
    local src_unpack="$work_dir/mde-${VERSION}"
    echo "==> Building Debian/Ubuntu package via dpkg-buildpackage..."
    rm -rf "$work_dir"
    mkdir -p "$work_dir"
    cp "$BUILDDIR_ABS/mde-${VERSION}.tar.gz" "$work_dir/mde_${VERSION}.orig.tar.gz"
    tar -xzf "$work_dir/mde_${VERSION}.orig.tar.gz" -C "$work_dir"
    cp -Rp "$SRCDIR_ABS/packaging/debian" "$src_unpack/debian"
    chmod 755 "$src_unpack/debian/rules"

    local dpkg_flags=(-us -uc)
    if [ "$SOURCE_ONLY" = true ]; then
        dpkg_flags=(-S -us -uc)
    fi

    (cd "$src_unpack" && dpkg-buildpackage "${dpkg_flags[@]}")
    cp -f "$work_dir"/mde_*.deb "$work_dir"/mde_*.dsc "$work_dir"/mde_*.changes "$BIN_DIR_ABS/" 2>/dev/null || true
    echo "[OK] Debian/Ubuntu package artifacts placed in $BIN_DIR_ABS (build tree: $work_dir)"
}

build_rpm() {
    if ! command -v rpmbuild >/dev/null 2>&1; then
        echo "Error: rpmbuild not found (install rpm-build on RHEL/Fedora/openSUSE, or see packaging/README.md for container builds)" >&2
        return 1
    fi

    ensure_dist_tarball

    local rpm_top="$BIN_DIR_ABS/rpmbuild"
    echo "==> Building RPM packages using packaging/rpm/mde.spec..."
    rm -rf "$rpm_top"
    mkdir -p "$rpm_top"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS}
    cp "$BUILDDIR_ABS/mde-${VERSION}.tar.gz" "$rpm_top/SOURCES/"
    cp "$SRCDIR_ABS/packaging/rpm/mde.spec" "$rpm_top/SPECS/"

    rpmbuild --define "_topdir $rpm_top" -ba "$rpm_top/SPECS/mde.spec"
    find "$rpm_top/RPMS" "$rpm_top/SRPMS" -type f -name '*.rpm' -exec cp -f {} "$BIN_DIR_ABS/" \;
    echo "[OK] Built RPM packages in $BIN_DIR_ABS"
}

build_arch() {
    if ! command -v makepkg >/dev/null 2>&1; then
        echo "Error: makepkg not found (run on Arch Linux / Manjaro or see packaging/README.md for container builds)" >&2
        return 1
    fi
    if [ "${EUID:-$(id -u)}" -eq 0 ]; then
        echo "Error: Arch makepkg cannot run as root. Run 'make arch' as an unprivileged user." >&2
        return 1
    fi

    ensure_dist_tarball

    local arch_dir="$BIN_DIR_ABS/archbuild"
    echo "==> Building Arch Linux package using packaging/arch/PKGBUILD..."
    rm -rf "$arch_dir"
    mkdir -p "$arch_dir"
    cp "$SRCDIR_ABS/packaging/arch/PKGBUILD" "$arch_dir/PKGBUILD"
    cp "$BUILDDIR_ABS/mde-${VERSION}.tar.gz" "$arch_dir/mde-${VERSION}.tar.gz"

    (cd "$arch_dir" && makepkg -fc --noconfirm)
    cp -f "$arch_dir"/*.pkg.tar.* "$BIN_DIR_ABS/"
    echo "[OK] Built Arch package in $BIN_DIR_ABS"
}

build_alpine() {
    if ! command -v abuild >/dev/null 2>&1; then
        echo "Error: abuild not found (run on Alpine Linux with alpine-sdk or see packaging/README.md)" >&2
        return 1
    fi

    ensure_dist_tarball

    local alpine_dir="$BIN_DIR_ABS/alpinebuild"
    echo "==> Building Alpine Linux APK package using packaging/alpine/APKBUILD..."
    rm -rf "$alpine_dir"
    mkdir -p "$alpine_dir"
    cp "$SRCDIR_ABS/packaging/alpine/APKBUILD" "$alpine_dir/APKBUILD"
    cp "$BUILDDIR_ABS/mde-${VERSION}.tar.gz" "$alpine_dir/mde-${VERSION}.tar.gz"

    (cd "$alpine_dir" && abuild checksum && abuild -r)
    find "${REPODEST:-$HOME/packages}" -type f -name "mde-*${VERSION}*.apk" -exec cp -f {} "$BIN_DIR_ABS/" \; 2>/dev/null || true
    echo "[OK] Built Alpine package"
}

build_tarball() {
    ensure_binaries_built

    local machine archive_stem staging out_tar
    machine=$(uname -m)
    archive_stem="mde-${VERSION}-linux-${machine}"
    staging="$BIN_DIR_ABS/${archive_stem}.staging/$archive_stem"
    out_tar="$BIN_DIR_ABS/${archive_stem}.tar.gz"

    echo "==> Packaging portable Linux binary archive ${archive_stem}.tar.gz..."
    rm -rf "$BIN_DIR_ABS/${archive_stem}.staging" "$out_tar"
    mkdir -p "$staging/bin" "$staging/share/man/man1" "$staging/share/doc/mde"

    install -m 755 "$BIN_DIR_ABS/mde" "$staging/bin/mde"
    install -m 755 "$BIN_DIR_ABS/md2epub" "$staging/bin/md2epub"
    strip_if_available "$staging/bin/mde"
    strip_if_available "$staging/bin/md2epub"

    install -m 644 "$SRCDIR_ABS/man/mde.1" "$staging/share/man/man1/mde.1"
    install -m 644 "$SRCDIR_ABS/man/md2epub.1" "$staging/share/man/man1/md2epub.1"
	install -m 644 "$SRCDIR_ABS/README.md" "$staging/share/doc/mde/README.md"
	install -m 644 "$SRCDIR_ABS/MANUAL.md" "$staging/share/doc/mde/MANUAL.md"
	install -m 644 "$SRCDIR_ABS/CHANGELOG.md" "$staging/share/doc/mde/CHANGELOG.md"
    install -m 644 "$LICENSE_SRC" "$staging/share/doc/mde/$LICENSE_BASE"

    cat > "$staging/install.sh" <<'EOF'
#!/bin/sh
set -eu
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PREFIX="${PREFIX:-/usr/local}"
DESTDIR="${DESTDIR:-}"

for arg in "$@"; do
    case "$arg" in
        --prefix=*) PREFIX="${arg#*=}" ;;
        --destdir=*) DESTDIR="${arg#*=}" ;;
        -h|--help)
            echo "Usage: ./install.sh [--prefix=/usr/local] [--destdir=]"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 1
            ;;
    esac
done

mkdir -p "${DESTDIR}${PREFIX}/bin" "${DESTDIR}${PREFIX}/share/man/man1" "${DESTDIR}${PREFIX}/share/doc/mde"
install -m 755 "$SCRIPT_DIR/bin/mde" "${DESTDIR}${PREFIX}/bin/mde"
install -m 755 "$SCRIPT_DIR/bin/md2epub" "${DESTDIR}${PREFIX}/bin/md2epub"
install -m 644 "$SCRIPT_DIR/share/man/man1/mde.1" "${DESTDIR}${PREFIX}/share/man/man1/mde.1"
install -m 644 "$SCRIPT_DIR/share/man/man1/md2epub.1" "${DESTDIR}${PREFIX}/share/man/man1/md2epub.1"
install -m 644 "$SCRIPT_DIR/share/doc/mde/README.md" "${DESTDIR}${PREFIX}/share/doc/mde/README.md"
install -m 644 "$SCRIPT_DIR/share/doc/mde/MANUAL.md" "${DESTDIR}${PREFIX}/share/doc/mde/MANUAL.md"
install -m 644 "$SCRIPT_DIR/share/doc/mde/CHANGELOG.md" "${DESTDIR}${PREFIX}/share/doc/mde/CHANGELOG.md"
for lic in LICENSE LICENSE.md; do
    if [ -f "$SCRIPT_DIR/share/doc/mde/$lic" ]; then
        install -m 644 "$SCRIPT_DIR/share/doc/mde/$lic" "${DESTDIR}${PREFIX}/share/doc/mde/$lic"
    fi
done
echo "Installed mde and md2epub into ${DESTDIR}${PREFIX}"
EOF
    cat > "$staging/uninstall.sh" <<'EOF'
#!/bin/sh
set -eu
PREFIX="${PREFIX:-/usr/local}"
DESTDIR="${DESTDIR:-}"

for arg in "$@"; do
    case "$arg" in
        --prefix=*) PREFIX="${arg#*=}" ;;
        --destdir=*) DESTDIR="${arg#*=}" ;;
        -h|--help)
            echo "Usage: ./uninstall.sh [--prefix=/usr/local] [--destdir=]"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 1
            ;;
    esac
done

rm -f "${DESTDIR}${PREFIX}/bin/mde" "${DESTDIR}${PREFIX}/bin/md2epub" \
      "${DESTDIR}${PREFIX}/share/man/man1/mde.1" "${DESTDIR}${PREFIX}/share/man/man1/md2epub.1" \
      "${DESTDIR}${PREFIX}/share/doc/mde/README.md" "${DESTDIR}${PREFIX}/share/doc/mde/MANUAL.md" \
      "${DESTDIR}${PREFIX}/share/doc/mde/CHANGELOG.md" "${DESTDIR}${PREFIX}/share/doc/mde/LICENSE" "${DESTDIR}${PREFIX}/share/doc/mde/LICENSE.md"
rmdir "${DESTDIR}${PREFIX}/share/doc/mde" 2>/dev/null || true
echo "Uninstalled mde and md2epub from ${DESTDIR}${PREFIX}"
EOF
    chmod 755 "$staging/install.sh" "$staging/uninstall.sh"

    tar -C "$BIN_DIR_ABS/${archive_stem}.staging" -czf "$out_tar" "$archive_stem"
    rm -rf "$BIN_DIR_ABS/${archive_stem}.staging"
    write_sha256 "$out_tar"
    echo "[OK] Built $out_tar"
}

build_release_tgz() {
    ensure_binaries_built

    local archive_stem staging_root staging out_tgz
    archive_stem="mde-${VERSION}"
    staging_root="$BIN_DIR_ABS/${archive_stem}.release.staging"
    staging="$staging_root/$archive_stem"
    out_tgz="$BUILDDIR_ABS/${archive_stem}.tgz"

    echo "==> Building standalone release archive ${archive_stem}.tgz..."
    rm -rf "$staging_root" "$out_tgz" "${out_tgz}.sha256"
    mkdir -p "$staging/bin" "$staging/share/man/man1" "$staging/share/doc/mde"

    # Binaries
    install -m 755 "$BIN_DIR_ABS/mde" "$staging/bin/mde"
    install -m 755 "$BIN_DIR_ABS/md2epub" "$staging/bin/md2epub"
    strip_if_available "$staging/bin/mde"
    strip_if_available "$staging/bin/md2epub"

    # Man pages & documentation
    install -m 644 "$SRCDIR_ABS/man/mde.1" "$staging/share/man/man1/mde.1"
    install -m 644 "$SRCDIR_ABS/man/md2epub.1" "$staging/share/man/man1/md2epub.1"
    install -m 644 "$SRCDIR_ABS/README.md" "$staging/share/doc/mde/README.md"
    install -m 644 "$SRCDIR_ABS/MANUAL.md" "$staging/share/doc/mde/MANUAL.md"
    install -m 644 "$SRCDIR_ABS/CHANGELOG.md" "$staging/share/doc/mde/CHANGELOG.md"
    install -m 644 "$LICENSE_SRC" "$staging/share/doc/mde/$LICENSE_BASE"
    if [ -d "$SRCDIR_ABS/examples" ]; then
        cp -Rp "$SRCDIR_ABS/examples" "$staging/share/doc/mde/examples"
    fi

    # Cross-distro Linux install script
    cat > "$staging/install.sh" <<'EOF'
#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PREFIX="${PREFIX:-/usr/local}"
DESTDIR="${DESTDIR:-}"
VERIFY=1

usage() {
    cat <<USAGE
Usage: ./install.sh [OPTIONS]

Install mde, md2epub, man pages, and documentation into standard Linux FHS paths.

Options:
  --prefix=DIR    Installation prefix (default: /usr/local)
  --user          Install for current user into \$HOME/.local
  --destdir=DIR   Staging root directory (for packaging/testing)
  --no-verify     Skip SHA256SUMS integrity verification before installing
  -h, --help      Show this help message
USAGE
}

for arg in "$@"; do
    case "$arg" in
        --prefix=*) PREFIX="${arg#*=}" ;;
        --user)     PREFIX="${HOME}/.local" ;;
        --destdir=*) DESTDIR="${arg#*=}" ;;
        --no-verify) VERIFY=0 ;;
        -h|--help)  usage; exit 0 ;;
        *)
            echo "Error: Unknown option: $arg" >&2
            usage >&2
            exit 1
            ;;
    esac
done

# Detect Linux distribution for helpful dependency guidance
DISTRO_ID="linux"
DISTRO_LIKE=""
if [ -r /etc/os-release ]; then
    # shellcheck disable=SC1091
    . /etc/os-release
    DISTRO_ID="${ID:-linux}"
    DISTRO_LIKE="${ID_LIKE:-}"
fi

# Verify internal checksums before installing
if [ "$VERIFY" -eq 1 ] && [ -f "$SCRIPT_DIR/SHA256SUMS" ]; then
    if command -v sha256sum >/dev/null 2>&1; then
        echo "==> Verifying SHA256SUMS..."
        (cd "$SCRIPT_DIR" && sha256sum -c SHA256SUMS >/dev/null)
        echo "    Checksums OK."
    elif command -v shasum >/dev/null 2>&1; then
        echo "==> Verifying SHA256SUMS..."
        (cd "$SCRIPT_DIR" && shasum -a 256 -c SHA256SUMS >/dev/null)
        echo "    Checksums OK."
    fi
fi

# Check shared library runtime dependencies (ncursesw, libzip)
if command -v ldd >/dev/null 2>&1; then
    MISSING=$(ldd "$SCRIPT_DIR/bin/mde" 2>/dev/null | grep "not found" || true)
    if [ -n "$MISSING" ]; then
        echo "Warning: missing runtime shared libraries detected:" >&2
        echo "$MISSING" >&2
        case " $DISTRO_ID $DISTRO_LIKE " in
            *debian*|*ubuntu*|*mint*)
                echo "Install runtime deps with: sudo apt-get install libncursesw6 libzip4t64 (or libzip4)" >&2 ;;
            *fedora*|*rhel*|*centos*|*rocky*|*alma*)
                echo "Install runtime deps with: sudo dnf install ncurses-libs libzip" >&2 ;;
            *suse*)
                echo "Install runtime deps with: sudo zypper install libncurses6 libzip5" >&2 ;;
            *arch*|*manjaro*)
                echo "Install runtime deps with: sudo pacman -S ncurses libzip" >&2 ;;
            *alpine*)
                echo "Install runtime deps with: sudo apk add ncurses-libs libzip" >&2 ;;
            *void*)
                echo "Install runtime deps with: sudo xbps-install ncurses-libs libzip" >&2 ;;
            *gentoo*)
                echo "Install runtime deps with: sudo emerge sys-libs/ncurses dev-libs/libzip" >&2 ;;
        esac
    fi
fi

TARGET_ROOT="${DESTDIR}${PREFIX}"
BINDIR="${TARGET_ROOT}/bin"
MANDIR="${TARGET_ROOT}/share/man/man1"
DOCDIR="${TARGET_ROOT}/share/doc/mde"

if ! mkdir -p "$BINDIR" "$MANDIR" "$DOCDIR" 2>/dev/null; then
    echo "Error: cannot create directories under ${TARGET_ROOT}." >&2
    echo "Re-run with 'sudo ./install.sh' for system-wide install, or './install.sh --user' for \$HOME/.local." >&2
    exit 1
fi

install -m 755 "$SCRIPT_DIR/bin/mde" "$BINDIR/mde"
install -m 755 "$SCRIPT_DIR/bin/md2epub" "$BINDIR/md2epub"

if command -v gzip >/dev/null 2>&1; then
    gzip -c -9 "$SCRIPT_DIR/share/man/man1/mde.1" > "$MANDIR/mde.1.gz"
    gzip -c -9 "$SCRIPT_DIR/share/man/man1/md2epub.1" > "$MANDIR/md2epub.1.gz"
    chmod 644 "$MANDIR/mde.1.gz" "$MANDIR/md2epub.1.gz"
    rm -f "$MANDIR/mde.1" "$MANDIR/md2epub.1"
else
    install -m 644 "$SCRIPT_DIR/share/man/man1/mde.1" "$MANDIR/mde.1"
    install -m 644 "$SCRIPT_DIR/share/man/man1/md2epub.1" "$MANDIR/md2epub.1"
fi

install -m 644 "$SCRIPT_DIR/share/doc/mde/README.md" "$DOCDIR/README.md"
install -m 644 "$SCRIPT_DIR/share/doc/mde/MANUAL.md" "$DOCDIR/MANUAL.md"
install -m 644 "$SCRIPT_DIR/share/doc/mde/CHANGELOG.md" "$DOCDIR/CHANGELOG.md"
for lic in LICENSE LICENSE.md; do
    if [ -f "$SCRIPT_DIR/share/doc/mde/$lic" ]; then
        install -m 644 "$SCRIPT_DIR/share/doc/mde/$lic" "$DOCDIR/$lic"
    fi
done
if [ -d "$SCRIPT_DIR/share/doc/mde/examples" ]; then
    rm -rf "$DOCDIR/examples"
    cp -Rp "$SCRIPT_DIR/share/doc/mde/examples" "$DOCDIR/examples"
fi

# Refresh man database for live installs (not DESTDIR staging)
if [ -z "$DESTDIR" ]; then
    if command -v mandb >/dev/null 2>&1; then
        mandb -q 2>/dev/null || true
    elif command -v makewhatis >/dev/null 2>&1; then
        makewhatis "$MANDIR" 2>/dev/null || true
    fi
fi

echo "Installed mde and md2epub into ${TARGET_ROOT}:"
echo "  Binaries:  ${BINDIR}/mde, ${BINDIR}/md2epub"
echo "  Man pages: ${MANDIR}/mde.1*, ${MANDIR}/md2epub.1*"
echo "  Docs:      ${DOCDIR}/ (including MANUAL.md)"
EOF

    cat > "$staging/uninstall.sh" <<'EOF'
#!/bin/sh
set -eu

PREFIX="${PREFIX:-/usr/local}"
DESTDIR="${DESTDIR:-}"

for arg in "$@"; do
    case "$arg" in
        --prefix=*) PREFIX="${arg#*=}" ;;
        --user)     PREFIX="${HOME}/.local" ;;
        --destdir=*) DESTDIR="${arg#*=}" ;;
        -h|--help)
            echo "Usage: ./uninstall.sh [--prefix=/usr/local] [--user] [--destdir=]"
            exit 0
            ;;
        *)
            echo "Error: Unknown option: $arg" >&2
            exit 1
            ;;
    esac
done

TARGET_ROOT="${DESTDIR}${PREFIX}"
rm -f "${TARGET_ROOT}/bin/mde" "${TARGET_ROOT}/bin/md2epub" \
      "${TARGET_ROOT}/share/man/man1/mde.1" "${TARGET_ROOT}/share/man/man1/mde.1.gz" \
      "${TARGET_ROOT}/share/man/man1/md2epub.1" "${TARGET_ROOT}/share/man/man1/md2epub.1.gz" \
      "${TARGET_ROOT}/share/doc/mde/README.md" "${TARGET_ROOT}/share/doc/mde/MANUAL.md" \
      "${TARGET_ROOT}/share/doc/mde/CHANGELOG.md" "${TARGET_ROOT}/share/doc/mde/LICENSE" "${TARGET_ROOT}/share/doc/mde/LICENSE.md"
rm -rf "${TARGET_ROOT}/share/doc/mde/examples"
rmdir "${TARGET_ROOT}/share/doc/mde" 2>/dev/null || true

if [ -z "$DESTDIR" ] && command -v mandb >/dev/null 2>&1; then
    mandb -q 2>/dev/null || true
fi

echo "Uninstalled mde and md2epub from ${TARGET_ROOT}"
EOF

    chmod 755 "$staging/install.sh" "$staging/uninstall.sh"

    # Generate internal SHA256SUMS manifest covering all release payload files
    if command -v sha256sum >/dev/null 2>&1; then
        (cd "$staging" && find . -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
    elif command -v shasum >/dev/null 2>&1; then
        (cd "$staging" && find . -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort | xargs shasum -a 256 > SHA256SUMS)
    fi

    tar -C "$staging_root" -czf "$out_tgz" "$archive_stem"
    rm -rf "$staging_root"
    write_sha256 "$out_tgz"
    echo "[OK] Built release archive: $out_tgz"
    echo "[OK] Built checksum file:   ${out_tgz}.sha256"
}

run_optional_pkg() {
    local label="$1"
    shift
    if "$@"; then
        return 0
    else
        echo "[WARN] Optional target '${label}' failed; continuing release assembly" >&2
        return 0
    fi
}

build_all() {
    build_tarball

    if command -v dpkg-deb >/dev/null 2>&1; then
        run_optional_pkg "deb" build_deb
    else
        echo "[SKIP] .deb packaging: dpkg-deb not installed"
    fi

    if command -v dpkg-buildpackage >/dev/null 2>&1 && command -v dh >/dev/null 2>&1; then
        run_optional_pkg "deb-src" build_deb_src
    else
        echo "[SKIP] deb-src packaging: debhelper ('dh') or dpkg-buildpackage not installed"
    fi

    if command -v rpmbuild >/dev/null 2>&1; then
        run_optional_pkg "rpm" build_rpm
    else
        echo "[SKIP] .rpm packaging: rpmbuild not installed (use packaging/rpm/mde.spec on RHEL/Fedora/openSUSE)"
    fi

    if command -v makepkg >/dev/null 2>&1 && [ "${EUID:-$(id -u)}" -ne 0 ]; then
        run_optional_pkg "arch" build_arch
    else
        echo "[SKIP] Arch packaging: makepkg not available (use packaging/arch/PKGBUILD on Arch/Manjaro)"
    fi

    if command -v abuild >/dev/null 2>&1; then
        run_optional_pkg "alpine" build_alpine
    else
        echo "[SKIP] Alpine packaging: abuild not installed (use packaging/alpine/APKBUILD on Alpine)"
    fi
}

build_release() {
    ensure_binaries_built
    ensure_dist_tarball

    echo "==> Assembling GitHub release directory mde-${VERSION}/..."
    build_release_tgz
    build_all

    local release_dir="$BUILDDIR_ABS/mde-${VERSION}"
    rm -rf "$release_dir"
    mkdir -p "$release_dir/docs/man"

    # Copy source and standalone tarballs
    if [ -f "$BUILDDIR_ABS/mde-${VERSION}.tar.gz" ]; then
        cp -p "$BUILDDIR_ABS/mde-${VERSION}.tar.gz" "$release_dir/"
    fi
    if [ -f "$BUILDDIR_ABS/mde-${VERSION}.tgz" ]; then
        cp -p "$BUILDDIR_ABS/mde-${VERSION}.tgz" "$release_dir/"
    fi

    # Copy all built distribution packages and portable tarballs from bin/
    local pattern f
    for pattern in \
        "$BIN_DIR_ABS/mde-${VERSION}-linux-"*.tar.gz \
        "$BIN_DIR_ABS/mde_${VERSION}_"*.deb \
        "$BIN_DIR_ABS/mde_${VERSION}"*.dsc \
        "$BIN_DIR_ABS/mde_${VERSION}"*.changes \
        "$BIN_DIR_ABS/mde_${VERSION}"*.orig.tar.* \
        "$BIN_DIR_ABS/mde_${VERSION}"*.debian.tar.* \
        "$BIN_DIR_ABS/mde-${VERSION}"*.rpm \
        "$BIN_DIR_ABS/mde-${VERSION}"*.pkg.tar.* \
        "$BIN_DIR_ABS/mde-"*"${VERSION}"*.apk; do
        for f in $pattern; do
            if [ -f "$f" ]; then
                cp -p "$f" "$release_dir/"
            fi
        done
    done

    # Extract version-specific release notes from CHANGELOG.md for GitHub Releases
    if [ -f "$SRCDIR_ABS/CHANGELOG.md" ]; then
        awk -v ver="$VERSION" '
            $0 ~ "^##[[:space:]]+" ver "([^0-9]|$)" { in_sec = 1 }
            in_sec && NR > 1 && $0 ~ "^##[[:space:]]+" && !($0 ~ "^##[[:space:]]+" ver "([^0-9]|$)") { exit }
            in_sec { print }
        ' "$SRCDIR_ABS/CHANGELOG.md" > "$release_dir/RELEASE_NOTES.md"
        if [ ! -s "$release_dir/RELEASE_NOTES.md" ]; then
            install -m 644 "$SRCDIR_ABS/CHANGELOG.md" "$release_dir/RELEASE_NOTES.md"
        else
            chmod 644 "$release_dir/RELEASE_NOTES.md"
        fi
    fi

    # Include top-level documentation for direct GitHub Release upload/inspection
    local doc
    for doc in README.md MANUAL.md CHANGELOG.md LICENSE LICENSE.md PROJECT.md; do
        if [ -f "$SRCDIR_ABS/$doc" ]; then
            install -m 644 "$SRCDIR_ABS/$doc" "$release_dir/$doc"
            install -m 644 "$SRCDIR_ABS/$doc" "$release_dir/docs/$doc"
        fi
    done

    # Include packaging guide, man pages, and examples under docs/
    if [ -f "$SRCDIR_ABS/packaging/README.md" ]; then
        install -m 644 "$SRCDIR_ABS/packaging/README.md" "$release_dir/docs/PACKAGING.md"
    fi
    if [ -f "$SRCDIR_ABS/man/mde.1" ]; then
        install -m 644 "$SRCDIR_ABS/man/mde.1" "$release_dir/docs/man/mde.1"
    fi
    if [ -f "$SRCDIR_ABS/man/md2epub.1" ]; then
        install -m 644 "$SRCDIR_ABS/man/md2epub.1" "$release_dir/docs/man/md2epub.1"
    fi
    if [ -d "$SRCDIR_ABS/examples" ]; then
        cp -Rp "$SRCDIR_ABS/examples" "$release_dir/docs/examples"
    fi

    # Generate unified SHA256SUMS for all top-level release files
    if command -v sha256sum >/dev/null 2>&1; then
        (cd "$release_dir" && find . -maxdepth 1 -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)
    elif command -v shasum >/dev/null 2>&1; then
        (cd "$release_dir" && find . -maxdepth 1 -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort | xargs shasum -a 256 > SHA256SUMS)
    fi

    echo ""
    echo "=========================================================="
    echo " GitHub Release Directory Ready: mde-${VERSION}/"
    echo "=========================================================="
    (cd "$release_dir" && ls -lh)
}

case "$TARGET" in
    deb)     build_deb ;;
    deb-src) build_deb_src ;;
    rpm)     build_rpm ;;
    arch)    build_arch ;;
    alpine)  build_alpine ;;
    tarball) build_tarball ;;
    release) build_release ;;
    all)     build_all ;;
    *)
        echo "Error: Unknown packaging target '$TARGET'" >&2
        usage >&2
        exit 1
        ;;
esac
