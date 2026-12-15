# Passkeep

Passkeep is a password manager for Windows, Linux and Android, written in C++ with Qt 6 and QML.
It keeps pairs of identifiers (an email address or a user name) and passwords in a vault protected
by a single master password. The interface is in French.

## Features

- **Encrypted vault**: nothing is stored in clear. The whole vault (services, identifiers,
  passwords, addresses and notes) is encrypted with XChaCha20-Poly1305 and a key derived from the
  master password by Argon2id.
- **Entries**: service or site name, identifier (email address, checked, or user name), password,
  web address and notes. Search ignores case and accents.
- **Password generator** with constraints: length (4 to 128), lower case, upper case, digits,
  special characters (editable set), minimum number of digits and of special characters, ambiguous
  characters (`I l 1 | O 0 o` and quotes) and any other characters excluded. The entropy of the
  settings is shown.
- **Audit**: weak and reused passwords are flagged and can be listed.
- **Backup**: encrypted export and import (`.passkeep`) with a password of your choice. A vault
  file can also be imported with its own master password.
- **Transfer**: CSV import from Bitwarden, KeePass/KeePassXC, Chrome, Edge, Brave, Firefox,
  LastPass, 1Password, Dashlane, Proton Pass and spreadsheets (comma or semicolon, UTF-8 or
  Windows-1252); CSV export (`name,url,username,password,notes`, read by most managers), after a
  warning that the file is not encrypted.
- **Duplicates** on import (same service and same identifier): keep the vault's version, take the
  file's, or keep both.
- **Automatic lock** after 1 to 60 minutes without activity, and optionally as soon as the
  application goes to the background (Android) or its window is minimised.
- **Clipboard**: a copied password or identifier is removed after 10 seconds to 5 minutes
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
| Random numbers | operating system generator (`QRandomGenerator::system()`) |

**Key hierarchy.** A random 256-bit data key encrypts the vault. It is itself sealed with the key
derived from the master password. Changing the master password creates a new data key as well.

**File format** (`vault.pkv`, and `.passkeep` backups):

```
magic "PASSKEEP" | format version | kind (vault/backup) | KDF id | Argon2id memory, passes, lanes | salt
| data key sealed with the password key   (authenticated with the bytes before it)
| payload sealed with the data key        (authenticated with the whole header)
```

The payload is the JSON list of entries, padded to a multiple of 512 bytes so the file size only
gives a rough idea of the number of entries. Every byte of the file is authenticated: a modified
file is refused. The Argon2id parameters are stored in the file, so they can be raised in a later
version without breaking existing vaults, and absurd values in a forged file are refused before
any memory is allocated.

**In memory.** While the vault is unlocked, each password and note stays encrypted with a random
session key and is only decrypted to be shown, copied, edited or saved. Locking wipes the keys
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
sudo apt install ./build/passkeep_1.2.0_ubuntu24.04_amd64.deb
```

Ubuntu 24.04 ships Qt 6.4 and Ubuntu 26.04 Qt 6.10; the same scripts work on both (and on
Debian 12 and 13), and the package name says which distribution it was built on. The package
recommends `qt6-translations-l10n` (French texts of the Qt dialogs), `qt6-gtk-platformtheme`
(native file dialogs on GNOME) and `fprintd` (fingerprint unlock; enrol a finger in the system
settings, *Users > Fingerprint Login*, or with `fprintd-enroll`).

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
`packaging/android/src`, compiled with the application: nothing more to install.

1. Build tools and JDK 21: `sudo apt install openjdk-21-jdk cmake ninja-build`
2. Qt, with the Qt online installer: in Qt 6.11 (or later), select **Desktop gcc 64-bit** and
   **Android** with at least **ARM64-v8a** (and **ARMv7** for older phones).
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
   adb install -r build-android/dist/Passkeep-1.2.0.apk
   ```

The script finds the newest Qt for Android in `~/Qt` (or the one given:
`build_android.sh ~/Qt/6.11.3/android_arm64_v8a`). `--abis "arm64-v8a;armeabi-v7a"` limits the
processors built. Without a release key, the APK is signed with a test key.

### Tests

`-DPASSKEEP_BUILD_TESTS=ON` (or `build_linux.sh --tests`, `build_windows.bat --tests`) builds
seven Qt Test suites, run with `ctest`:

- `tst_crypto`: Argon2id against the reference implementation, authenticated encryption, tampering;
- `tst_vaultfile`: file format, wrong password, modified header or payload, forged parameters;
- `tst_csv`: CSV parsing and the formats of the managers listed above, round trip;
- `tst_passwordtools`: generator constraints and uniformity, strength estimate;
- `tst_vault`: vault life cycle, master password change, backup and CSV import/export with
  duplicates, retry delay, clipboard clearing;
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
tests/                Qt Test suites (fakebiometrics.h: test back end; linux/: fprintd stand-in)
packaging/
  linux/              build_linux.sh, make_deb.sh, desktop entry, metainfo, icons
  windows/            build_windows.bat, passkeep.iss (Inno Setup), passkeep.rc.in, passkeep.ico
  android/            build_android.sh, res/ (launcher icons, application name),
                      src/ (Java helper of the biometric unlock)
tools/make_icons.py   renders the application icon for every platform (rsvg-convert, Pillow)
```

## Licence

Passkeep is free software under the GNU General Public License version 3 (see `LICENSE`).
Monocypher is under the BSD-2-Clause or CC0 licence (`third_party/monocypher/LICENCE.md`). The
icons come from Google's Material Design icons, under the Apache License 2.0
(`resources/icons/LICENSE-material-icons.txt`).
