#!/usr/bin/env bash
# Builds Passkeep as an AppImage for x86_64 Linux: one file that runs without installation on
# Ubuntu 22.04 and later, and on other distributions of the same age or newer (glibc 2.35 or
# later), under X11 or Wayland.
#
# Usage: packaging/linux/make_appimage.sh [options]
#   --qt-version SPEC  Qt to download with aqtinstall (official binaries): 6.8 for the latest
#                      6.8 LTS release (default), 6.11, or an exact version such as 6.8.3
#   --qt DIR           use an installed Qt 6.4 or later instead: its folder (~/Qt/6.8.3/gcc_64)
#                      or its qmake. It must run on Ubuntu 22.04: the official binaries do, the
#                      Qt packages of Ubuntu 24.04 do not
#   --native           build on this machine instead of in an Ubuntu 22.04 container. The
#                      AppImage then needs the glibc of this machine (2.39 on Ubuntu 24.04)
#   --engine NAME      container engine: podman or docker (default: the first one that works)
#   --runtime FILE     AppImage runtime to use instead of downloading it
#   --tests            also build and run the unit tests
#   --clean            start from an empty build directory
#
# The build runs in an Ubuntu 22.04 container, so that the AppImage only asks for the C library
# of Ubuntu 22.04: install podman (sudo apt install podman) or docker. On Ubuntu 22.04 itself,
# it builds directly. Qt, the container image and the AppImage runtime are kept in
# ~/.cache/passkeep-appimage for the next builds.
#
# Result: dist/Passkeep-<version>-x86_64.AppImage and its SHA-256 sum.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
HERE="$ROOT/packaging/linux"

# Oldest supported system: Ubuntu 22.04 (glibc 2.35, libstdc++ of GCC 12).
TARGET_GLIBC=2.35
TARGET_GLIBCXX=3.4.30
# AppImage runtime (static: no libfuse2 needed on the target), pinned release and checksum.
RUNTIME_TAG=20251108
RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
RUNTIME_URL="https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME_TAG/runtime-x86_64"
AQT_VERSION=3.3.0
# Bump the suffix whenever the image recipe below changes.
IMAGE=localhost/passkeep-appimage-build:22.04-1

die() { echo "Error: $*" >&2; exit 1; }
note() { echo "==> $*"; }
version_le() { printf '%s\n%s\n' "$1" "$2" | sort -V -C; }

MODE=auto
IN_CONTAINER=0
QT_SPEC=6.8
QT_GIVEN=""
ENGINE=""
RUNTIME_FILE=""
TESTS=0
CLEAN=0
while [ $# -gt 0 ]; do
    case "$1" in
        --qt-version) [ $# -ge 2 ] || die "--qt-version needs a value"; QT_SPEC="$2"; shift ;;
        --qt) [ $# -ge 2 ] || die "--qt needs a folder or a qmake"; QT_GIVEN="$2"; shift ;;
        --native) MODE=native ;;
        --engine) [ $# -ge 2 ] || die "--engine needs podman or docker"; ENGINE="$2"; MODE=container; shift ;;
        --runtime) [ $# -ge 2 ] || die "--runtime needs a file"; RUNTIME_FILE="$2"; shift ;;
        --tests) TESTS=1 ;;
        --clean) CLEAN=1 ;;
        --in-container) IN_CONTAINER=1 ;;
        -h|--help) sed -n '2,/^set -euo/p' "${BASH_SOURCE[0]}" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
        *) die "unknown option $1 (see --help)" ;;
    esac
    shift
done

[ "$(uname -m)" = x86_64 ] || die "this script makes x86_64 AppImages, on an x86_64 machine"
PKG_VERSION="$(sed -n 's/^ *VERSION \([0-9.]*\)$/\1/p' "$ROOT/CMakeLists.txt" | head -1)"
[ -n "$PKG_VERSION" ] || die "no VERSION found in CMakeLists.txt"
HOST_GLIBC="$(getconf GNU_LIBC_VERSION | awk '{print $2}')"
if [ "$MODE" = auto ]; then
    if [ "$IN_CONTAINER" = 1 ] || version_le "$HOST_GLIBC" "$TARGET_GLIBC"; then
        MODE=native
    else
        MODE=container
    fi
fi
if [ -n "$RUNTIME_FILE" ]; then
    [ -f "$RUNTIME_FILE" ] || die "$RUNTIME_FILE not found"
    RUNTIME_FILE="$(cd "$(dirname "$RUNTIME_FILE")" && pwd)/$(basename "$RUNTIME_FILE")"
