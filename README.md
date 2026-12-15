# Passkeep

Passkeep is a password manager for Windows, Linux and Android, written in C++ with Qt 6 and QML.
It keeps pairs of identifiers (an email address or a user name) and passwords in a vault protected
by a single master password. The interface is in French.

## Features

- **Encrypted vault**: nothing is stored in clear. The whole vault (services, identifiers,
  passwords, addresses and notes) is encrypted with XChaCha20-Poly1305 and a key derived from the
  master password by Argon2id.
- **Entries**: service or site name, identifier (email address, checked, or user name), password,
  web address, notes and two-factor key. Search ignores case and accents.
- **Two-factor codes (TOTP)**: paste the key a site gives when two-factor authentication is
  switched on (Base32 key, or `otpauth://totp/` address; SHA-1, SHA-256 or SHA-512, 6 to 8 digits,
  any period, and Steam Guard codes). The current code is shown with the seconds left, on the
  entry page and in the editor (to confirm the activation on the site), and is copied in one tap
  from the list. The key stays encrypted in memory like the passwords.
- **QR codes** of two-factor setup pages, read with the camera on Android, and on a computer
  straight from the screen (Windows, Linux under X11), from a screenshot on the clipboard or from
  an image file (also on Android, for a code shown on the phone itself). Light-on-dark,
  mirrored, tilted and blurry codes are read too; codes that are not two-factor keys (web links,
  HOTP keys) are refused with the reason.
- **Google Authenticator import**: the QR codes of its export (*Transfer accounts > Export
  accounts*) are read one after the other, with the count of those left to read. Each account
  is matched with the vault: its key is added to the entry of the same service and identifier,
  or the entry is reported as already holding it (same key, whatever its name), or a new entry
  without password is created; replacing a different key is only done when ticked. HOTP and MD5
  accounts are listed but not imported.
- **Entries without password** hold a two-factor key alone, as in an authenticator; they are not
  counted as weak passwords and a password can be added later.
- **Local network sync** between Windows, Ubuntu and Android devices, directly over the local
  network (Wi-Fi), end-to-end encrypted, without server or cloud. Devices are paired once with a
  12-character code, shown with a QR code (scanned by the phone, or read from the screen); then
  changes go across by themselves whenever Passkeep is open and unlocked on both devices. Each
  device keeps its own master password. The most recent change of an entry wins; deletions are
  synced too.
- **Password generator** with constraints: length (4 to 128), lower case, upper case, digits,
  special characters (editable set), minimum number of digits and of special characters, ambiguous
  characters (`I l 1 | O 0 o` and quotes) and any other characters excluded. The entropy of the
  settings is shown.
- **Audit**: weak and reused passwords are flagged and can be listed.
- **Backup**: encrypted export and import (`.passkeep`) with a password of your choice. A vault
  file can also be imported with its own master password.
- **Transfer**: CSV import from Bitwarden, KeePass/KeePassXC, Chrome, Edge, Brave, Firefox,
  LastPass, 1Password, Dashlane, Proton Pass and spreadsheets (comma or semicolon, UTF-8 or
  Windows-1252), two-factor keys included; CSV export (`name,url,username,password,notes,totp`,
  read by most managers), after a warning that the file is not encrypted.
- **Duplicates** on import (same service and same identifier): keep the vault's version, take the
  file's, or keep both.
- **Automatic lock** after 1 to 60 minutes without activity, and optionally as soon as the
  application goes to the background (Android) or its window is minimised.
- **Clipboard**: a copied password, code or identifier is removed after 10 seconds to 5 minutes
  (30 seconds by default), with a countdown and a button to clear it at once. The clipboard is
  only cleared if it still holds what Passkeep put there.
- **Biometric unlock** on Android (fingerprint), Windows (Windows Hello) and Linux (fingerprint
  reader handled by fprintd), chosen in the settings: *Déverrouillage du coffre* → master
  password or biometrics. The master password always remains accepted.
- **Master password change**, with a new encryption key.
- Light, dark or system theme; phone, tablet and desktop layouts.

