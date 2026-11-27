#!/usr/bin/env bash
# Builds Passkeep with the Qt 6 of the distribution: Ubuntu 24.04 (Qt 6.4), Ubuntu 26.04,
# Debian 12 and 13.
#
# Usage: packaging/linux/build_linux.sh [options]
#   --install-deps   install the build dependencies first (apt, asks for sudo)
#   --tests          also build and run the unit tests
#   --clean          start from an empty build directory
#
# Result: build/passkeep. Then packaging/linux/make_deb.sh makes the .deb package.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="$ROOT/build"

die() { echo "Error: $*" >&2; exit 1; }
note() { echo "==> $*"; }

INSTALL_DEPS=0
TESTS=0
CLEAN=0
while [ $# -gt 0 ]; do
    case "$1" in
        --install-deps) INSTALL_DEPS=1 ;;
        --tests) TESTS=1 ;;
        --clean) CLEAN=1 ;;
        -h|--help) sed -n '2,/^set -euo/p' "${BASH_SOURCE[0]}" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
        *) die "unknown option $1 (see --help)" ;;
    esac
    shift
done

# Build dependencies, and the QML modules needed to run the program from the build folder.
DEPS=(
    build-essential cmake ninja-build pkgconf dpkg-dev file
    qt6-base-dev qt6-declarative-dev qt6-svg-dev libgl-dev
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts
    qml6-module-qtquick-templates qml6-module-qtquick-window qml6-module-qtquick-dialogs
    qml6-module-qtqml-workerscript qml6-module-qt-labs-folderlistmodel qml6-module-qtquick-shapes
)

if [ "$INSTALL_DEPS" = 1 ]; then
    note "Installing the build dependencies"
    SUDO=""
    [ "$(id -u)" = 0 ] || SUDO="sudo"
    $SUDO apt-get update
    $SUDO apt-get install -y "${DEPS[@]}"
fi

command -v cmake > /dev/null || die "cmake not found: run with --install-deps"
command -v ninja > /dev/null || die "ninja not found: run with --install-deps"
[ -f /usr/lib/x86_64-linux-gnu/cmake/Qt6/Qt6Config.cmake ] || [ -n "$(find /usr/lib -name Qt6Config.cmake -print -quit 2>/dev/null)" ] \
    || die "Qt 6 development files not found: run with --install-deps"

if [ "$CLEAN" = 1 ]; then
    rm -rf "$BUILD"
fi

TEST_FLAG=OFF
[ "$TESTS" = 1 ] && TEST_FLAG=ON

note "Configuring"
cmake -S "$ROOT" -B "$BUILD" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DPASSKEEP_BUILD_TESTS="$TEST_FLAG"

note "Building"
cmake --build "$BUILD" --parallel

if [ "$TESTS" = 1 ]; then
    note "Running the tests"
    (cd "$BUILD" && QT_QPA_PLATFORM=offscreen ctest --output-on-failure)
fi

echo
echo "Program: $BUILD/passkeep ($("$BUILD/passkeep" --version))"
echo "Package: packaging/linux/make_deb.sh"