fi
if [ -n "$QT_GIVEN" ]; then
    [ -e "$QT_GIVEN" ] || die "$QT_GIVEN not found"
    QT_GIVEN="$(cd "$(dirname "$QT_GIVEN")" && pwd)/$(basename "$QT_GIVEN")"
fi

# --- Container: run this script again inside Ubuntu 22.04 ---------------------------------------
if [ "$MODE" = container ]; then
    CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/passkeep-appimage"
    mkdir -p "$CACHE"
    if [ -z "$ENGINE" ]; then
        for candidate in podman docker; do
            if command -v "$candidate" > /dev/null && "$candidate" info > /dev/null 2>&1; then
                ENGINE="$candidate"
                break
            fi
        done
        [ -n "$ENGINE" ] || die "no working container engine. Install podman (sudo apt install podman),
       or build with --native: the AppImage will then need glibc $HOST_GLIBC or later"
    fi
    case "$ENGINE" in podman|docker) ;; *) die "unknown engine $ENGINE (podman or docker)" ;; esac
    command -v "$ENGINE" > /dev/null || die "$ENGINE not found"
    "$ENGINE" info > /dev/null 2>&1 || die "$ENGINE does not work for this user (with docker: sudo usermod -aG docker \$USER, then log in again)"

    PROXY_ARGS=()
    for var in http_proxy https_proxy no_proxy HTTP_PROXY HTTPS_PROXY NO_PROXY; do
        [ -n "${!var:-}" ] && PROXY_ARGS+=(-e "$var")
    done
    NET_ARGS=()
    [ -n "${CONTAINER_NETWORK:-}" ] && NET_ARGS+=(--network "$CONTAINER_NETWORK")

    if ! "$ENGINE" image inspect "$IMAGE" > /dev/null 2>&1; then
        note "Preparing the Ubuntu 22.04 build image ($ENGINE, once)"
        RECIPE="$(mktemp -d)"
        cat > "$RECIPE/Containerfile" <<EOF
FROM docker.io/library/ubuntu:22.04
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update \\
 && apt-get install -y --no-install-recommends \\
    build-essential cmake ninja-build python3 python3-venv ca-certificates curl binutils \\
    patchelf squashfs-tools fonts-dejavu-core \\
    libgl-dev libegl-dev libvulkan-dev libxkbcommon-dev libxkbcommon-x11-0 libglib2.0-0 \\
    libdbus-1-3 libfontconfig1 libfreetype6 libx11-xcb1 libxcb1 libxcb-cursor0 libxcb-glx0 \\
    libxcb-icccm4 libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render-util0 \\
    libxcb-shape0 libxcb-shm0 libxcb-sync1 libxcb-util1 libxcb-xfixes0 libxcb-xinerama0 \\
    libxcb-xinput0 libxcb-xkb1 libwayland-client0 libwayland-cursor0 libwayland-egl1 \\
    libsm6 libice6 libgssapi-krb5-2 libzstd1 \\
 && rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /opt/aqt && /opt/aqt/bin/pip install --no-cache-dir aqtinstall==$AQT_VERSION
