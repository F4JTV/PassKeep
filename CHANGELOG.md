# Changelog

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
