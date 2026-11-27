// Cryptographic primitives used by Passkeep, built on Monocypher:
//   - Argon2id to derive a key from a password,
//   - XChaCha20-Poly1305 for authenticated encryption,
//   - keyed BLAKE2b for fingerprints that never reveal the data they identify.
// Random bytes come from the operating system (QRandomGenerator::system()).
#pragma once

#include <QByteArray>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace Crypto {

constexpr int KeySize = 32;
constexpr int NonceSize = 24;
constexpr int MacSize = 16;
constexpr int SaltSize = 16;
// A sealed buffer is nonce || MAC || ciphertext.
constexpr int SealOverhead = NonceSize + MacSize;

// Byte buffer for keys and other secrets: not copyable, wiped when destroyed or reset.
class SecureBuffer
{
public:
    SecureBuffer() = default;
    explicit SecureBuffer(std::size_t size);
    SecureBuffer(const void *data, std::size_t size);
    ~SecureBuffer();
    SecureBuffer(SecureBuffer &&other) noexcept;
    SecureBuffer &operator=(SecureBuffer &&other) noexcept;
    SecureBuffer(const SecureBuffer &) = delete;
    SecureBuffer &operator=(const SecureBuffer &) = delete;

    uint8_t *data() { return m_data.get(); }
    const uint8_t *data() const { return m_data.get(); }
    std::size_t size() const { return m_size; }
    bool isEmpty() const { return m_size == 0; }
    void clear();
    SecureBuffer clone() const;

private:
    std::unique_ptr<uint8_t[]> m_data;
    std::size_t m_size = 0;
};

// Argon2id cost. The values are stored in every file, so they can be raised later without
// breaking older files.
struct KdfParams
{
    quint32 memoryKiB = 64 * 1024; // 64 MiB
    quint32 iterations = 3;
    quint32 lanes = 1;

    bool isValid() const;            // within the limits accepted when reading a file
    static KdfParams defaults() { return {}; }
};

// Fills buffer with bytes from the operating system's secure random generator.
void randomBytes(void *buffer, std::size_t size);
QByteArray randomBytes(int size);
SecureBuffer randomKey();

// Argon2id(password, salt) -> 32-byte key. Returns an empty buffer if the work memory cannot be
// allocated or the parameters are invalid. Takes a fraction of a second: never call it from the
// GUI thread.
SecureBuffer deriveKey(const SecureBuffer &password, const QByteArray &salt, const KdfParams &params);

// XChaCha20-Poly1305 with a random nonce. The associated data is authenticated, not encrypted.
QByteArray seal(const SecureBuffer &key, const uint8_t *plain, std::size_t size, const QByteArray &ad = {});
QByteArray seal(const SecureBuffer &key, const QByteArray &plain, const QByteArray &ad = {});
// Returns false (and leaves *plain empty) if the key is wrong or the data was modified.
bool open(const SecureBuffer &key, const QByteArray &sealed, const QByteArray &ad, SecureBuffer *plain);

// 16-byte keyed BLAKE2b of data: equal inputs give equal fingerprints under the same key.
QByteArray fingerprint(const SecureBuffer &key, const QByteArray &data);

// Erases memory (cannot be optimised away).
void wipe(void *data, std::size_t size);
// Erases the bytes of a QByteArray that is not shared, then empties it.
void wipe(QByteArray &bytes);
// Same for a QString (best effort: copies made elsewhere are not reached).
void wipe(QString &text);

// UTF-8 encoding of a QString in a buffer that is wiped after use.
SecureBuffer utf8(const QString &text);

} // namespace Crypto
