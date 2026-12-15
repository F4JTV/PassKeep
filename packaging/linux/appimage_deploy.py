#!/usr/bin/env python3
"""Copies Qt and the shared libraries Passkeep needs into an AppDir.

Called by make_appimage.sh once the program is installed in APPDIR/usr/bin. It adds:

  usr/plugins       the Qt plugins of a desktop (X11, Wayland, input methods, SVG and images)
  usr/qml           the QML modules the interface imports, found with qmlimportscanner
  usr/lib           Qt and every library they need, except the ones of EXCLUDED below
  usr/translations  Qt's own French texts (file dialogs, standard buttons)
  usr/bin/qt.conf   so that Qt looks for all of this inside the AppDir

Every program and library gets a RUNPATH relative to itself ($ORIGIN/...), so the AppImage
needs no LD_LIBRARY_PATH (which would leak into the programs Passkeep starts, like the web
browser). Finally, it checks which C library and C++ library versions the bundle needs.

Usage: appimage_deploy.py --appdir DIR --qmake QMAKE --qml-dir DIR
                          [--max-glibc 2.35] [--max-glibcxx 3.4.30] [--report FILE]
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

# Libraries left to the system, as in the AppImage project's exclude list
# (github.com/AppImageCommunity/pkg2appimage/blob/master/excludelist), plus the ones the graphics
# drivers load themselves (an older copy loaded first would lack the symbols a newer Mesa needs)
# and the base of every Ubuntu desktop since 22.04 (GLib, D-Bus, Kerberos). libxkbcommon stays
# bundled: libxkbcommon-x11 reads its internal structures, so both must be of the same release.
EXCLUDED = {
    # C library
    "ld-linux.so.2", "ld-linux-x86-64.so.2", "libanl.so.1", "libBrokenLocale.so.1",
    "libcidn.so.1", "libc.so.6", "libdl.so.2", "libm.so.6", "libmvec.so.1", "libpthread.so.0",
    "libresolv.so.2", "librt.so.1", "libthread_db.so.1", "libutil.so.1", "libnsl.so.1",
    "libcrypt.so.1",
    # Compiler runtime: newer on every system than on Ubuntu 22.04, and needed by Mesa
    "libstdc++.so.6", "libgcc_s.so.1",
    # OpenGL, EGL, Vulkan and the graphics drivers
    "libGL.so.1", "libEGL.so.1", "libGLdispatch.so.0", "libGLX.so.0", "libOpenGL.so.0",
    "libGLESv2.so.2", "libdrm.so.2", "libglapi.so.0", "libgbm.so.1", "libvulkan.so.1",
    # X11 and the XCB extensions the drivers use
    "libX11.so.6", "libX11-xcb.so.1", "libXau.so.6", "libXdmcp.so.6", "libXext.so.6",
    "libXfixes.so.3", "libXxf86vm.so.1", "libICE.so.6", "libSM.so.6", "libxshmfence.so.1",
    "libxcb.so.1", "libxcb-dri2.so.0", "libxcb-dri3.so.0", "libxcb-glx.so.0",
    "libxcb-present.so.0", "libxcb-randr.so.0", "libxcb-render.so.0", "libxcb-shm.so.0",
    "libxcb-sync.so.1", "libxcb-xfixes.so.0",
    # Wayland
    "libwayland-client.so.0", "libwayland-cursor.so.0", "libwayland-egl.so.1",
    "libwayland-server.so.0",
    # Fonts: they must read the font configuration of the system
    "libfontconfig.so.1", "libfreetype.so.6", "libharfbuzz.so.0", "libfribidi.so.0",
    # Base of the system
    "libz.so.1", "libzstd.so.1", "libexpat.so.1", "libuuid.so.1", "libcom_err.so.2",
    "libgpg-error.so.0", "libgmp.so.10", "libusb-1.0.so.0", "libasound.so.2", "libjack.so.0",
    "libpipewire-0.3.so.0", "libdbus-1.so.3", "libsystemd.so.0", "libudev.so.1",
    "libglib-2.0.so.0", "libgobject-2.0.so.0", "libgio-2.0.so.0", "libgmodule-2.0.so.0",
    "libgthread-2.0.so.0", "libproxy.so.1",
    "libgssapi_krb5.so.2", "libkrb5.so.3", "libk5crypto.so.3", "libkrb5support.so.0",
    "libkeyutils.so.1",
}
EXCLUDED_PREFIXES = ("libnss_",)

# Plugins: name list, or None for the whole folder. "required" ones stop the build if missing.
PLUGINS = {
    "platforms": ["libqxcb.so", "libqwayland-egl.so", "libqwayland-generic.so", "libqoffscreen.so"],
    "xcbglintegrations": None,
    "wayland-decoration-client": None,
    "wayland-graphics-integration-client": None,
    "wayland-shell-integration": None,
    "platforminputcontexts": ["libcomposeplatforminputcontextplugin.so",
                              "libibusplatforminputcontextplugin.so"],
    "imageformats": ["libqgif.so", "libqico.so", "libqjpeg.so", "libqsvg.so", "libqwebp.so"],
    "iconengines": ["libqsvgicon.so"],
}
REQUIRED_PLUGINS = {"platforms/libqxcb.so", "imageformats/libqsvg.so", "iconengines/libqsvgicon.so"}
WAYLAND_PLUGIN = "platforms/libqwayland-egl.so"

# QML modules loaded at run time, invisible to qmlimportscanner: the style chosen in main.cpp,
# the modules QtQml imports, and the Qt Quick implementation of the dialogs (the AppImage has no
# platform theme, hence no native dialogs).
FORCED_MODULES = ["QtQuick.Controls.Material", "QtQuick.Controls.Basic"]
RUNTIME_DEPENDENCIES = {
    # QtQml is built into libQt6Qml and has no qmldir in some distributions.
    "QtQml": ["QtQml.Base", "QtQml.Models", "QtQml.WorkerScript"],
    "QtQuick.Dialogs": ["QtQuick.Dialogs.quickimpl"],
    "QtQuick.Dialogs.quickimpl": ["Qt.labs.folderlistmodel", "QtQuick.Layouts"],
}
# Styles Passkeep never uses (QtQuick.Controls lists them as optional imports).
UNUSED_STYLES = ("Fusion", "Imagine", "Universal", "FluentWinUI3", "Windows", "macOS", "iOS")

TRANSLATION_SKIP = ("qt_help_",)


def note(message):
    print(f"==> {message}", flush=True)


def warn(message):
    print(f"Warning: {message}", file=sys.stderr, flush=True)


def die(message):
    print(f"Error: {message}", file=sys.stderr, flush=True)
    sys.exit(1)


def run(args, **kwargs):
    return subprocess.run(args, check=True, capture_output=True, text=True, **kwargs).stdout


def qt_paths(qmake):
    paths = {}
    for line in run([qmake, "-query"]).splitlines():
        key, _, value = line.partition(":")
        if key and key not in paths:
            paths[key] = value
    return paths


def is_elf(path):
    try:
        with open(path, "rb") as f:
            return f.read(4) == b"\x7fELF"
    except OSError:
        return False


def needed(path):
    """DT_NEEDED entries of an ELF file."""
    out = run(["objdump", "-p", str(path)])
    return re.findall(r"^\s+NEEDED\s+(\S+)", out, re.M)


def excluded(soname):
    return soname in EXCLUDED or soname.startswith(EXCLUDED_PREFIXES)


def ldconfig_map():
    """soname -> path of the 64-bit libraries known to the dynamic loader."""
    libs = {}
    for line in run(["/sbin/ldconfig", "-p"]).splitlines()[1:]:
        m = re.match(r"\s+(\S+) \(([^)]*)\) => (\S+)", line)
        if m and "x86-64" in m.group(2) and m.group(1) not in libs:
            libs[m.group(1)] = m.group(3)
    return libs


def copy_file(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(os.path.realpath(src), dst)
    os.chmod(dst, 0o755 if is_elf(dst) else 0o644)


class Deployer:
    def __init__(self, appdir, qmake, qml_dir, report=None):
        self.report = report
        self.appdir = Path(appdir).resolve()
        self.usr = self.appdir / "usr"
        self.qml_dir = Path(qml_dir).resolve()
        self.qt = qt_paths(qmake)
        for key in ("QT_VERSION", "QT_INSTALL_LIBS", "QT_INSTALL_PLUGINS", "QT_INSTALL_QML"):
            if not self.qt.get(key):
                die(f"{qmake} -query gave no {key}")
        self.qt_libs = Path(self.qt["QT_INSTALL_LIBS"])
        self.qt_plugins = Path(self.qt["QT_INSTALL_PLUGINS"])
        self.qt_qml = Path(self.qt["QT_INSTALL_QML"])
        self.system_libs = ldconfig_map()
        self.system_needed = set()
        self.missing = set()

    # --- Plugins ---------------------------------------------------------------------------------
    def deploy_plugins(self):
        note(f"Qt {self.qt['QT_VERSION']} plugins from {self.qt_plugins}")
        for folder, names in PLUGINS.items():
            src_dir = self.qt_plugins / folder
            if names is None:
                names = sorted(p.name for p in src_dir.glob("*.so")) if src_dir.is_dir() else []
            for name in names:
                src = src_dir / name
                rel = f"{folder}/{name}"
                if src.is_file():
                    copy_file(src, self.usr / "plugins" / rel)
                elif rel in REQUIRED_PLUGINS:
                    die(f"Qt plugin {src} not found")
                elif rel == WAYLAND_PLUGIN:
                    warn("no Qt Wayland plugin: on Wayland, Passkeep will run through XWayland")

    # --- QML modules -----------------------------------------------------------------------------
    def scan(self, args):
        scanner = None
        for key in ("QT_INSTALL_LIBEXECS", "QT_HOST_LIBEXECS", "QT_INSTALL_BINS", "QT_HOST_BINS"):
            candidate = Path(self.qt.get(key, "")) / "qmlimportscanner"
            if self.qt.get(key) and candidate.is_file():
                scanner = candidate
                break
        if scanner is None:
            die("qmlimportscanner not found in the Qt installation")
        out = subprocess.run([str(scanner), *args, "-importPath", str(self.qt_qml)],
                             check=True, capture_output=True, text=True).stdout
        return [m["name"] for m in json.loads(out or "[]")
                if m.get("type") == "module" and m.get("name")]

    def module_dir(self, name):
        path = self.qt_qml / name.replace(".", "/")
        return path if (path / "qmldir").is_file() else None

    @staticmethod
    def unused(name):
        parts = name.split(".")
        return len(parts) >= 3 and parts[:2] == ["QtQuick", "Controls"] and parts[2] in UNUSED_STYLES

    def copy_module(self, src, dst):
        """Copies a module folder, without the modules nested in it and without designer files."""
        dst.mkdir(parents=True, exist_ok=True)
        for entry in sorted(src.iterdir()):
            if entry.is_dir():
                if entry.name == "designer" or (entry / "qmldir").is_file():
                    continue
                shutil.copytree(entry, dst / entry.name, dirs_exist_ok=True,
                                ignore=shutil.ignore_patterns("designer"))
            else:
                copy_file(entry, dst / entry.name)

    @staticmethod
    def qmldir_imports(qmldir):
        names = []
        for line in qmldir.read_text(encoding="utf-8", errors="replace").splitlines():
            words = line.split()
            while words and words[0] in ("optional", "default"):
                words = words[1:]
            if len(words) >= 2 and words[0] in ("import", "depends"):
                names.append(words[1])
        return names

    def deploy_qml(self):
        note(f"QML modules imported by {self.qml_dir}")
        pending = self.scan(["-rootPath", str(self.qml_dir)]) + FORCED_MODULES
        done = set()
        while pending:
            name = pending.pop(0)
            if name in done:
                continue
            done.add(name)
            if self.unused(name):
                continue
            pending += RUNTIME_DEPENDENCIES.get(name, [])
            src = self.module_dir(name)
            if src is None:
                continue  # built into Qt or the program, or a module of another platform
            dst = self.usr / "qml" / src.relative_to(self.qt_qml)
            self.copy_module(src, dst)
            pending += self.qmldir_imports(src / "qmldir")
            qml_files = [str(p) for p in dst.rglob("*.qml")]
            if qml_files:
                pending += self.scan(["-qmlFiles", *qml_files])
        modules = sorted(str(p.parent.relative_to(self.usr / "qml"))
                         for p in (self.usr / "qml").rglob("qmldir"))
        print("    " + " ".join(m.replace("/", ".") for m in modules), flush=True)

    # --- Translations ----------------------------------------------------------------------------
    def deploy_translations(self, languages):
        src_dir = Path(self.qt.get("QT_INSTALL_TRANSLATIONS", ""))
        copied = []
        for lang in languages:
            for src in sorted(src_dir.glob(f"qt*_{lang}.qm")) if src_dir.is_dir() else []:
                if not src.name.startswith(TRANSLATION_SKIP):
                    copy_file(src, self.usr / "translations" / src.name)
                    copied.append(src.name)
        if not copied:
            warn(f"no Qt translations in {src_dir}: Qt's own texts will be in English")
        else:
            note("Qt translations: " + " ".join(copied))

    def write_qt_conf(self):
        (self.usr / "bin" / "qt.conf").write_text(
            "[Paths]\n"
            "Prefix = ..\n"
            "Libraries = lib\n"
            "Plugins = plugins\n"
            "QmlImports = qml\n"
            "Qml2Imports = qml\n"
            "Translations = translations\n", encoding="utf-8")

    # --- Libraries -------------------------------------------------------------------------------
    def elf_files(self):
        return sorted(p for p in self.usr.rglob("*")
                      if p.is_file() and not p.is_symlink() and is_elf(p))

    def find_library(self, soname):
        candidate = self.qt_libs / soname
        if candidate.exists():
            return candidate
        path = self.system_libs.get(soname)
        return Path(path) if path else None

    def deploy_libraries(self):
        note("Shared libraries")
        lib_dir = self.usr / "lib"
        queue = self.elf_files()
        seen = set()
        while queue:
            elf = queue.pop(0)
            if elf in seen:
                continue
            seen.add(elf)
            for soname in needed(elf):
                if excluded(soname):
                    self.system_needed.add(soname)
                    continue
                dst = lib_dir / soname
                if dst.exists():
                    continue
                src = self.find_library(soname)
                if src is None:
                    self.missing.add(f"{soname} (needed by {elf.relative_to(self.appdir)})")
                    continue
                copy_file(src, dst)
                queue.append(dst)
        if self.missing:
            die("libraries not found:\n    " + "\n    ".join(sorted(self.missing)))
        bundled = sorted(p.name for p in lib_dir.iterdir())
        print(f"    {len(bundled)} bundled: " + " ".join(bundled), flush=True)
        print("    left to the system: " + " ".join(sorted(self.system_needed)), flush=True)

    def set_runpaths(self):
        note("Relative library paths (RUNPATH)")
        lib_dir = self.usr / "lib"
        changed = 0
        for elf in self.elf_files():
            wanted = "$ORIGIN" if elf.parent == lib_dir else \
                "$ORIGIN/" + os.path.relpath(lib_dir, elf.parent)
            if run(["patchelf", "--print-rpath", str(elf)]).strip() != wanted:
                subprocess.run(["patchelf", "--set-rpath", wanted, str(elf)], check=True)
                changed += 1
        print(f"    {changed} file(s) updated", flush=True)

    # --- C and C++ library versions --------------------------------------------------------------
    def check_versions(self, max_glibc, max_glibcxx):
        highest = {"GLIBC": (0,), "GLIBCXX": (0,)}
        culprit = {}
        for elf in self.elf_files():
            out = run(["objdump", "-p", str(elf)])
            for family, version in re.findall(r"\b(GLIBC|GLIBCXX)_([0-9.]+)\b", out):
                parsed = tuple(int(x) for x in version.split("."))
                if parsed > highest[family]:
                    highest[family] = parsed
                    culprit[family] = elf.relative_to(self.appdir)
        text = {k: ".".join(map(str, v)) for k, v in highest.items()}
        note(f"The AppImage needs glibc >= {text['GLIBC']} and libstdc++ with "
             f"GLIBCXX_{text['GLIBCXX']} (from {culprit.get('GLIBC')})")
        if self.report:
            Path(self.report).write_text(f"GLIBC={text['GLIBC']}\nGLIBCXX={text['GLIBCXX']}\n",
                                         encoding="utf-8")
        failed = False
        for family, limit in (("GLIBC", max_glibc), ("GLIBCXX", max_glibcxx)):
            if limit and highest[family] > tuple(int(x) for x in limit.split(".")):
                warn(f"{culprit[family]} needs {family}_{text[family]}, newer than "
                     f"{family}_{limit} (Ubuntu 22.04)")
                failed = True
        if failed:
            die("the bundle would not run on Ubuntu 22.04: build it in an Ubuntu 22.04 container "
                "(see make_appimage.sh --help)")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--appdir", required=True)
    parser.add_argument("--qmake", required=True)
    parser.add_argument("--qml-dir", required=True, help="QML sources of the program")
    parser.add_argument("--languages", default="fr", help="Qt translations, comma-separated")
    parser.add_argument("--max-glibc", default="", help="fail above this glibc version")
    parser.add_argument("--max-glibcxx", default="", help="fail above this GLIBCXX version")
    parser.add_argument("--report", help="write the glibc and GLIBCXX versions needed here")
    args = parser.parse_args()

    for tool in ("objdump", "patchelf"):
        if shutil.which(tool) is None:
            die(f"{tool} not found")
    deployer = Deployer(args.appdir, args.qmake, args.qml_dir, args.report)
    if not (deployer.usr / "bin" / "passkeep").is_file():
        die(f"{deployer.usr / 'bin' / 'passkeep'} not found")
    deployer.deploy_plugins()
    deployer.deploy_qml()
    deployer.deploy_translations([lang for lang in args.languages.split(",") if lang])
    deployer.write_qt_conf()
    deployer.deploy_libraries()
    deployer.set_runpaths()
    deployer.check_versions(args.max_glibc, args.max_glibcxx)


if __name__ == "__main__":
    main()
