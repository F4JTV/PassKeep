// Encrypted container used for the vault and for backups.
//
// Layout (integers little-endian):
//   offset  size  field
//        0     8  magic "PASSKEEP"
//        8     2  format version (1)
//       10     1  kind: 1 = vault, 2 = backup
//       11     1  key derivation function: 1 = Argon2id
//       12     4  Argon2id memory, in KiB
//       16     4  Argon2id iterations
//       20     4  Argon2id lanes
//       24    16  salt
//       40    72  data key sealed with the password key: nonce (24) | MAC (16) | key (32),
//                 authenticated with bytes 0-39
//      112   ...  payload sealed with the data key: nonce (24) | MAC (16) | ciphertext,
//                 authenticated with bytes 0-111
//
// Password key = Argon2id(password, salt). The data key is random; changing the password only
// re-seals it. The payload is: JSON length (4 bytes) | UTF-8 JSON | zero padding to a multiple
// of 512 bytes, so the file size only gives a rough idea of the number of entries.
#pragma once

#include "crypto.h"

#include <QByteArray>

namespace VaultFile {

enum class Kind : quint8 { Vault = 1, Backup = 2 };

enum class Error {
    None,
    NotPasskeep,        // no magic: not a Passkeep file
    UnsupportedVersion, // made by a newer version
    BadHeader,          // truncated header or unacceptable parameters
    WrongPassword,      // the data key cannot be unsealed
    Corrupted,          // the payload does not authenticate or is malformed
    OutOfMemory         // the key derivation memory could not be allocated
};

constexpr int FormatVersion = 1;
constexpr int HeaderSize = 112;
constexpr int PaddingBlock = 512;

struct Header
{
    Kind kind = Kind::Vault;
    Crypto::KdfParams kdf;
    QByteArray salt;        // SaltSize bytes
    QByteArray sealedKey;   // SealOverhead + KeySize bytes

    // Bytes 0-39 (authenticated with the sealed key) and 0-111 (with the payload).
    QByteArray prefixBytes() const;
    QByteArray bytes() const;
};

// Creates a header for a new data key: new salt, key derived from the password and sealed.
// Returns Error::OutOfMemory if the key derivation failed.
Error makeHeader(Kind kind, const Crypto::KdfParams &kdf, const Crypto::SecureBuffer &password,
                 const Crypto::SecureBuffer &dataKey, Header *header);

// Reads the plain header of a file.
Error parseHeader(const QByteArray &file, Header *header);

// Derives the password key and unseals the data key.
Error unsealKey(const Header &header, const Crypto::SecureBuffer &password, Crypto::SecureBuffer *dataKey);

// Complete file from a header and a JSON payload.
QByteArray encode(const Header &header, const Crypto::SecureBuffer &dataKey, const QByteArray &json);

// Decrypts the payload and returns the JSON (in a buffer wiped after use).
Error decodePayload(const QByteArray &file, const Header &header, const Crypto::SecureBuffer &dataKey,
                    Crypto::SecureBuffer *json);

// All in one: header, key derivation, payload.
Error decrypt(const QByteArray &file, const Crypto::SecureBuffer &password, Header *header,
              Crypto::SecureBuffer *dataKey, Crypto::SecureBuffer *json);

} // namespace VaultFile