EOF
        BUILD_ARGS=()
        for var in http_proxy https_proxy no_proxy HTTP_PROXY HTTPS_PROXY NO_PROXY; do
            [ -n "${!var:-}" ] && BUILD_ARGS+=(--build-arg "$var=${!var}")
        done
        "$ENGINE" build "${NET_ARGS[@]}" "${BUILD_ARGS[@]}" -t "$IMAGE" -f "$RECIPE/Containerfile" "$RECIPE"
        rm -f "$RECIPE/Containerfile"
        rmdir "$RECIPE"
    fi

    RUN_ARGS=(run --rm --security-opt label=disable "${NET_ARGS[@]}" "${PROXY_ARGS[@]}"
              -v "$ROOT:/src" -v "$CACHE:/cache" -e PASSKEEP_APPIMAGE_CACHE=/cache -w /src)
    # Rootless podman maps the container's root to this user; docker needs the user named.
    [ "$ENGINE" = docker ] && RUN_ARGS+=(--user "$(id -u):$(id -g)" -e HOME=/tmp)
    [ -t 1 ] && RUN_ARGS+=(-t)
    FORWARD=(--in-container --qt-version "$QT_SPEC")
    [ "$TESTS" = 1 ] && FORWARD+=(--tests)
    [ "$CLEAN" = 1 ] && FORWARD+=(--clean)
    if [ -n "$RUNTIME_FILE" ]; then
        cp "$RUNTIME_FILE" "$CACHE/runtime-given"
        FORWARD+=(--runtime /cache/runtime-given)
    fi
    if [ -n "$QT_GIVEN" ]; then
        # The Qt folder is shared at the same path, where its qmake expects it.
        QT_DIR="$QT_GIVEN"
        [ -f "$QT_DIR" ] && QT_DIR="$(dirname "$(dirname "$QT_DIR")")"
        case "$QT_DIR" in
            /usr|/usr/*|/opt/qt6*) die "the Qt of the distribution ($QT_DIR) cannot go in the container: use an official Qt, or --native" ;;
        esac
        RUN_ARGS+=(-v "$QT_DIR:$QT_DIR:ro")
        FORWARD+=(--qt "$QT_GIVEN")
    fi
    note "Building in Ubuntu 22.04 ($ENGINE)"
    exec "$ENGINE" "${RUN_ARGS[@]}" "$IMAGE" bash /src/packaging/linux/make_appimage.sh "${FORWARD[@]}"
fi

# --- Build environment ---------------------------------------------------------------------------
if [ "$IN_CONTAINER" = 1 ]; then
    BUILD="$ROOT/build-appimage"
else
    BUILD="$ROOT/build-appimage-native"
fi
CACHE="${PASSKEEP_APPIMAGE_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/passkeep-appimage}"
mkdir -p "$CACHE"
# On a system older than Ubuntu 22.04's or equal to it, the bundle must stay within its limits.
CHECK_ARGS=()
if version_le "$HOST_GLIBC" "$TARGET_GLIBC"; then
    CHECK_ARGS=(--max-glibc "$TARGET_GLIBC" --max-glibcxx "$TARGET_GLIBCXX")
fi

MISSING=()
for tool in cmake c++ objdump patchelf mksquashfs python3 sha256sum; do
    command -v "$tool" > /dev/null || MISSING+=("$tool")
done
if [ "${#MISSING[@]}" -gt 0 ]; then
    die "missing: ${MISSING[*]}. On Ubuntu:
       sudo apt install build-essential cmake ninja-build patchelf squashfs-tools python3-venv curl \\
         libgl-dev libegl-dev libxkbcommon-dev libxcb-cursor0 libxcb-icccm4 libxcb-image0 \\
         libxcb-keysyms1 libxcb-render-util0 libxcb-xinerama0 libxcb-xkb1 libxkbcommon-x11-0"
fi

# --- Qt ------------------------------------------------------------------------------------------
if [ -n "$QT_GIVEN" ]; then
    QMAKE=""
    if [ -f "$QT_GIVEN" ]; then
        QMAKE="$QT_GIVEN"
    else
        for candidate in "$QT_GIVEN/bin/qmake6" "$QT_GIVEN/bin/qmake"; do
            [ -x "$candidate" ] && { QMAKE="$candidate"; break; }
        done
    fi
    [ -n "$QMAKE" ] && [ -x "$QMAKE" ] || die "no qmake in $QT_GIVEN"
else
    # aqt writes its log in the current folder: run it in the cache.
    aqt() { (cd "$CACHE" && "$AQT" "$@"); }
    AQT=/opt/aqt/bin/aqt
    if [ ! -x "$AQT" ]; then
        AQT="$CACHE/aqt-venv/bin/aqt"
        if [ ! -x "$AQT" ]; then
            note "Installing aqtinstall $AQT_VERSION (downloads Qt)"
            python3 -m venv "$CACHE/aqt-venv" || die "python3 -m venv failed: sudo apt install python3-venv"
            "$CACHE/aqt-venv/bin/pip" install --quiet "aqtinstall==$AQT_VERSION"
        fi
    fi
    if [[ "$QT_SPEC" =~ ^6\.[0-9]+\.[0-9]+$ ]]; then
        QT_VER="$QT_SPEC"
    elif QT_VER="$(ls -d "$CACHE/qt/$QT_SPEC".* 2>/dev/null | sed 's|.*/||' | sort -V | tail -1)" \
            && [ -n "$QT_VER" ] && [ -z "${PASSKEEP_QT_UPDATE:-}" ]; then
        : # a release of this series is already downloaded (PASSKEEP_QT_UPDATE=1 looks again)
    else
        QT_VER="$(aqt list-qt linux desktop --spec "$QT_SPEC" --latest-version)" \
            || die "cannot list the Qt releases (network?)"
    fi
    [[ "$QT_VER" =~ ^6\.[0-9]+\.[0-9]+$ ]] || die "no Qt release matches $QT_SPEC"
    QMAKE="$(ls -d "$CACHE/qt/$QT_VER"/*/bin/qmake 2>/dev/null | head -1 || true)"
    if [ -z "$QMAKE" ]; then
        QT_ARCH="$(aqt list-qt linux desktop --arch "$QT_VER" | tr ' ' '\n' | grep -E '^(linux_)?gcc_64$' | head -1)"
        [ -n "$QT_ARCH" ] || die "no x86_64 desktop build of Qt $QT_VER"
        note "Downloading Qt $QT_VER ($QT_ARCH) into $CACHE/qt"
        aqt install-qt linux desktop "$QT_VER" "$QT_ARCH" --outputdir "$CACHE/qt"
        QMAKE="$(ls -d "$CACHE/qt/$QT_VER"/*/bin/qmake 2>/dev/null | head -1 || true)"
        [ -n "$QMAKE" ] || die "Qt $QT_VER was not installed in $CACHE/qt"
    fi
