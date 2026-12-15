# Changelog

## 1.6.0

- **Local network sync** between the devices of one user (Windows, Ubuntu, Android), directly
  over the local network, end-to-end encrypted, without server or cloud (Settings,
  *Synchronisation*).
  - Pairing once: a device shows a 12-character code and a QR code (3 minutes, one use); the
    other scans it (camera, or the screen on a computer) or types the code. A wrong code ends
    the pairing.
  - Then automatic: devices announce themselves with encrypted UDP beacons (port 45832) and sync
    over TCP (port 45833) whenever one of them has changes, as long as Passkeep is open and
    unlocked on both. *Synchroniser maintenant* (also a button of the vault list), automatic sync
    can be turned off, devices are listed with their presence and last sync.
  - Protocol: X25519 and keyed BLAKE2b with the group key (or the pairing code) as pre-shared key,
    XChaCha20-Poly1305 frames; per-entry merge, the most recent change wins, deletions kept as
    tombstones for 400 days. Each device keeps its own master password.
  - The vault keeps the tombstones and the sync group (key, devices) in its encrypted payload;
    backups leave them out. An imported entry whose id was deleted comes back as a new change.
  - The entry page follows changes received, and closes if the entry was deleted elsewhere.
  - Windows installer: firewall rule for private networks. Android: network and Wi-Fi multicast
    permissions (granted at installation).
- QR codes of Passkeep pairing are recognised by every QR reader of the application.
- Tests: `tst_syncprotocol`, `tst_sync` (devices synced over localhost).
- **AppImage** for x86_64 Linux, running on Ubuntu 22.04 and later and on other distributions
  with glibc 2.35 or later: `packaging/linux/make_appimage.sh` builds in an Ubuntu 22.04
  container (podman or docker) with the official Qt binaries (6.8 LTS by default, aqtinstall),
  `appimage_deploy.py` bundles Qt, its plugins and QML modules with relative library paths, the
  bundle is started offscreen and its glibc needs checked before compression, and the static
  AppImage runtime (no `libfuse2` needed) is pinned by SHA-256.

## 1.5.0

- **Import from Google Authenticator** (Settings, *Importer depuis Google Authenticator…*): the
  QR codes of its export (`otpauth-migration://`, Protocol Buffers payload) are read one after
  the other with the same sources as the editor (camera, screen, screenshot, image); the page
  shows which QR codes of the export are still to read.
  - Each account is matched with the vault: *attach* (entry with the same identifier and a
    service or site named like the issuer, without key), *same* (an entry already holds this
    key, whatever its name), *replace* (the entry has another key: only when ticked), *new*
    (entry without password), or *unsupported* (HOTP, MD5), with a checkbox to choose.
  - The selected accounts are imported in one save; accounts read but not imported are
    forgotten when the page is left or the vault is locked. Keys stay sealed in memory.
  - In the entry editor, an export holding a single account fills the key; a larger export
    points to the import page.
- **Entries without password**: an entry may hold a two-factor key alone (password optional
  when a key is given). Such entries are not counted as weak passwords; the entry page shows
  "Aucun mot de passe enregistré" and the list greys the password button.
- Shared `QrScanner` QML component for the editor and the import page.
- About: quirc is credited.
- Tests: `tst_googlemigration`; vault tests for the import and entries without password.

## 1.4.0

- **QR codes of two-factor setup pages**: a button next to the key field of the editor reads the
  `otpauth://` address of the code and fills the key (and, for a new entry, the service and the
  identifier).
  - Android: camera scanner (back camera, continuous close-up focus, torch), read as soon as the
    code is sharp; or a screenshot chosen in the phone's files, for a code shown on the phone.
  - Windows and Linux under X11: *Lire le QR code affiché à l'écran* reads all the screens,
    Passkeep stepping aside for the capture. Every desktop: *Coller une capture d'écran* (image
    on the clipboard, e.g. after Windows + Shift + S or Print Screen; an `otpauth://` address
    copied as text works too) and *Ouvrir une image…*.
  - Decoder: quirc (ISC licence), bundled in `third_party/quirc`. Light-on-dark, mirrored,
    tilted, blurry and transparent-background codes are read; small codes are tried at twice
    the size. Images are decoded in a worker thread and cleared after use.
  - Codes that are not two-factor keys are refused with the reason: other contents (web
    links...), HOTP keys, Google Authenticator exports (`otpauth-migration://`, imported from
    1.5.0).
- Build: `PASSKEEP_QR_CAMERA` option (Qt Multimedia), on by default on Android only; the Android
  script checks that Qt Multimedia is installed and the APK asks for the `CAMERA` permission at
  the first scan. The Windows script deploys the QML of the built module only.
