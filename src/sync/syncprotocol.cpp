#include "syncprotocol.h"

#include "monocypher.h"

#include <QHostAddress>
#include <QJsonObject>
#include <QtEndian>

#include <algorithm>
#include <cstring>

using Crypto::SecureBuffer;

namespace SyncProtocol {

namespace {

constexpr char Magic[4] = {'P', 'K', 'S', 'Y'};
constexpr char BeaconMagic[4] = {'P', 'K', 'S', 'B'};
constexpr char CodeAlphabet[] = "23456789ABCDEFGHJKMNPQRSTUVWXYZ"; // no 0, 1, I, L, O
constexpr int CodeLength = 12;
constexpr int MaxNameBytes = 64;
constexpr char PairingPrefix[] = "passkeep-pair:";

const uint8_t *bytes(const QByteArray &data)
{
    return reinterpret_cast<const uint8_t *>(data.constData());
}

void nonceFor(quint64 counter, uint8_t nonce[24])
{
    std::memset(nonce, 0, 24);
    qToLittleEndian(counter, nonce);
}

} // namespace

// --- Keys ----------------------------------------------------------------------------------------

SecureBuffer derive(const SecureBuffer &key, const char *label)
{
    SecureBuffer out(Crypto::KeySize);
    crypto_blake2b_keyed(out.data(), out.size(), key.data(), key.size(), reinterpret_cast<const uint8_t *>(label),
                         std::strlen(label));
    return out;
}

SecureBuffer connectionKey(const SecureBuffer &groupKey)
{
    return derive(groupKey, "passkeep sync connection");
}

SecureBuffer beaconKey(const SecureBuffer &groupKey)
{
    return derive(groupKey, "passkeep sync beacon");
}

SecureBuffer digestKey(const SecureBuffer &groupKey)
{
    return derive(groupKey, "passkeep sync digest");
}

// --- Pairing codes -------------------------------------------------------------------------------

QString newPairingCode()
{
    // 31 letters: rejection sampling keeps every character equally likely.
    const int alphabet = int(std::strlen(CodeAlphabet));
    QString code;
    while (code.size() < CodeLength) {
        uint8_t byte = 0;
        Crypto::randomBytes(&byte, 1);
        if (byte < 248 && int(byte % 31) < alphabet)
            code.append(QLatin1Char(CodeAlphabet[byte % 31]));
    }
    return code;
}

QString normalizeCode(const QString &text)
{
    QString code;
    for (const QChar c : text) {
        if (c.isSpace() || c == QLatin1Char('-'))
            continue;
        QChar u = c.toUpper();
        // Letters read for digits, and the reverse.
        if (u == QLatin1Char('O') || u == QLatin1Char('0'))
            return {};
        if (!std::strchr(CodeAlphabet, u.toLatin1()) || u.unicode() > 127)
            return {};
        code.append(u);
    }
    return code.size() == CodeLength ? code : QString();
}

QString formatCode(const QString &code)
{
    return code.left(4) + QLatin1Char('-') + code.mid(4, 4) + QLatin1Char('-') + code.mid(8);
}

SecureBuffer pairingKey(const QString &code)
{
    const QByteArray c = normalizeCode(code).toLatin1();
    SecureBuffer out(Crypto::KeySize);
    static const char label[] = "passkeep sync pairing";
    crypto_blake2b_keyed(out.data(), out.size(), reinterpret_cast<const uint8_t *>(label), sizeof label - 1,
                         bytes(c), size_t(c.size()));
    return out;
}

SecureBuffer pairingBeaconKey(const QString &code)
{
    return derive(pairingKey(code), "passkeep sync pairing beacon");
}

QString pairingText(const QString &code, quint16 port, const QStringList &addresses)
{
    return QString::fromLatin1(PairingPrefix) + QString::number(Version) + QLatin1Char(':') + normalizeCode(code)
           + QLatin1Char(':') + QString::number(port) + QLatin1Char(':') + addresses.join(QLatin1Char(','));
}

bool parsePairingText(const QString &text, QString *code, QStringList *addresses, quint16 *port)
{
    addresses->clear();
    *port = 0;
    const QString t = text.trimmed();
    if (!t.startsWith(QLatin1String(PairingPrefix), Qt::CaseInsensitive)) {
        *code = normalizeCode(t);
        return !code->isEmpty();
    }
    const QString rest = t.mid(int(std::strlen(PairingPrefix)));
    const QStringList parts = rest.split(QLatin1Char(':'));
    if (parts.size() < 3 || parts.at(0) != QString::number(Version))
        return false;
    *code = normalizeCode(parts.at(1));
    bool ok = false;
    const uint p = parts.at(2).toUInt(&ok);
    if (code->isEmpty() || !ok || p == 0 || p > 65535)
        return false;
    *port = quint16(p);
    if (parts.size() > 3) {
        for (const QString &a : rest.section(QLatin1Char(':'), 3).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QHostAddress address(a);
            if (address.protocol() == QAbstractSocket::IPv4Protocol)
                addresses->append(address.toString());
        }
    }
    return true;
}

// --- Beacons -------------------------------------------------------------------------------------

QByteArray encodeBeacon(const Beacon &beacon, const SecureBuffer &key)
{
    QByteArray body;
    body.append(char(beacon.type));
    body.append(beacon.device.leftJustified(DeviceIdSize, '\0', true));
    char port[2];
    qToBigEndian(beacon.port, port);
    body.append(port, 2);
    body.append(beacon.state.leftJustified(StateTagSize, '\0', true));
    QByteArray name = beacon.name.toUtf8().left(MaxNameBytes);
    body.append(char(name.size()));
    body.append(name);

    QByteArray out(BeaconMagic, 4);
    out.append(char(Version));
    const QByteArray nonce = Crypto::randomBytes(Crypto::NonceSize);
    out.append(nonce);
    QByteArray cipher(body.size(), '\0');
    uint8_t mac[16];
    // The header (magic, version, nonce) is authenticated with the body.
    crypto_aead_lock(reinterpret_cast<uint8_t *>(cipher.data()), mac, key.data(), bytes(nonce), bytes(out),
                     size_t(out.size()), bytes(body), size_t(body.size()));
    out.append(cipher);
    out.append(reinterpret_cast<const char *>(mac), 16);
    return out;
}

bool decodeBeacon(const QByteArray &datagram, const SecureBuffer &key, Beacon *beacon)
{
    const int header = 4 + 1 + Crypto::NonceSize;
    const int minBody = 1 + DeviceIdSize + 2 + StateTagSize + 1;
    if (datagram.size() < header + minBody + 16 || datagram.size() > header + minBody + MaxNameBytes + 16)
        return false;
    if (std::memcmp(datagram.constData(), BeaconMagic, 4) != 0 || quint8(datagram.at(4)) != Version)
        return false;
    const QByteArray ad = datagram.left(header);
    const QByteArray nonce = datagram.mid(5, Crypto::NonceSize);
    const QByteArray cipher = datagram.mid(header, datagram.size() - header - 16);
    const QByteArray mac = datagram.right(16);
    QByteArray body(cipher.size(), '\0');
    if (crypto_aead_unlock(reinterpret_cast<uint8_t *>(body.data()), bytes(mac), key.data(), bytes(nonce), bytes(ad),
                           size_t(ad.size()), bytes(cipher), size_t(cipher.size()))
        != 0) {
        return false;
    }
    int pos = 0;
    const quint8 type = quint8(body.at(pos++));
    if (type != quint8(BeaconType::Member) && type != quint8(BeaconType::PairingOffer))
        return false;
    beacon->type = BeaconType(type);
    beacon->device = body.mid(pos, DeviceIdSize);
    pos += DeviceIdSize;
    beacon->port = qFromBigEndian<quint16>(body.constData() + pos);
    pos += 2;
    beacon->state = body.mid(pos, StateTagSize);
    pos += StateTagSize;
    const int nameSize = quint8(body.at(pos++));
    if (pos + nameSize != body.size())
        return false;
    beacon->name = QString::fromUtf8(body.mid(pos, nameSize));
    return true;
}

// --- Records -------------------------------------------------------------------------------------

QByteArray stateTag(QVector<SyncMerge::Record> records, const SecureBuffer &key)
{
    std::sort(records.begin(), records.end(),
              [](const SyncMerge::Record &a, const SyncMerge::Record &b) { return a.id < b.id; });
    crypto_blake2b_ctx ctx;
    crypto_blake2b_keyed_init(&ctx, StateTagSize, key.data(), key.size());
    for (const SyncMerge::Record &r : records) {
        const QByteArray id = r.id.toUtf8();
        char fields[9];
        qToBigEndian(r.time, fields);
        fields[8] = r.deleted ? 1 : 0;
        crypto_blake2b_update(&ctx, bytes(id), size_t(id.size()));
        crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t *>(fields), sizeof fields);
        crypto_blake2b_update(&ctx, bytes(r.digest), size_t(r.digest.size()));
    }
    QByteArray tag(StateTagSize, '\0');
    crypto_blake2b_final(&ctx, reinterpret_cast<uint8_t *>(tag.data()));
    return tag;
}

