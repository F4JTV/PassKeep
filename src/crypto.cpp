#include "crypto.h"

#include "monocypher.h"

#include <QRandomGenerator>

#include <cstdlib>
#include <cstring>
#include <new>

namespace Crypto {

// --- SecureBuffer ------------------------------------------------------------------------------

SecureBuffer::SecureBuffer(std::size_t size)
    : m_data(size ? new uint8_t[size]() : nullptr)
    , m_size(size)
{
}

SecureBuffer::SecureBuffer(const void *data, std::size_t size)
    : SecureBuffer(size)
{
    if (size)
        std::memcpy(m_data.get(), data, size);
}

SecureBuffer::~SecureBuffer()
{
    clear();
}

SecureBuffer::SecureBuffer(SecureBuffer &&other) noexcept
    : m_data(std::move(other.m_data))
    , m_size(other.m_size)
{
    other.m_size = 0;
}

SecureBuffer &SecureBuffer::operator=(SecureBuffer &&other) noexcept
{
    if (this != &other) {
        clear();
        m_data = std::move(other.m_data);
        m_size = other.m_size;
        other.m_size = 0;
    }
    return *this;
}

void SecureBuffer::clear()
{
    if (m_data && m_size)
        crypto_wipe(m_data.get(), m_size);
    m_data.reset();
    m_size = 0;
}

SecureBuffer SecureBuffer::clone() const
{
    return SecureBuffer(m_data.get(), m_size);
}

// --- Parameters ---------------------------------------------------------------------------------

bool KdfParams::isValid() const
{
    // Bounds for files read from disk: a forged header must not make the application allocate
    // gigabytes or loop for minutes.
    return memoryKiB >= 8 * 1024 && memoryKiB <= 1024 * 1024
        && iterations >= 1 && iterations <= 64
        && lanes >= 1 && lanes <= 16
        && memoryKiB >= 8 * lanes;
}

// --- Random -------------------------------------------------------------------------------------

void randomBytes(void *buffer, std::size_t size)
{
    auto *out = static_cast<uint8_t *>(buffer);
    QRandomGenerator *rng = QRandomGenerator::system();
    while (size > 0) {
        quint32 word = rng->generate();
        const std::size_t n = size < sizeof(word) ? size : sizeof(word);
        std::memcpy(out, &word, n);
        crypto_wipe(&word, sizeof(word));
        out += n;
        size -= n;
    }
}

QByteArray randomBytes(int size)
{
    QByteArray bytes(size, Qt::Uninitialized);
    randomBytes(bytes.data(), std::size_t(size));
    return bytes;
}

SecureBuffer randomKey()
{
    SecureBuffer key(KeySize);
    randomBytes(key.data(), key.size());
    return key;
}

// --- Key derivation -----------------------------------------------------------------------------

SecureBuffer deriveKey(const SecureBuffer &password, const QByteArray &salt, const KdfParams &params)
{
    if (!params.isValid() || salt.size() != SaltSize)
        return {};
    // Argon2 blocks are 1 KiB.
    void *workArea = std::malloc(std::size_t(params.memoryKiB) * 1024);
    if (!workArea)
        return {};
    SecureBuffer key(KeySize);
    crypto_argon2_config config;
    config.algorithm = CRYPTO_ARGON2_ID;
    config.nb_blocks = params.memoryKiB;
    config.nb_passes = params.iterations;
    config.nb_lanes = params.lanes;
    crypto_argon2_inputs inputs;
    static const uint8_t empty = 0;
    inputs.pass = password.isEmpty() ? &empty : password.data();
    inputs.pass_size = uint32_t(password.size());
    inputs.salt = reinterpret_cast<const uint8_t *>(salt.constData());
    inputs.salt_size = uint32_t(salt.size());
    crypto_argon2(key.data(), KeySize, workArea, config, inputs, crypto_argon2_no_extras);
    // The work area holds values derived from the password.
    crypto_wipe(workArea, std::size_t(params.memoryKiB) * 1024);
    std::free(workArea);
    return key;
}

// --- Authenticated encryption ------------------------------------------------------------------

QByteArray seal(const SecureBuffer &key, const uint8_t *plain, std::size_t size, const QByteArray &ad)
{
    Q_ASSERT(key.size() == KeySize);
    QByteArray out(int(SealOverhead + size), Qt::Uninitialized);
    auto *nonce = reinterpret_cast<uint8_t *>(out.data());
    uint8_t *mac = nonce + NonceSize;
    uint8_t *cipher = mac + MacSize;
    randomBytes(nonce, NonceSize);
    crypto_aead_lock(cipher, mac, key.data(), nonce,
                     reinterpret_cast<const uint8_t *>(ad.constData()), std::size_t(ad.size()),
                     plain, size);
    return out;
}

QByteArray seal(const SecureBuffer &key, const QByteArray &plain, const QByteArray &ad)
{
    return seal(key, reinterpret_cast<const uint8_t *>(plain.constData()), std::size_t(plain.size()), ad);
}

bool open(const SecureBuffer &key, const QByteArray &sealed, const QByteArray &ad, SecureBuffer *plain)
{
    *plain = SecureBuffer();
    if (key.size() != KeySize || sealed.size() < SealOverhead)
        return false;
    const auto *nonce = reinterpret_cast<const uint8_t *>(sealed.constData());
    const uint8_t *mac = nonce + NonceSize;
    const uint8_t *cipher = mac + MacSize;
    const std::size_t size = std::size_t(sealed.size() - SealOverhead);
    SecureBuffer out(size);
    // crypto_aead_unlock accepts a null output pointer only when size is 0.
    uint8_t dummy = 0;
    const int rc = crypto_aead_unlock(size ? out.data() : &dummy, mac, key.data(), nonce,
                                      reinterpret_cast<const uint8_t *>(ad.constData()), std::size_t(ad.size()),
                                      cipher, size);
    if (rc != 0)
        return false;
    *plain = std::move(out);
    return true;
}

QByteArray fingerprint(const SecureBuffer &key, const QByteArray &data)
{
    QByteArray hash(16, Qt::Uninitialized);
    crypto_blake2b_keyed(reinterpret_cast<uint8_t *>(hash.data()), std::size_t(hash.size()),
                         key.data(), key.size(),
                         reinterpret_cast<const uint8_t *>(data.constData()), std::size_t(data.size()));
    return hash;
}

// --- Wiping -------------------------------------------------------------------------------------

void wipe(void *data, std::size_t size)
{
    if (data && size)
        crypto_wipe(data, size);
}

void wipe(QByteArray &bytes)
{
    if (!bytes.isEmpty() && !bytes.isDetached()) {
        // Shared with another QByteArray: erasing would only touch a fresh copy.
        bytes.clear();
        return;
    }
    if (!bytes.isEmpty())
        crypto_wipe(bytes.data(), std::size_t(bytes.size()));
    bytes.clear();
}

void wipe(QString &text)
{
    if (!text.isEmpty() && text.isDetached())
        crypto_wipe(text.data(), std::size_t(text.size()) * sizeof(QChar));
    text.clear();
}

SecureBuffer utf8(const QString &text)
{
    QByteArray bytes = text.toUtf8();
    SecureBuffer out(bytes.constData(), std::size_t(bytes.size()));
    wipe(bytes);
    return out;
}

} // namespace Crypto