## Security design

| | |
|---|---|
| Key derivation | Argon2id, 64 MiB, 3 passes, 1 lane, 16-byte random salt |
| Encryption | XChaCha20-Poly1305 (random 24-byte nonces) |
| Library | [Monocypher](https://monocypher.org) 4.0.2, bundled in `third_party/monocypher` (audited, BSD-2-Clause or CC0) |
| QR codes | [quirc](https://github.com/dlbeer/quirc), bundled in `third_party/quirc` (ISC); images are decoded in memory and cleared after use. Pairing codes are drawn with the [QR Code generator](https://github.com/nayuki/QR-Code-generator) of Project Nayuki (`third_party/qrcodegen`, MIT) |
| Sync | X25519, keyed BLAKE2b, XChaCha20-Poly1305 (Monocypher); see *Local network sync* below |
| Random numbers | operating system generator (`QRandomGenerator::system()`) |

**Key hierarchy.** A random 256-bit data key encrypts the vault. It is itself sealed with the key
derived from the master password. Changing the master password creates a new data key as well.

**File format** (`vault.pkv`, and `.passkeep` backups):

```
magic "PASSKEEP" | format version | kind (vault/backup) | KDF id | Argon2id memory, passes, lanes | salt
| data key sealed with the password key   (authenticated with the bytes before it)
| payload sealed with the data key        (authenticated with the whole header)
```

The payload is the JSON list of entries (with, for the sync, the deleted entries as tombstones
and the sync group: its key and the devices met), padded to a multiple of 512 bytes so the file size only
gives a rough idea of the number of entries. Every byte of the file is authenticated: a modified
file is refused. The Argon2id parameters are stored in the file, so they can be raised in a later
version without breaking existing vaults, and absurd values in a forged file are refused before
any memory is allocated.

**In memory.** While the vault is unlocked, each password, note and two-factor key stays encrypted
with a random session key and is only decrypted to be shown, copied, edited or saved, or for the
moment a two-factor code is computed (the interface only receives the code, not the key). Locking wipes the keys
and empties the list. Service names and identifiers are in memory in clear while the vault is
unlocked, since they are displayed. Copies made by Qt and the QML engine (text fields, strings)
cannot all be erased: wiping is best effort, as in any application built on a garbage-collected
or implicitly shared string type.

**Biometric unlock.** Biometrics never replace the master password: they protect a copy of the
vault data key with the operating system, which only gives it back after a biometric check.

- Android: the data key is encrypted (AES-256-GCM) by a key of the Android Keystore created with
  *user authentication required* for every use, strong biometrics only (class 3: fingerprint, or
  face where the phone rates it class 3; the phone's PIN or pattern is not accepted), and
  *invalidated by biometric enrollment*: adding a fingerprint makes it unusable. The key never
  leaves the secure hardware of the phone. The prompt is the system's `BiometricPrompt`
  (`packaging/android/src/fr/passkeep/app/BiometricHelper.java`).
- Windows: Windows Hello keeps an RSA key pair (in the TPM when the PC has one) usable only after a
  Windows Hello check, which also accepts the Windows Hello PIN. Its signature of a random
  challenge is deterministic; hashed with BLAKE2b, it gives the key that seals the data key with
  XChaCha20-Poly1305 (same scheme as the Windows Hello quick unlock of KeePassXC).
- Linux: the fingerprint is checked by fprintd (system D-Bus service `net.reactivated.Fprint`;
  polkit lets the active session use the reader without a password). Linux has no service that
  releases a key only after a match, so the data key is sealed with XChaCha20-Poly1305 by a random
  *session key* kept in the user keyring of the kernel (`add_key`/`keyctl`), never written to
  disk; fprintd's answer gates its use. The session key disappears at the end of the session or
  at the next restart: the master password then opens the vault once, and a new session key is
  stored at once (without a fingerprint: the user has just proved who they are). Programs running
  in the user's session can read the session key, so on Linux the fingerprint is a convenience
  for the session, not an extra protection; at rest, the vault is protected by the master password
  only, as before.
- The protected data key is stored in `biometric.json` next to the vault. It is useless without
  the device's biometric check, is never part of a backup, and is removed when biometrics are
  turned off, when the fingerprints of the phone change, when it no longer opens the vault, or
  when the vault is deleted. A master password change creates a new data key: a biometric check
  renews the protected copy at once (or biometrics are turned off if it is cancelled).
- The master password is still needed on another device, after a change of fingerprints, and to
  open a backup.

**Local network sync.** The devices of one user form a sync group, which shares a random 256-bit
group key, stored inside each encrypted vault (never in backups).

- Pairing: the host shows a 12-character code (31 symbols, about 59 bits) valid for 3 minutes,
  also as a QR code that adds its IPv4 addresses and port. The code is the pre-shared key of one
  connection; the joining device receives the group key over it. A wrong code ends the pairing
  at once, so an attacker on the network has a single try.
- Connections (TCP, port 45833 or any free port): each side sends an ephemeral X25519 public key
  and 16 random bytes; two session keys (one per direction) come from keyed BLAKE2b-512, keyed
  by the pre-shared key (group key or pairing code), over the transcript and the X25519 secret.
  An eavesdropper learns nothing (ephemeral Diffie-Hellman), only a holder of the key completes
  the exchange, and each side proves it in a first confirmation frame before anything else is
  sent. Frames are XChaCha20-Poly1305 with a counter as nonce, so they cannot be modified,
  replayed or reordered.
- Discovery: every 5 seconds, and at once after a change, each device broadcasts a beacon on UDP
  port 45832, sealed with a key derived from the group key: device id, TCP port, name and a tag of
  its entries. Other networks' devices see random bytes. On Android, a Wi-Fi multicast lock lets
  the broadcasts through while Passkeep is open.
- Sync: both sides exchange the list of their records (entry id, time of the last change or of
  the deletion, keyed digest of the content), then send each other the entries and tombstones
  that win: the most recent change, a deletion at the same millisecond, then the greater digest,
  so that both reach the same result. Received changes are applied in one save. Deletions are
  kept 400 days.
- Nothing is synced while a vault is locked. A lost device keeps its vault protected by its
  master password; to also take the sync away from it, leave the sync on the other devices and
  pair them again (a new group key is created).
- Clocks: the most recent change wins according to the devices' clocks; keep them set
  automatically.

**Other measures.**
- Android: screenshots and screen recording are blocked, and the application thumbnail is blank
  in the recent applications (`FLAG_SECURE`). Copied passwords are flagged as sensitive, so
  Android 13 and later do not show them in the clipboard preview.
- Windows: copied passwords are excluded from the clipboard history and the cloud clipboard.
  Linux: they are marked for clipboard managers that honour `x-kde-passwordManagerHint`.
- After three wrong master passwords, the unlock button waits 5 s, then 10, 20, 40 and 60 s.
  This only slows down someone at the keyboard: a stolen file is protected by the cost of
  Argon2id and the strength of the master password.
- Only one Passkeep can open a vault at a time (lock file).
- The master password cannot be recovered. A locked vault whose password is lost can only be
  deleted (after typing `SUPPRIMER`).

## Data location

| System | Folder |
|---|---|
| Windows | `%APPDATA%\Passkeep\Passkeep` |
| Windows, portable version | `data` next to `passkeep.exe` (a `portable.txt` file next to the program enables it) |
| Linux | `~/.local/share/Passkeep/Passkeep` |
| Android | the application's private storage (included in the Android backup if it is enabled; the vault stays encrypted) |

The folder holds `vault.pkv` (the encrypted vault), `settings.ini` (preferences, no secrets),
`biometric.json` (the data key protected by Android, Windows Hello or the Linux session key, when
biometric unlock is on)
and `passkeep.lock` (except on Android). The `PASSKEEP_DATA_DIR` environment variable selects another folder.

## Building

The version is set in `CMakeLists.txt` (`project(Passkeep VERSION ...)`).

### Ubuntu 24.04 and 26.04 (Qt of the distribution)

```bash
packaging/linux/build_linux.sh --install-deps --tests   # first time: dependencies, build, tests
packaging/linux/make_deb.sh                             # build/passkeep_<version>_ubuntu24.04_amd64.deb
sudo apt install ./build/passkeep_1.6.0_ubuntu24.04_amd64.deb
```

Ubuntu 24.04 ships Qt 6.4 and Ubuntu 26.04 Qt 6.10; the same scripts work on both (and on
Debian 12 and 13), and the package name says which distribution it was built on. The package
recommends `qt6-translations-l10n` (French texts of the Qt dialogs), `qt6-gtk-platformtheme`
(native file dialogs on GNOME) and `fprintd` (fingerprint unlock; enrol a finger in the system
settings, *Users > Fingerprint Login*, or with `fprintd-enroll`).

The local network sync uses UDP port 45832 (discovery) and TCP port 45833. Ubuntu's firewall is off
by default; if `ufw` is enabled: `sudo ufw allow 45832/udp` and `sudo ufw allow 45833/tcp`.
On Windows, the installer adds a firewall rule for private networks; the portable version makes
Windows ask the first time (allow on private networks).

### Any Linux distribution: AppImage (Ubuntu 22.04 or later, x86_64)

```bash
sudo apt install podman              # once (docker works too)
packaging/linux/make_appimage.sh     # dist/Passkeep-1.6.0-x86_64.AppImage (+ .sha256)
chmod +x dist/Passkeep-1.6.0-x86_64.AppImage && ./dist/Passkeep-1.6.0-x86_64.AppImage
```

The AppImage is one file that runs without installation on Ubuntu 22.04 and later, and on other
distributions of the same age or newer (glibc 2.35 or later), under X11 or Wayland. It carries its
own Qt: the script builds in an Ubuntu 22.04 container with the official Qt binaries (6.8 LTS by
default, downloaded once with aqtinstall), then `packaging/linux/appimage_deploy.py` adds the Qt
plugins (X11, Wayland, input methods, SVG and images), the QML modules the interface imports, Qt's
French translations and the libraries Ubuntu 22.04 lacks, each with a relative `RUNPATH` (no
`LD_LIBRARY_PATH`, which would leak into the web browser Passkeep opens). The graphics drivers,
X11 and Wayland, fonts, GLib and D-Bus stay those of the system. Before compressing, the script
starts the bundled interface offscreen and checks the glibc and libstdc++ versions it needs.
Qt, the container image and the runtime are kept in `~/.cache/passkeep-appimage`.

- `--qt-version 6.11` (or an exact version such as `6.8.3`) picks another Qt;
  `--qt ~/Qt/6.8.3/gcc_64` uses a Qt from the Qt installer; `--tests` runs the tests first.
- On Ubuntu 22.04 itself, no container is needed. `--native` builds without a container
  anywhere, but the AppImage then needs the glibc of that machine (2.39 on Ubuntu 24.04).
- The runtime is the static one of the AppImage project (type2-runtime, release 20251108,
  SHA-256 checked): `libfuse2` is not needed, `fusermount3` is (package `fuse3`, present on
  Ubuntu desktops). Without FUSE: `./Passkeep-1.6.0-x86_64.AppImage --appimage-extract-and-run`.
- The data folder is the same as with the package, and the fingerprint unlock uses the fprintd
  of the system. The file dialogs are those of Qt Quick (no platform theme in the AppImage).
  For a menu entry, use an AppImage integration tool (Gear Lever, AppImageLauncher).

### Windows (Visual Studio 2022 or later, Qt 6.4 or later for MSVC — 6.8 LTS recommended, Inno Setup 6)

Windows Hello needs the C++/WinRT headers of the Windows SDK (10.0.17763 or later), installed with
the *Desktop development with C++* workload of Visual Studio; the code is built in C++20 with
MSVC and linked with `WindowsApp.lib`.

From the **x64 Native Tools Command Prompt for VS 2022**:

```bat
packaging\windows\build_windows.bat C:\Qt\6.8.3\msvc2022_64 --tests
```

The script builds with CMake (Ninja if available, else NMake), deploys Qt with `windeployqt`,
copies the Visual C++ runtime next to the program, then produces:

- `dist\Passkeep\`, a ready-to-run folder;
- `build-win\Passkeep-<version>-portable.zip`, the portable version (vault next to the program);
- `build-win\Passkeep-<version>-setup.exe`, the installer (if Inno Setup 6 is installed).

Without a Qt path, the script uses `%QTDIR%`, else the highest `C:\Qt\6.*\msvc20*_64`.

### Android (Qt 6.11 or later, from Ubuntu 24.04 or 26.04)

The application targets Android 16 (API 36) and runs on Android 9 and later. The biometric unlock
uses the `USE_BIOMETRIC` permission (granted at installation) and a Java helper in
`packaging/android/src`, compiled with the application: nothing more to install. The QR code
scanner uses Qt Multimedia and the `CAMERA` permission, asked at the first scan.

1. Build tools and JDK 21: `sudo apt install openjdk-21-jdk cmake ninja-build`
2. Qt, with the Qt online installer: in Qt 6.11 (or later), select **Desktop gcc 64-bit**,
   **Android** with at least **ARM64-v8a** (and **ARMv7** for older phones), and the additional
   library **Qt Multimedia** (camera QR code scanner).
3. Android SDK command-line tools, for example with Android Studio (`~/Android/Sdk`) or from Qt
   Creator (*Preferences → Devices → Android → Set Up SDK*). The script installs the other
   packages (NDK 27.2.12479018, `android-36` platform, build-tools 36) with `--setup-sdk`.
4. Release signing key, once:

   ```bash
   packaging/android/build_android.sh --new-key
   ```

   The key is created in `~/.android/passkeep-release.jks`. **Keep a copy of this file and of
   its password in a safe place**: every update must be signed with the same key. Otherwise the
   new version can only be installed after uninstalling the old one, which deletes the vault of
   the phone (export a backup first).

5. Build:

   ```bash
   packaging/android/build_android.sh --setup-sdk
   adb install -r build-android/dist/Passkeep-1.6.0.apk
   ```

The script finds the newest Qt for Android in `~/Qt` (or the one given:
`build_android.sh ~/Qt/6.11.3/android_arm64_v8a`). `--abis "arm64-v8a;armeabi-v7a"` limits the
processors built. Without a release key, the APK is signed with a test key.

### Tests

`-DPASSKEEP_BUILD_TESTS=ON` (or `build_linux.sh --tests`, `build_windows.bat --tests`) builds
twelve Qt Test suites, run with `ctest` (thirteen with the camera scanner):

- `tst_crypto`: Argon2id against the reference implementation, authenticated encryption, tampering;
- `tst_vaultfile`: file format, wrong password, modified header or payload, forged parameters;
- `tst_csv`: CSV parsing and the formats of the managers listed above, round trip;
- `tst_passwordtools`: generator constraints and uniformity, strength estimate;
- `tst_totp`: HOTP and TOTP against the vectors of RFC 4226 and RFC 6238 (SHA-1, SHA-256,
  SHA-512), Base32 (RFC 4648), `otpauth://` addresses, Steam Guard codes, rejected keys;
- `tst_googlemigration`: Google Authenticator exports written by an independent encoder
  (`tools/make_qr_test_images.py`): accounts, algorithms, digits, batches, HOTP and MD5,
  truncated or damaged data;
- `tst_qrreader`: QR codes in a page screenshot, dark mode, a photo of a screen (tilt,
  perspective, blur, noise, JPEG), a transparent PNG, two-pixel modules, a mirrored code; codes
  that are not keys; image files and the clipboard. The images of `tests/data` are made by
  `tools/make_qr_test_images.py`;
- `tst_qrcamera` (built with `-DPASSKEEP_QR_CAMERA=ON`, as on Android): the camera scanner fed
  with YUV frames through a `QVideoSink`;
- `tst_vault`: vault life cycle, master password change, backup and CSV import/export with
  duplicates, retry delay, clipboard clearing, two-factor keys and codes, entries without
  password, Google Authenticator import (matching, selection, one save);
- `tst_syncprotocol`: pairing codes and QR texts, sealed beacons, handshake and session keys
  (wrong key, wrong mode, low-order key), frames (tampering, replay), merge rule, state tags;
- `tst_sync`: devices synced over localhost: pairing by QR text and by code alone, automatic
  sync after a change, edit, deletion and conflicts, a third device, wrong code, leaving the
  group, backups without the sync data;
- `tst_quickunlock`: biometric unlock with a test back end: enabling, unlocking, cancel, key
  invalidated, renewal after a master password change, stale key, deleted vault, Linux session
  key;
- `tst_linuxfingerprint` (Linux): the fprintd back end against `tests/linux/mock_fprintd.py`, a
  stand-in for fprintd on a private D-Bus bus. `ctest` skips it; run it with
  `tests/linux/run_fprintd_mock_tests.sh build` (needs `dbus-daemon`, `python3-dbus`,
  `python3-gi`).

## Project layout

```
src/                  C++ back end
  crypto.*            Monocypher wrappers: Argon2id, XChaCha20-Poly1305, keyed BLAKE2b, wiping
  vaultfile.*         encrypted container (vault and backups)
  vault.*             vault life cycle, entries, import/export (exposed to QML as Vault)
  entry.*             entry structures, JSON, identifier type, search folding
  entrymodel.*        list model and sorted/filtered view
  passwordtools.*     generator and strength estimate
  totp.*              two-factor codes: HOTP/TOTP, Base32, otpauth:// addresses
  googlemigration.*   Google Authenticator exports (otpauth-migration://)
  qrreader.*          QR codes in images, on the clipboard and on the screen (QrCode)
  qrcamera.*          camera QR code scanner, Android (QrCamera)
  qrimageprovider.*   QR codes drawn for QML (image://qr/)
  sync/               local network sync: protocol, encrypted channel, merge rule,
                      discovery and sessions (Sync)
  generatorservice.*  generator for QML (Generator)
  csvio.*             CSV parsing, import and export
  secureclipboard.*   clipboard with automatic clearing (Clipboard)
  autolock.*          automatic lock (AutoLock)
  quickunlock.*       unlock method and biometric unlock (Biometrics)
  biometrics/         back ends: Android Keystore + BiometricPrompt, Windows Hello,
                      Linux fprintd + kernel keyring
  appsettings.*       preferences (Prefs)
  platform.*          version, data folder, Android window flags and safe area (App)
  fileio.*            local files and Android content:// documents
qml/                  interface (French)
resources/icons/      Material Design icons and the application icon
third_party/monocypher/
third_party/quirc/    QR code decoder
third_party/qrcodegen/   QR code generator
tests/                Qt Test suites (fakebiometrics.h: test back end; linux/: fprintd stand-in)
packaging/
  linux/              build_linux.sh, make_deb.sh, make_appimage.sh and appimage_deploy.py
                      (AppImage), desktop entry, metainfo, icons
  windows/            build_windows.bat, passkeep.iss (Inno Setup), passkeep.rc.in, passkeep.ico
  android/            build_android.sh, res/ (launcher icons, application name),
                      src/ (Java helper of the biometric unlock)
tools/make_icons.py   renders the application icon for every platform (rsvg-convert, Pillow)
tools/make_qr_test_images.py   makes the QR code images of the tests (qrcode, Pillow, NumPy)
```

## Licence

Passkeep is free software under the GNU General Public License version 3 (see `LICENSE`).
Monocypher is under the BSD-2-Clause or CC0 licence (`third_party/monocypher/LICENCE.md`), quirc
under the ISC licence (`third_party/quirc/LICENSE`), the QR Code generator of Project Nayuki under
the MIT licence (header of `third_party/qrcodegen/qrcodegen.hpp`). The
icons come from Google's Material Design icons, under the Apache License 2.0
(`resources/icons/LICENSE-material-icons.txt`).