fi
QT_VERSION="$("$QMAKE" -query QT_VERSION)"
QT_PREFIX="$("$QMAKE" -query QT_INSTALL_PREFIX)"
case "$QT_VERSION" in 6.*) ;; *) die "$QMAKE is Qt $QT_VERSION, Qt 6 is needed" ;; esac
version_le 6.4 "$QT_VERSION" || die "Qt $QT_VERSION is too old: 6.4 or later is needed"
note "Qt $QT_VERSION from $QT_PREFIX"

# --- Build ---------------------------------------------------------------------------------------
if [ -f "$BUILD/.qmake" ] && [ "$(cat "$BUILD/.qmake")" != "$QMAKE" ]; then
    CLEAN=1   # another Qt: CMake must start again
fi
if [ "$CLEAN" = 1 ] && [ -d "$BUILD" ]; then
    rm -rf "$BUILD"
fi
mkdir -p "$BUILD"
echo "$QMAKE" > "$BUILD/.qmake"

GENERATOR=()
command -v ninja > /dev/null && GENERATOR=(-G Ninja)
TEST_FLAG=OFF
[ "$TESTS" = 1 ] && TEST_FLAG=ON
note "Configuring"
cmake -S "$ROOT" -B "$BUILD" "${GENERATOR[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$QT_PREFIX" \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DPASSKEEP_BUILD_TESTS="$TEST_FLAG" > "$BUILD/configure.log" \
    || { cat "$BUILD/configure.log"; die "CMake configuration failed"; }
note "Building"
cmake --build "$BUILD" --parallel
if [ "$TESTS" = 1 ]; then
    note "Running the tests"
    (cd "$BUILD" && QT_QPA_PLATFORM=offscreen ctest --output-on-failure)
fi

# --- AppDir --------------------------------------------------------------------------------------
APPDIR="$BUILD/AppDir"
rm -rf "$APPDIR"
note "Installing into the AppDir"
DESTDIR="$APPDIR" cmake --install "$BUILD" --prefix /usr --strip > /dev/null
install -Dm644 "$HERE/passkeep.desktop" "$APPDIR/usr/share/applications/passkeep.desktop"
install -Dm644 "$HERE/passkeep.metainfo.xml" "$APPDIR/usr/share/metainfo/passkeep.metainfo.xml"
(cd "$HERE/icons" && find . -type f -name 'passkeep.*' | while read -r icon; do
    install -Dm644 "$icon" "$APPDIR/usr/share/icons/$icon"
done)
install -Dm644 "$ROOT/LICENSE" "$APPDIR/usr/share/doc/passkeep/copyright"
install -Dm644 "$ROOT/third_party/monocypher/LICENCE.md" "$APPDIR/usr/share/doc/passkeep/monocypher-licence.md"
for lib in quirc qrcodegen; do
    for file in "$ROOT/third_party/$lib"/LICENSE*; do
        [ -f "$file" ] && install -Dm644 "$file" "$APPDIR/usr/share/doc/passkeep/$lib-$(basename "$file")"
    done
done

# Entry, desktop file and icon at the top of the AppDir, as the AppImage format expects.
{ cat "$HERE/passkeep.desktop"; echo "X-AppImage-Version=$PKG_VERSION"; } > "$APPDIR/passkeep.desktop"
install -m644 "$HERE/icons/hicolor/256x256/apps/passkeep.png" "$APPDIR/passkeep.png"
ln -s passkeep.png "$APPDIR/.DirIcon"
cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
# Entry point of the Passkeep AppImage. The libraries are found through relative RUNPATHs and
# qt.conf, so nothing leaks into the programs Passkeep opens (web browser, file manager).
HERE="$(dirname "$(readlink -f "$0")")"
# Plugins and QML modules of the system Qt would not match the bundled Qt.
unset QT_PLUGIN_PATH QML2_IMPORT_PATH QML_IMPORT_PATH
exec "$HERE/usr/bin/passkeep" "$@"
EOF
chmod 755 "$APPDIR/AppRun"

