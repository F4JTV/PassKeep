# Changelog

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
