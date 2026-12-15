// Local network sync between the devices of one user (see syncprotocol.h for the cryptography).
//
// While the vault is unlocked and belongs to a sync group, the service:
//   - listens on TCP (port 45833, or any free port) and on UDP 45832 for beacons;
//   - announces itself every 5 seconds, and at once after a change, with an encrypted beacon
//     carrying a tag of its entries;
//   - when a device of the group shows another tag, syncs with it: both sides exchange the list
//     of their records, then each sends the entries and deletions that win (SyncMerge), applied
//     in one save. The device with the smaller id starts, the other after 12 seconds if needed.
// Pairing: the host shows a code (and a QR code with its addresses) for 3 minutes; the joining
// device connects with the code, receives the group key and syncs. A wrong code ends the pairing.
//
// Nothing is synced while the vault is locked: both devices must have Passkeep open and unlocked.
#pragma once

#include "crypto.h"
#include "syncprotocol.h"

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

class AppSettings;
class QTcpServer;
class QUdpSocket;
class SyncChannel;
class Vault;
struct SyncPeer;

class SyncService : public QObject
{
    Q_OBJECT
    // The vault belongs to a sync group.
    Q_PROPERTY(bool configured READ configured NOTIFY stateChanged)
    // Listening on the network.
    Q_PROPERTY(bool active READ active NOTIFY stateChanged)
    Q_PROPERTY(bool autoSync READ autoSync WRITE setAutoSync NOTIFY stateChanged)
    Q_PROPERTY(QString deviceName READ deviceName WRITE setDeviceName NOTIFY deviceNameChanged)
    // [{device, name, online, syncing, lastSync (ms since 1970, 0 if never), address}]
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncingChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(bool pairing READ pairing NOTIFY pairingChanged)
    Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY pairingChanged)
    Q_PROPERTY(QString pairingText READ pairingText NOTIFY pairingChanged)
    Q_PROPERTY(int pairingSecondsLeft READ pairingSecondsLeft NOTIFY pairingTick)
    Q_PROPERTY(bool joining READ joining NOTIFY joiningChanged)

public:
    SyncService(Vault *vault, AppSettings *settings, QObject *parent = nullptr);
    ~SyncService() override;

    // Tests: other ports than 45832/45833, and extra beacon destinations (address, UDP port).
    void setPorts(quint16 discoveryPort, quint16 preferredTcpPort);
    void addBeaconTarget(const QHostAddress &address, quint16 port);
    void setBeaconInterval(int ms) { m_beaconTimer.setInterval(ms); }
    quint16 tcpPort() const;
    QString deviceId() const { return m_deviceIdHex; }

    bool configured() const;
    bool active() const { return m_running; }
    bool autoSync() const;
    void setAutoSync(bool on);
    QString deviceName() const;
    void setDeviceName(const QString &name);
    QVariantList devices() const;
    bool syncing() const;
    QString message() const { return m_message; }
    bool pairing() const { return !m_pairCode.isEmpty(); }
    QString pairingCode() const;
    QString pairingText() const;
    int pairingSecondsLeft() const;
    bool joining() const { return !m_joinCode.isEmpty(); }

    // Host side: creates the group if needed and shows a code for 3 minutes.
    Q_INVOKABLE void startPairing();
    Q_INVOKABLE void cancelPairing();
    // Checks a typed code or a scanned QR text: {ok, error}.
    Q_INVOKABLE QVariantMap checkPairingText(const QString &text) const;
    // Joining side: connects to the host with the code; joinFinished() tells the result.
    Q_INVOKABLE void join(const QString &text);
    Q_INVOKABLE void cancelJoin();
    // Syncs with every device of the group that can be reached.
    Q_INVOKABLE void syncNow();
    // This device stops syncing (the other devices keep the group).
    Q_INVOKABLE bool leaveGroup();
    Q_INVOKABLE bool forgetDevice(const QString &device);

