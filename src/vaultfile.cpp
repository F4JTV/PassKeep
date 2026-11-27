#include "vaultfile.h"

#include <QtEndian>

#include <cstring>

namespace VaultFile {

namespace {

constexpr char Magic[8] = {'P', 'A', 'S', 'S', 'K', 'E', 'E', 'P'};
constexpr int PrefixSize = 40;     // magic to salt
constexpr quint8 KdfArgon2id = 1;
constexpr int SealedKeySize = Crypto::SealOverhead + Crypto::KeySize;
static_assert(PrefixSize + SealedKeySize == HeaderSize, "header layout");

void putU16(QByteArray &out, quint16 v)
{
    char b[2];
    qToLittleEndian(v, b);
    out.append(b, 2);
}

void putU32(QByteArray &out, quint32 v)
{
    char b[4];
    qToLittleEndian(v, b);
    out.append(b, 4);
}

quint16 getU16(const char *p) { return qFromLittleEndian<quint16>(p); }
quint32 getU32(const char *p) { return qFromLittleEndian<quint32>(p); }

} // namespace

QByteArray Header::prefixBytes() const
{
    QByteArray out;
    out.reserve(PrefixSize);
    out.append(Magic, sizeof(Magic));
    putU16(out, FormatVersion);
    out.append(char(kind));
    out.append(char(KdfArgon2id));
    putU32(out, kdf.memoryKiB);
    putU32(out, kdf.iterations);
    putU32(out, kdf.lanes);
    out.append(salt);
    return out;
}

QByteArray Header::bytes() const
{
    return prefixBytes() + sealedKey;
}

Error makeHeader(Kind kind, const Crypto::KdfParams &kdf, const Crypto::SecureBuffer &password,
                 const Crypto::SecureBuffer &dataKey, Header *header)
{
    Header h;
    h.kind = kind;
    h.kdf = kdf;
    h.salt = Crypto::randomBytes(Crypto::SaltSize);
    const Crypto::SecureBuffer passwordKey = Crypto::deriveKey(password, h.salt, kdf);
    if (passwordKey.isEmpty())
        return Error::OutOfMemory;
    h.sealedKey = Crypto::seal(passwordKey, dataKey.data(), dataKey.size(), h.prefixBytes());
    *header = h;
    return Error::None;
}

Error parseHeader(const QByteArray &file, Header *header)
{
    if (file.size() < int(sizeof(Magic)) || std::memcmp(file.constData(), Magic, sizeof(Magic)) != 0)
        return Error::NotPasskeep;
    if (file.size() < 10)
        return Error::BadHeader;
    const quint16 version = getU16(file.constData() + 8);
    if (version > FormatVersion)
        return Error::UnsupportedVersion;
    if (version < 1 || file.size() < HeaderSize + Crypto::SealOverhead)
        return Error::BadHeader;
    const char *p = file.constData();
    const quint8 kind = quint8(p[10]);
    const quint8 kdfId = quint8(p[11]);
    if ((kind != quint8(Kind::Vault) && kind != quint8(Kind::Backup)) || kdfId != KdfArgon2id)
        return Error::BadHeader;
    Header h;
    h.kind = Kind(kind);
    h.kdf.memoryKiB = getU32(p + 12);
    h.kdf.iterations = getU32(p + 16);
    h.kdf.lanes = getU32(p + 20);
    if (!h.kdf.isValid())
        return Error::BadHeader;
    h.salt = file.mid(24, Crypto::SaltSize);
    h.sealedKey = file.mid(PrefixSize, SealedKeySize);
    *header = h;
    return Error::None;
}

Error unsealKey(const Header &header, const Crypto::SecureBuffer &password, Crypto::SecureBuffer *dataKey)
{
    const Crypto::SecureBuffer passwordKey = Crypto::deriveKey(password, header.salt, header.kdf);
    if (passwordKey.isEmpty())
        return Error::OutOfMemory;
    Crypto::SecureBuffer key;
    if (!Crypto::open(passwordKey, header.sealedKey, header.prefixBytes(), &key) || key.size() != Crypto::KeySize)
        return Error::WrongPassword;
    *dataKey = std::move(key);
    return Error::None;
}

QByteArray encode(const Header &header, const Crypto::SecureBuffer &dataKey, const QByteArray &json)
{
    const int bodySize = 4 + int(json.size());
    const int padded = ((bodySize + PaddingBlock - 1) / PaddingBlock) * PaddingBlock;
    Crypto::SecureBuffer plain{static_cast<std::size_t>(padded)};   // zero-filled
    qToLittleEndian(quint32(json.size()), plain.data());
    std::memcpy(plain.data() + 4, json.constData(), std::size_t(json.size()));
    const QByteArray head = header.bytes();
    return head + Crypto::seal(dataKey, plain.data(), plain.size(), head);
}

Error decodePayload(const QByteArray &file, const Header &header, const Crypto::SecureBuffer &dataKey,
                    Crypto::SecureBuffer *json)
{
    const QByteArray head = header.bytes();
    if (file.size() < HeaderSize + Crypto::SealOverhead || file.left(HeaderSize) != head)
        return Error::Corrupted;
    Crypto::SecureBuffer plain;
    if (!Crypto::open(dataKey, file.mid(HeaderSize), head, &plain) || plain.size() < 4)
        return Error::Corrupted;
    const quint32 length = qFromLittleEndian<quint32>(plain.data());
    if (length > plain.size() - 4)
        return Error::Corrupted;
    *json = Crypto::SecureBuffer(plain.data() + 4, length);
    return Error::None;
}

Error decrypt(const QByteArray &file, const Crypto::SecureBuffer &password, Header *header,
              Crypto::SecureBuffer *dataKey, Crypto::SecureBuffer *json)
{
    Header h;
    Error e = parseHeader(file, &h);
    if (e != Error::None)
        return e;
    Crypto::SecureBuffer key;
    e = unsealKey(h, password, &key);
    if (e != Error::None)
        return e;
    Crypto::SecureBuffer payload;
    e = decodePayload(file, h, key, &payload);
    if (e != Error::None)
        return e;
    *header = h;
    *dataKey = std::move(key);
    *json = std::move(payload);
    return Error::None;
}

} // namespace VaultFile