- Tests: `tst_qrreader` (images of `tests/data`, made by `tools/make_qr_test_images.py`) and
  `tst_qrcamera` (camera scanner fed with YUV frames).

## 1.3.0

- **Two-factor codes (TOTP, RFC 6238)**: each entry can hold the key a site gives when two-factor
  authentication is switched on, as a Base32 key or an `otpauth://totp/` address (SHA-1, SHA-256
  or SHA-512, 6 to 8 digits, any period; Steam Guard codes with `encoder=steam` or `steam://`).
  - Entry page: the current code, the seconds left and a bar that empties; a tap or the copy
    button copies the code, cleared from the clipboard like a password.
  - List: a button copies the code of the entries that have a key.
  - Editor: the code of the key being typed is shown at once, to confirm the activation on the
    site; a pasted `otpauth://` address fills the service and the identifier of a new entry.
    Unusable keys are refused with the reason (characters outside Base32, key too short, HOTP,
    unknown algorithm...).
  - The key is sealed in memory with the session key, like the passwords and the notes, and is
    stored in the vault and in the encrypted backups as a canonical `otpauth://` address (new
    optional `totp` field of the entries; the payload format is unchanged, so a vault or a
    backup of 1.3.0 still opens in 1.2.0, which ignores the keys and drops them if it saves).
  - CSV: two-factor keys are read from Bitwarden (`login_totp`), KeePassXC (`TOTP`), 1Password
    (`OTPAuth`), Proton Pass and LastPass (`totp`) and Dashlane (`otpSecret`, `otpUrl`) files; a
    value that is not a usable key is kept in the notes. The export adds a `totp` column.
- Tests: `tst_totp` (RFC 4226 and RFC 6238 vectors, Base32, addresses, Steam), two-factor cases
  in `tst_vault` and `tst_csv`.

## 1.2.0

- **Fingerprint unlock on Linux**, with the fingerprint readers handled by fprintd (system D-Bus
  service `net.reactivated.Fprint`), chosen in *Paramètres > Déverrouillage du coffre* as on
  Android and Windows.
  - Linux has no service that releases a key after a fingerprint match. The vault data key is
    therefore sealed with a random session key kept in the kernel keyring of the user (never on
    disk); fprintd's answer gates its use. After a restart of the computer, the master password
    opens the vault once and a new session key is stored without a fingerprint, then the finger
    is enough until the end of the session.
  - The prompt is drawn by Passkeep (instruction, retries, three attempts, cancel).
  - The `.deb` packages recommend `fprintd`.
- Tests: `tst_linuxfingerprint`, run by `tests/linux/run_fprintd_mock_tests.sh` against a stand-in
  for fprintd on a private D-Bus bus; session-key scenario in `tst_quickunlock`.

## 1.1.0

- **Biometric unlock** on Android (fingerprint, or face on phones where face unlock is a strong
  biometric) and Windows (Windows Hello: face, fingerprint or Windows Hello PIN), chosen in
  *Paramètres > Déverrouillage du coffre*: master password, or biometrics.
  - The vault data key is protected by the system: an Android Keystore key that needs a strong
    biometric for each use and is invalidated when a fingerprint is added, or a Windows Hello key
    pair (TPM when the PC has one) whose signature of a random challenge gives the encryption key.
  - The master password always remains accepted. Biometrics are switched back to the master
    password when the phone's fingerprints change, when the protected key no longer opens the
    vault, or when the vault is deleted.
  - After a master password change, a biometric check renews the protected key at once.
  - The biometric prompt opens by itself when Passkeep starts and when the phone brings it back
    from the background; after a lock in front of the user, a button opens it.
- Toast messages no longer block the buttons under them.
- MSVC builds read the sources as UTF-8 (`/utf-8`).

## 1.0.0

First version.

- Vault protected by a master password: Argon2id (64 MiB, 3 passes) and XChaCha20-Poly1305
  (Monocypher 4.0.2); passwords and notes stay encrypted in memory until they are shown or copied.
- Entries: service, identifier (email address or user name), password, web address, notes;
  accent-insensitive search; weak and reused passwords flagged.
- Password generator: length, lower case, upper case, digits, special characters, minimum counts,
  excluded and ambiguous characters.
- Encrypted backup export and import; CSV import (Bitwarden, KeePass/KeePassXC, Chrome, Edge,
  Firefox, LastPass, 1Password, Dashlane, Proton Pass, spreadsheets) and export, with the choice
  of what to do with duplicates.
- Automatic lock after inactivity or in the background, clipboard cleared after a delay,
  master password change.
- Packages: Windows installer and portable version, Ubuntu 24.04 and 26.04 `.deb`, Android APK.