signals:
    void stateChanged();
    void deviceNameChanged();
    void devicesChanged();
    void syncingChanged();
    void messageChanged();
    void pairingChanged();
    void pairingTick();
    void joiningChanged();
    void pairingFinished(bool ok, const QString &message);
    void joinFinished(bool ok, const QString &message);
    // A sync ended: changes received from deviceName and sent to it.
    void synced(const QString &deviceName, int received, int sent);

private:
    enum class Kind { Sync, PairHost, Join };
    struct Session;
    struct Runtime
    {
        QHostAddress address;
        quint16 port = 0;
        QByteArray state;
        QString name;
        qint64 lastSeen = 0;        // ms since 1970
        qint64 differingSince = 0;  // ms since 1970, 0 when the states match
        qint64 backoffUntil = 0;
        int syncing = 0;            // sessions in progress with this device
    };

    void updateActivity();
    void start();
    void stop();
    void refreshKeys();
    void refreshState();
    void sendBeacons();
    void sendPairingBeacon();
    void readDatagrams();
    void handleMemberBeacon(const SyncProtocol::Beacon &beacon, const QHostAddress &from);
    void maybeSync(const QString &device);
    QList<QHostAddress> broadcastTargets() const;
    QStringList localAddresses() const;
    void setMessage(const QString &message);

    void acceptConnections();
    Crypto::SecureBuffer keyForMode(SyncProtocol::Mode mode) const;
    Session *startSession(Kind kind, SyncChannel *channel, const QString &device);
    void connectSync(const QString &device, const QHostAddress &address, quint16 port, bool manual);
    void onSessionReady(Session *session);
    void onSessionMessage(Session *session, const QJsonObject &message);
    void onSessionFailed(Session *session, const QString &reason, bool wrongKey);
    void endSession(Session *session);
    void sendData(Session *session, const QStringList &ids);
    void finishSync(Session *session);

    void tryNextJoinAddress();
    void finishJoin(bool ok, const QString &message);
    void finishPairing(bool ok, const QString &message);
    void setRuntimeSyncing(const QString &device, int delta);
    static bool isOnline(const Runtime &runtime);
    static qint64 now();

#ifdef Q_OS_ANDROID
    void setMulticastLock(bool on);
    QJniObject m_multicastLock;
#endif

    Vault *m_vault;
    AppSettings *m_settings;
    QByteArray m_deviceId;
    QString m_deviceIdHex;
    quint16 m_discoveryPort = SyncProtocol::DiscoveryPort;
    quint16 m_preferredTcpPort = SyncProtocol::DiscoveryPort + 1;
    QList<QPair<QHostAddress, quint16>> m_extraTargets;

    bool m_running = false;
    QPointer<QUdpSocket> m_udp;
    QPointer<QTcpServer> m_server;
    Crypto::SecureBuffer m_connectionKey;
    Crypto::SecureBuffer m_beaconKey;
    Crypto::SecureBuffer m_digestKey;
    QByteArray m_stateTag;
    QTimer m_beaconTimer;
    QTimer m_stateTimer;
    QTimer m_pairingTimer;
    QTimer m_onlineTimer;
    QHash<QString, Runtime> m_runtime;
    QList<Session *> m_sessions;
    QString m_message;
    int m_manualPending = 0;

    // Pairing (host)
    QString m_pairCode;
    Crypto::SecureBuffer m_pairKey;
    Crypto::SecureBuffer m_pairBeaconKey;
    qint64 m_pairDeadline = 0;

    // Joining
    QString m_joinCode;
    Crypto::SecureBuffer m_joinKey;
    Crypto::SecureBuffer m_joinBeaconKey;
    QStringList m_joinAddresses;
    quint16 m_joinPort = 0;
    qint64 m_joinDeadline = 0;
    QPointer<SyncChannel> m_joinChannel;
    QTimer m_joinTimer;
};