QStringList idsToSend(const QVector<SyncMerge::Record> &local, const QVector<SyncMerge::Record> &remote)
{
    QHash<QString, const SyncMerge::Record *> theirs;
    for (const SyncMerge::Record &r : remote)
        theirs.insert(r.id, &r);
    QStringList ids;
    for (const SyncMerge::Record &mine : local) {
        const SyncMerge::Record *other = theirs.value(mine.id);
        if (!other || SyncMerge::compare(mine, *other) > 0)
            ids.append(mine.id);
    }
    return ids;
}

QJsonArray recordsToJson(const QVector<SyncMerge::Record> &records)
{
    QJsonArray array;
    for (const SyncMerge::Record &r : records) {
        array.append(QJsonArray{r.id, double(r.time), r.deleted ? 1 : 0,
                                QString::fromLatin1(r.digest.toHex())});
    }
    return array;
}

QVector<SyncMerge::Record> recordsFromJson(const QJsonArray &array)
{
    QVector<SyncMerge::Record> records;
    records.reserve(array.size());
    for (const QJsonValue &value : array) {
        const QJsonArray a = value.toArray();
        if (a.size() != 4 || a.at(0).toString().isEmpty())
            continue;
        records.append({a.at(0).toString(), qint64(a.at(1).toDouble()), a.at(2).toInt() != 0,
                        QByteArray::fromHex(a.at(3).toString().toLatin1())});
    }
    return records;
}

