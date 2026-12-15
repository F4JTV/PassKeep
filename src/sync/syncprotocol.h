// Local network sync: the cryptography and the messages, without any network code.
//
// Devices of one sync group share a random 32-byte group key, given once by pairing. From it
// come three keys: the pre-shared key of the connections, the key of the discovery beacons and
// the key of the entry digests.
//
// Connection (TCP), the same for pairing and for sync:
//   - each side sends a hello: "PKSY", version, mode, ephemeral X25519 public key, 16 random bytes;
//   - both derive two session keys (one per direction) with keyed BLAKE2b-512, keyed by the
//     pre-shared key (group key, or pairing code), over the transcript and the X25519 secret:
//     an eavesdropper learns nothing (ephemeral Diffie-Hellman), and only a holder of the
//     pre-shared key completes the exchange;
//   - then frames: 4-byte big-endian length, then XChaCha20-Poly1305 of a JSON message, with a
//     counter as nonce. The first frame of each side proves it has the key; a wrong key fails there.
//
// Discovery (UDP broadcast, port 45832): beacons sealed with the beacon key, holding the device
// id, its TCP port, a tag of its state (records) and its name. Strangers see random bytes.
//
// Pairing: the host shows a 12-character code (60 bits), also as a QR code with its addresses.
// The code is the pre-shared key of a single connection, after which the host closes pairing.
#pragma once

#include "crypto.h"
#include "syncmerge.h"

#include <QByteArray>
#include <QJsonArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace SyncProtocol {

constexpr quint16 DiscoveryPort = 45832;
constexpr quint8 Version = 1;
constexpr int DeviceIdSize = 16;
constexpr int StateTagSize = 8;
constexpr int HelloSize = 4 + 1 + 1 + 32 + 16;
constexpr int MaxFrameSize = 16 * 1024 * 1024;

enum class Mode : quint8 { Pair = 1, Sync = 2 };

// --- Keys --------------------------------------------------------------------------------------

// 32-byte keyed BLAKE2b of a label: one key per use of the group key.
Crypto::SecureBuffer derive(const Crypto::SecureBuffer &key, const char *label);
Crypto::SecureBuffer connectionKey(const Crypto::SecureBuffer &groupKey);
Crypto::SecureBuffer beaconKey(const Crypto::SecureBuffer &groupKey);
Crypto::SecureBuffer digestKey(const Crypto::SecureBuffer &groupKey);

// --- Pairing codes -----------------------------------------------------------------------------

QString newPairingCode();
// Upper case, without spaces and dashes; "" if it is not a valid code.
QString normalizeCode(const QString &text);
// XXXX-XXXX-XXXX
QString formatCode(const QString &code);
Crypto::SecureBuffer pairingKey(const QString &code);
Crypto::SecureBuffer pairingBeaconKey(const QString &code);

// QR code of the host: passkeep-pair:1:<code>:<port>:<address,address>
QString pairingText(const QString &code, quint16 port, const QStringList &addresses);
// Reads a QR text or a typed code; addresses and port are empty when only the code was typed.
bool parsePairingText(const QString &text, QString *code, QStringList *addresses, quint16 *port);

// --- Beacons -----------------------------------------------------------------------------------

enum class BeaconType : quint8 { Member = 1, PairingOffer = 2 };

struct Beacon
{
    BeaconType type = BeaconType::Member;
    QByteArray device;      // DeviceIdSize bytes
    quint16 port = 0;       // TCP port of the sender
    QByteArray state;       // StateTagSize bytes (Member)
    QString name;           // at most 64 bytes of UTF-8
};

QByteArray encodeBeacon(const Beacon &beacon, const Crypto::SecureBuffer &key);
bool decodeBeacon(const QByteArray &datagram, const Crypto::SecureBuffer &key, Beacon *beacon);

// --- Records -----------------------------------------------------------------------------------

// Tag of a set of records: equal on two devices that hold the same entries and tombstones.
QByteArray stateTag(QVector<SyncMerge::Record> records, const Crypto::SecureBuffer &key);
// Ids whose local record wins over the peer's, or that the peer does not have.
QStringList idsToSend(const QVector<SyncMerge::Record> &local, const QVector<SyncMerge::Record> &remote);

// Records as JSON for the manifest message, and back.
QJsonArray recordsToJson(const QVector<SyncMerge::Record> &records);
QVector<SyncMerge::Record> recordsFromJson(const QJsonArray &array);

// --- Connection --------------------------------------------------------------------------------

struct Handshake
{
    Crypto::SecureBuffer secret;    // ephemeral X25519 secret key
    QByteArray publicKey;           // 32 bytes
    QByteArray random;              // 16 bytes

    static Handshake create();
};

QByteArray hello(Mode mode, const Handshake &handshake);
bool parseHello(const QByteArray &data, Mode *mode, QByteArray *publicKey, QByteArray *random);

struct SessionKeys
{
    Crypto::SecureBuffer send;
    Crypto::SecureBuffer receive;
};

// False if the peer's key is unusable (low-order point).
bool sessionKeys(const Crypto::SecureBuffer &psk, Mode mode, bool initiator, const Handshake &mine,
                 const QByteArray &theirPublic, const QByteArray &theirRandom, SessionKeys *keys);

// Ciphertext || MAC of a frame; counter: number of frames already sent with this key.
QByteArray sealFrame(const Crypto::SecureBuffer &key, quint64 counter, const QByteArray &plain);
bool openFrame(const Crypto::SecureBuffer &key, quint64 counter, const QByteArray &frame, QByteArray *plain);

} // namespace SyncProtocol
