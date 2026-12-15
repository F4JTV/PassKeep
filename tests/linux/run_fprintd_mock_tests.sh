#!/usr/bin/env bash
# Runs tst_linuxfingerprint against mock_fprintd.py on a private "system" D-Bus bus.
# Usage: tests/linux/run_fprintd_mock_tests.sh <build directory>
# Needs dbus-daemon, python3-dbus and python3-gi.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD="$(cd "${1:-$HERE/../../build}" && pwd)"
TEST="$BUILD/tests/tst_linuxfingerprint"
[ -x "$TEST" ] || { echo "Error: $TEST not found (configure with -DPASSKEEP_BUILD_TESTS=ON)" >&2; exit 1; }

WORK="$(mktemp -d)"
cleanup() {
    if [ -n "${MOCK_PID:-}" ]; then kill "$MOCK_PID" 2>/dev/null || true; fi
    if [ -n "${BUS_PID:-}" ]; then kill "$BUS_PID" 2>/dev/null || true; fi
    rm -rf "$WORK"
}
trap cleanup EXIT

cat > "$WORK/bus.conf" <<CONF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>system</type>
  <listen>unix:path=$WORK/bus</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow user="*"/>
    <allow own="*"/>
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
  </policy>
</busconfig>
CONF

dbus-daemon --config-file="$WORK/bus.conf" --nofork --nopidfile &
BUS_PID=$!
for _ in $(seq 50); do [ -S "$WORK/bus" ] && break; sleep 0.1; done
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$WORK/bus"

# Without fprintd on the bus first, then with the mock.
PASSKEEP_FPRINTD_MOCK=absent QT_QPA_PLATFORM=offscreen "$TEST" absentService

# A Python with the dbus and gi modules (the system one, if another python3 comes first).
PYTHON=""
for candidate in python3 /usr/bin/python3 /usr/bin/python3.[0-9]*; do
    if "$candidate" -c 'import dbus, gi' 2>/dev/null; then
        PYTHON="$candidate"
        break
    fi
done
[ -n "$PYTHON" ] || { echo "Error: python3-dbus and python3-gi are needed" >&2; exit 1; }
"$PYTHON" "$HERE/mock_fprintd.py" > "$WORK/mock.log" 2>&1 &
MOCK_PID=$!
for _ in $(seq 50); do grep -q ready "$WORK/mock.log" 2>/dev/null && break; sleep 0.1; done
grep -q ready "$WORK/mock.log" || { cat "$WORK/mock.log" >&2; exit 1; }
PASSKEEP_FPRINTD_MOCK=1 QT_QPA_PLATFORM=offscreen "$TEST"
