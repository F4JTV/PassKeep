#!/usr/bin/env python3
"""Stand-in for fprintd on a private D-Bus bus, to test the Linux fingerprint back end without a
reader. It implements the methods and the VerifyStatus signal used by Passkeep, plus a control
interface (net.reactivated.Fprint.Mock on the manager object):
  SetScript(as)       results of the next scans, e.g. ["verify-no-match", "verify-match"]
  SetEnrolled(b)      whether the user has enrolled fingers
  GetCalls() -> as    device methods called so far
Requires python3-dbus and python3-gi."""
import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

SERVICE = "net.reactivated.Fprint"
MANAGER = "/net/reactivated/Fprint/Manager"
DEVICE = "/net/reactivated/Fprint/Device/0"
DEVICE_IF = "net.reactivated.Fprint.Device"
ERROR = "net.reactivated.Fprint.Error."
FINAL = {"verify-match", "verify-no-match", "verify-unknown-error", "verify-disconnected"}


class FprintError(dbus.DBusException):
    def __init__(self, name, message=""):
        super().__init__(message)
        self._dbus_error_name = ERROR + name


class Device(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, DEVICE)
        self.script = ["verify-match"]
        self.enrolled = True
        self.claimed = False
        self.verifying = False
        self.calls = []

    def log(self, name):
        self.calls.append(name)

    @dbus.service.method(DEVICE_IF, in_signature="s", out_signature="as")
    def ListEnrolledFingers(self, username):
        self.log("ListEnrolledFingers")
        if not self.enrolled:
            raise FprintError("NoEnrolledPrints", "no prints")
        return ["right-index-finger"]

    @dbus.service.method(DEVICE_IF, in_signature="s")
    def Claim(self, username):
        self.log("Claim")
        if self.claimed:
            raise FprintError("AlreadyInUse", "claimed")
        self.claimed = True

    @dbus.service.method(DEVICE_IF)
    def Release(self):
        self.log("Release")
        if not self.claimed:
            raise FprintError("ClaimDevice", "not claimed")
        self.claimed = False

    @dbus.service.method(DEVICE_IF, in_signature="s")
    def VerifyStart(self, finger):
        self.log("VerifyStart")
        if not self.claimed:
            raise FprintError("ClaimDevice", "not claimed")
        if self.verifying:
            raise FprintError("AlreadyInUse", "verifying")
        if not self.enrolled:
            raise FprintError("NoEnrolledPrints", "no prints")
        self.verifying = True
        GLib.timeout_add(60, self.scan)

    @dbus.service.method(DEVICE_IF)
    def VerifyStop(self):
        self.log("VerifyStop")
        self.verifying = False

    def scan(self):
        if not self.verifying or not self.script:
            return False            # waits (a test cancels)
        result = self.script.pop(0)
        done = result in FINAL
        self.VerifyStatus(result, done)
        return not done             # keep scanning after a retry status

    @dbus.service.signal(DEVICE_IF, signature="sb")
    def VerifyStatus(self, result, done):
        pass

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        return {"scan-type": "press", "name": "Mock reader"}[name]


class Manager(dbus.service.Object):
    def __init__(self, bus, device):
        super().__init__(bus, MANAGER)
        self.device = device

    @dbus.service.method("net.reactivated.Fprint.Manager", out_signature="o")
    def GetDefaultDevice(self):
        return dbus.ObjectPath(DEVICE)

    @dbus.service.method("net.reactivated.Fprint.Mock", in_signature="as")
    def SetScript(self, script):
        self.device.script = [str(s) for s in script]

    @dbus.service.method("net.reactivated.Fprint.Mock", in_signature="b")
    def SetEnrolled(self, enrolled):
        self.device.enrolled = bool(enrolled)

    @dbus.service.method("net.reactivated.Fprint.Mock", out_signature="as")
    def GetCalls(self):
        calls, self.device.calls = self.device.calls, []
        return calls


def main():
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    name = dbus.service.BusName(SERVICE, bus)
    device = Device(bus)
    Manager(bus, device)
    print("mock fprintd ready", flush=True)
    GLib.MainLoop().run()


if __name__ == "__main__":
    main()