QML_DIR="$BUILD/Passkeep"   # the QML files of this build only (no camera page)
[ -d "$QML_DIR" ] || QML_DIR="$ROOT/qml"
python3 "$HERE/appimage_deploy.py" --appdir "$APPDIR" --qmake "$QMAKE" --qml-dir "$QML_DIR" \
    --report "$BUILD/needs.txt" "${CHECK_ARGS[@]}"
NEEDED_GLIBC="$(sed -n 's/^GLIBC=//p' "$BUILD/needs.txt")"

# --- Start check: the interface must load with the bundled Qt only ------------------------------
note "Checking that the bundle starts"
"$APPDIR/AppRun" --version
TRY="$(mktemp -d)"
set +e
env HOME="$TRY" XDG_CONFIG_HOME="$TRY/config" XDG_DATA_HOME="$TRY/data" XDG_CACHE_HOME="$TRY/cache" \
    PASSKEEP_DATA_DIR="$TRY/vault" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
    timeout 8 "$APPDIR/AppRun" > "$TRY/log" 2>&1
STATUS=$?
set -e
if [ "$STATUS" != 124 ] || grep -qiE "is not installed|cannot load library|failed to load component|could not find the qt platform plugin|module .* not found" "$TRY/log"; then
    cat "$TRY/log" >&2
    die "the bundle does not start (exit status $STATUS)"
fi
rm -rf "$TRY"
echo "    the interface loads (offscreen)"

# --- AppImage ------------------------------------------------------------------------------------
if [ -z "$RUNTIME_FILE" ]; then
    RUNTIME_FILE="$CACHE/runtime-x86_64-$RUNTIME_TAG"
    if [ ! -f "$RUNTIME_FILE" ] || ! echo "$RUNTIME_SHA256  $RUNTIME_FILE" | sha256sum -c --status; then
        note "Downloading the AppImage runtime ($RUNTIME_TAG)"
        if command -v curl > /dev/null; then
            curl -fsSL --retry 3 -o "$RUNTIME_FILE.part" "$RUNTIME_URL" || die "download of $RUNTIME_URL failed"
        elif command -v wget > /dev/null; then
            wget -q -O "$RUNTIME_FILE.part" "$RUNTIME_URL" || die "download of $RUNTIME_URL failed"
        else
            die "curl or wget is needed to download the AppImage runtime"
        fi
        echo "$RUNTIME_SHA256  $RUNTIME_FILE.part" | sha256sum -c --status \
            || die "the runtime downloaded from $RUNTIME_URL does not have the expected SHA-256"
        mv "$RUNTIME_FILE.part" "$RUNTIME_FILE"
    fi
fi

note "Compressing (squashfs, zstd)"
PAYLOAD="$BUILD/payload.squashfs"
rm -f "$PAYLOAD"
mksquashfs "$APPDIR" "$PAYLOAD" -root-owned -noappend -comp zstd -Xcompression-level 19 \
    -b 1M -no-progress > "$BUILD/mksquashfs.log" || { cat "$BUILD/mksquashfs.log"; die "mksquashfs failed"; }

mkdir -p "$ROOT/dist"
NAME="Passkeep-$PKG_VERSION-x86_64.AppImage"
OUT="$ROOT/dist/$NAME"
cat "$RUNTIME_FILE" "$PAYLOAD" > "$OUT.part"
chmod 755 "$OUT.part"
mv "$OUT.part" "$OUT"
rm -f "$PAYLOAD"
(cd "$ROOT/dist" && sha256sum "$NAME" > "$NAME.sha256")

echo
echo "AppImage: dist/$NAME ($(du -h "$OUT" | cut -f1), Qt $QT_VERSION)"
if [ "${#CHECK_ARGS[@]}" -gt 0 ]; then
    echo "Runs on Ubuntu 22.04 and later (it needs glibc $NEEDED_GLIBC or later)."
else
    echo "Built without a container: it needs glibc $NEEDED_GLIBC or later, so not Ubuntu 22.04."
fi
echo "Start: chmod +x dist/$NAME && ./dist/$NAME"
