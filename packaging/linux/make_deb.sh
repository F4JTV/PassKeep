#!/usr/bin/env bash
# Makes the .deb package of Passkeep for the distribution it runs on (Ubuntu 24.04, Ubuntu 26.04,
# Debian 12 or 13): build/passkeep_<version>_<distribution><release>_<arch>.deb
#
# Usage: packaging/linux/make_deb.sh [--no-build]
#   --no-build   package the existing build/passkeep without building again
#
# Install: sudo apt install ./build/passkeep_<version>_<distribution><release>_amd64.deb
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="$ROOT/build"
HERE="$ROOT/packaging/linux"

die() { echo "Error: $*" >&2; exit 1; }
note() { echo "==> $*"; }

BUILD_FIRST=1
while [ $# -gt 0 ]; do
    case "$1" in
        --no-build) BUILD_FIRST=0 ;;
        -h|--help) sed -n '2,/^set -euo/p' "${BASH_SOURCE[0]}" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
        *) die "unknown option $1 (see --help)" ;;
    esac
    shift
done

command -v dpkg-deb > /dev/null || die "dpkg-deb not found"
command -v dpkg-shlibdeps > /dev/null || die "dpkg-shlibdeps not found: sudo apt install dpkg-dev"

PKG_VERSION="$(sed -n 's/^ *VERSION \([0-9.]*\)$/\1/p' "$ROOT/CMakeLists.txt" | head -1)"
[ -n "$PKG_VERSION" ] || die "no VERSION found in CMakeLists.txt"
ARCH="$(dpkg --print-architecture)"
# ubuntu24.04, ubuntu26.04, debian12... (read in a subshell: os-release also sets VERSION)
# shellcheck disable=SC1091
DISTRO="$(. /etc/os-release && echo "${ID:-linux}${VERSION_ID:-}")"

if [ "$BUILD_FIRST" = 1 ]; then
    bash "$HERE/build_linux.sh"
fi
[ -x "$BUILD/passkeep" ] || die "build/passkeep not found: run packaging/linux/build_linux.sh"

STAGE="$BUILD/deb-stage"
rm -rf "$STAGE"
mkdir -p "$STAGE/DEBIAN"

note "Installing into the package tree"
DESTDIR="$STAGE" cmake --install "$BUILD" --prefix /usr --strip > /dev/null
install -Dm644 "$HERE/passkeep.desktop" "$STAGE/usr/share/applications/passkeep.desktop"
install -Dm644 "$HERE/passkeep.metainfo.xml" "$STAGE/usr/share/metainfo/passkeep.metainfo.xml"
(cd "$HERE/icons" && find . -type f -name 'passkeep.*' | while read -r icon; do
    install -Dm644 "$icon" "$STAGE/usr/share/icons/$icon"
done)
install -Dm644 "$ROOT/LICENSE" "$STAGE/usr/share/doc/passkeep/copyright"
cat "$ROOT/third_party/monocypher/LICENCE.md" > "$STAGE/usr/share/doc/passkeep/monocypher-licence.md"
chmod 644 "$STAGE/usr/share/doc/passkeep/monocypher-licence.md"

note "Computing the dependencies"
# Shared libraries found by dpkg-shlibdeps, plus the QML modules and plugins loaded at run time.
mkdir -p "$STAGE/debian"
echo "Source: passkeep" > "$STAGE/debian/control"
SHLIBS="$(cd "$STAGE" && dpkg-shlibdeps -O -e usr/bin/passkeep 2> /dev/null | sed -n 's/^shlibs:Depends=//p')"
rm -rf "$STAGE/debian"
[ -n "$SHLIBS" ] || die "dpkg-shlibdeps found no dependency"
QML_DEPS="qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, \
qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtquick-dialogs, \
qml6-module-qtqml-workerscript, qml6-module-qt-labs-folderlistmodel, qml6-module-qtquick-shapes, libqt6svg6"

SIZE="$(du -sk --exclude=DEBIAN "$STAGE" | cut -f1)"
cat > "$STAGE/DEBIAN/control" <<EOF
Package: passkeep
Version: $PKG_VERSION
Section: utils
Priority: optional
Architecture: $ARCH
Installed-Size: $SIZE
Depends: $SHLIBS, $QML_DEPS
Recommends: qt6-translations-l10n, qt6-wayland, qt6-gtk-platformtheme, fprintd
Maintainer: Passkeep Community <passkeep@users.noreply.github.com>
Description: Password manager protected by a master password
 Passkeep keeps identifiers (email addresses or user names) and their
 passwords in a vault encrypted with XChaCha20-Poly1305, with a key derived
 from a master password by Argon2id. It generates passwords under
 constraints (length, upper case, digits, special characters), and imports
 or exports encrypted backups and CSV files of other password managers.
 With a fingerprint reader handled by fprintd, the vault can be unlocked with
 a finger once the master password has been typed in the session.
EOF

find "$STAGE" -type d -exec chmod 755 {} +
DEB="$BUILD/passkeep_${PKG_VERSION}_${DISTRO}_${ARCH}.deb"
rm -f "$DEB"
dpkg-deb --root-owner-group --build "$STAGE" "$DEB" > /dev/null

echo
echo "Package: $DEB ($(du -h "$DEB" | cut -f1))"
dpkg-deb --field "$DEB" Depends | fold -s -w 100 | sed 's/^/    /'
echo "Install: sudo apt install \"$DEB\""