// --- Connection ----------------------------------------------------------------------------------

Handshake Handshake::create()
{
    Handshake h;
    h.secret = Crypto::randomKey();
    h.publicKey = QByteArray(32, '\0');
    crypto_x25519_public_key(reinterpret_cast<uint8_t *>(h.publicKey.data()), h.secret.data());
    h.random = Crypto::randomBytes(16);
    return h;
}

QByteArray hello(Mode mode, const Handshake &handshake)
{
    QByteArray out(Magic, 4);
    out.append(char(Version));
    out.append(char(mode));
    out.append(handshake.publicKey);
    out.append(handshake.random);
    return out;
}

bool parseHello(const QByteArray &data, Mode *mode, QByteArray *publicKey, QByteArray *random)
{
    if (data.size() != HelloSize || std::memcmp(data.constData(), Magic, 4) != 0 || quint8(data.at(4)) != Version)
        return false;
    const quint8 m = quint8(data.at(5));
    if (m != quint8(Mode::Pair) && m != quint8(Mode::Sync))
        return false;
    *mode = Mode(m);
    *publicKey = data.mid(6, 32);
    *random = data.mid(38, 16);
    return true;
}

bool sessionKeys(const SecureBuffer &psk, Mode mode, bool initiator, const Handshake &mine,
                 const QByteArray &theirPublic, const QByteArray &theirRandom, SessionKeys *keys)
{
    if (theirPublic.size() != 32 || theirRandom.size() != 16 || psk.size() != std::size_t(Crypto::KeySize))
        return false;
    SecureBuffer shared(32);
    crypto_x25519(shared.data(), mine.secret.data(), bytes(theirPublic));
    static const uint8_t zero[32] = {};
    if (crypto_verify32(shared.data(), zero) == 0)
        return false;

    const QByteArray &initiatorPublic = initiator ? mine.publicKey : theirPublic;
    const QByteArray &responderPublic = initiator ? theirPublic : mine.publicKey;
    const QByteArray &initiatorRandom = initiator ? mine.random : theirRandom;
    const QByteArray &responderRandom = initiator ? theirRandom : mine.random;
    static const char label[] = "passkeep sync v1";
    const uint8_t modeByte = uint8_t(mode);

    uint8_t out[64];
    crypto_blake2b_ctx ctx;
    crypto_blake2b_keyed_init(&ctx, 64, psk.data(), psk.size());
    crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t *>(label), sizeof label - 1);
    crypto_blake2b_update(&ctx, &modeByte, 1);
    crypto_blake2b_update(&ctx, bytes(initiatorPublic), 32);
    crypto_blake2b_update(&ctx, bytes(responderPublic), 32);
    crypto_blake2b_update(&ctx, bytes(initiatorRandom), 16);
    crypto_blake2b_update(&ctx, bytes(responderRandom), 16);
    crypto_blake2b_update(&ctx, shared.data(), shared.size());
    crypto_blake2b_final(&ctx, out);

    SecureBuffer toResponder(out, 32), toInitiator(out + 32, 32);
    crypto_wipe(out, sizeof out);
    keys->send = initiator ? std::move(toResponder) : std::move(toInitiator);
    keys->receive = initiator ? std::move(toInitiator) : std::move(toResponder);
    return true;
}

QByteArray sealFrame(const SecureBuffer &key, quint64 counter, const QByteArray &plain)
{
    uint8_t nonce[24];
    nonceFor(counter, nonce);
    QByteArray out(plain.size() + 16, '\0');
    crypto_aead_lock(reinterpret_cast<uint8_t *>(out.data()), reinterpret_cast<uint8_t *>(out.data()) + plain.size(),
                     key.data(), nonce, nullptr, 0, bytes(plain), size_t(plain.size()));
    return out;
}

bool openFrame(const SecureBuffer &key, quint64 counter, const QByteArray &frame, QByteArray *plain)
{
    if (frame.size() < 16)
        return false;
    uint8_t nonce[24];
    nonceFor(counter, nonce);
    const int size = int(frame.size()) - 16;
    QByteArray out(size, '\0');
    if (crypto_aead_unlock(reinterpret_cast<uint8_t *>(out.data()), bytes(frame) + size, key.data(), nonce, nullptr, 0,
                           bytes(frame), size_t(size))
        != 0) {
        return false;
    }
    *plain = out;
    return true;
}

} // namespace SyncProtocol
