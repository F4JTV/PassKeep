#include "syncservice.h"

#include "appsettings.h"
#include "syncchannel.h"
#include "vault.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSet>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#endif

Q_LOGGING_CATEGORY(lcSync, "passkeep.sync", QtWarningMsg)

using Crypto::SecureBuffer;
using SyncProtocol::Beacon;
using SyncProtocol::BeaconType;
using SyncProtocol::Mode;

namespace {

constexpr int BeaconInterval = 5000;        // ms between two beacons
constexpr qint64 OnlineWindow = 16000;      // ms after the last beacon a device counts as present
constexpr qint64 FollowerDelay = 12000;     // ms before the device with the greater id starts a sync
constexpr qint64 RetryDelay = 30000;        // ms before trying again a device that failed
constexpr qint64 PairingDuration = 180000;  // ms a pairing code is valid
constexpr qint64 JoinDuration = 60000;      // ms to find the host when only the code is known
constexpr int JoinAttemptTimeout = 5000;    // ms per address of the QR code
constexpr int EntriesPerFrame = 100;

QString hex(const QByteArray &bytes)
{
    return QString::fromLatin1(bytes.toHex());
}

} // namespace

struct SyncService::Session
{
    Kind kind = Kind::Sync;
    QPointer<SyncChannel> channel;
    QString device;            // peer device id (hex), known after its hello
    QString name;
    QHostAddress address;
    quint16 port = 0;          // peer TCP port
    bool manual = false;
    bool counted = false;      // counted in the runtime syncing of device
    QVector<SyncMerge::Record> local;
    bool manifestSent = false;
    bool doneSent = false;
    bool doneReceived = false;
    int sent = 0;
    int received = 0;
    QJsonArray entries;
    QJsonArray tombstones;
};

SyncService::SyncService(Vault *vault, AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_vault(vault)
    , m_settings(settings)
{
    m_deviceIdHex = m_settings->syncDeviceId();
    m_deviceId = QByteArray::fromHex(m_deviceIdHex.toLatin1());

    m_beaconTimer.setInterval(BeaconInterval);
    connect(&m_beaconTimer, &QTimer::timeout, this, &SyncService::sendBeacons);
    m_stateTimer.setSingleShot(true);
    m_stateTimer.setInterval(300);
    connect(&m_stateTimer, &QTimer::timeout, this, [this] {
        refreshState();
        sendBeacons();
    });
    m_pairingTimer.setInterval(1000);
    connect(&m_pairingTimer, &QTimer::timeout, this, [this] {
        if (pairing() && now() >= m_pairDeadline) {
            finishPairing(false, QStringLiteral("Le code a expiré : recommencez l'association."));
            return;
        }
        if (joining() && !m_joinChannel && m_joinAddresses.isEmpty() && now() >= m_joinDeadline) {
            finishJoin(false, QStringLiteral("L'appareil qui affiche le code n'a pas été trouvé sur le réseau. Vérifiez "
                                             "que les deux appareils sont sur le même Wi-Fi."));
            return;
        }
        sendPairingBeacon();
        emit pairingTick();
    });
    m_onlineTimer.setInterval(5000);
    connect(&m_onlineTimer, &QTimer::timeout, this, &SyncService::devicesChanged);
    m_joinTimer.setSingleShot(true);
    connect(&m_joinTimer, &QTimer::timeout, this, [this] {
        // This address does not answer: the next one of the QR code.
        for (Session *s : std::as_const(m_sessions)) {
            if (s->channel && s->channel == m_joinChannel) {
                endSession(s);
                break;
            }
        }
        m_joinChannel = nullptr;
        tryNextJoinAddress();
    });

    connect(m_vault, &Vault::unlockedChanged, this, &SyncService::updateActivity);
    connect(m_vault, &Vault::syncConfigChanged, this, [this] {
        refreshKeys();
        updateActivity();
        emit stateChanged();
        emit devicesChanged();
    });
    connect(m_vault, &Vault::contentChanged, this, [this] {
        if (m_running)
            m_stateTimer.start();
    });
}

SyncService::~SyncService()
{
    stop();
}

void SyncService::setPorts(quint16 discoveryPort, quint16 preferredTcpPort)
{
    m_discoveryPort = discoveryPort;
    m_preferredTcpPort = preferredTcpPort;
}

void SyncService::addBeaconTarget(const QHostAddress &address, quint16 port)
{
    m_extraTargets.append({address, port});
}

quint16 SyncService::tcpPort() const
{
    return m_server ? m_server->serverPort() : 0;
}

qint64 SyncService::now()
{
    return QDateTime::currentMSecsSinceEpoch();
}

bool SyncService::isOnline(const Runtime &runtime)
{
    return runtime.lastSeen > 0 && now() - runtime.lastSeen < OnlineWindow;
}

// --- Properties -------------------------------------------------------------------------------------

bool SyncService::configured() const
{
    return m_vault->isUnlocked() && m_vault->hasSyncGroup();
}

bool SyncService::autoSync() const
{
    return m_vault->syncAuto();
}

void SyncService::setAutoSync(bool on)
{
    QString error;
    if (!m_vault->setSyncAuto(on, &error))
        setMessage(error);
    emit stateChanged();
}

QString SyncService::deviceName() const
{
    const QString name = m_settings->syncDeviceName();
    if (!name.isEmpty())
        return name;
#ifdef Q_OS_ANDROID
    const QString model = QJniObject::getStaticObjectField<jstring>("android/os/Build", "MODEL").toString();
    if (!model.isEmpty())
        return model;
#endif
    const QString host = QSysInfo::machineHostName();
    return host.isEmpty() || host == QLatin1String("localhost") ? QSysInfo::prettyProductName() : host;
}

void SyncService::setDeviceName(const QString &name)
{
    m_settings->setSyncDeviceName(name);
    emit deviceNameChanged();
    if (m_running)
        sendBeacons();
}

QVariantList SyncService::devices() const
{
    QVariantList list;
    if (!configured())
        return list;
    QSet<QString> listed;
    auto add = [&](const QString &device, const QString &storedName, const QDateTime &lastSync, const QString &storedAddress) {
        const Runtime runtime = m_runtime.value(device);
        const bool online = isOnline(runtime);
        list.append(QVariantMap{
            {QStringLiteral("device"), device},
            {QStringLiteral("name"), !runtime.name.isEmpty() ? runtime.name : storedName},
            {QStringLiteral("online"), online},
            {QStringLiteral("syncing"), runtime.syncing > 0},
            {QStringLiteral("lastSync"), lastSync.isValid() ? double(lastSync.toMSecsSinceEpoch()) : 0.0},
            {QStringLiteral("address"), online ? runtime.address.toString() : storedAddress},
        });
        listed.insert(device);
    };
    for (const SyncPeer &peer : m_vault->syncPeers())
        add(peer.device, peer.name, peer.lastSync, peer.address);
    for (auto it = m_runtime.cbegin(); it != m_runtime.cend(); ++it) {
        if (!listed.contains(it.key()) && isOnline(it.value()))
            add(it.key(), it.value().name, {}, {});
    }
    return list;
}

bool SyncService::syncing() const
{
    for (const Session *s : m_sessions) {
        if (s->kind == Kind::Sync)
            return true;
    }
    return false;
}

QString SyncService::pairingCode() const
{
    return m_pairCode.isEmpty() ? QString() : SyncProtocol::formatCode(m_pairCode);
}

QString SyncService::pairingText() const
{
    return m_pairCode.isEmpty() ? QString() : SyncProtocol::pairingText(m_pairCode, tcpPort(), localAddresses());
}

int SyncService::pairingSecondsLeft() const
{
    return pairing() ? int(qMax<qint64>(0, (m_pairDeadline - now() + 999) / 1000)) : 0;
}

void SyncService::setMessage(const QString &message)
{
    if (m_message == message)
        return;
    m_message = message;
    emit messageChanged();
}

// --- Activity ---------------------------------------------------------------------------------------

void SyncService::refreshKeys()
{
    if (m_vault->isUnlocked() && m_vault->hasSyncGroup()) {
        m_connectionKey = SyncProtocol::connectionKey(m_vault->syncKey());
        m_beaconKey = SyncProtocol::beaconKey(m_vault->syncKey());
        m_digestKey = SyncProtocol::digestKey(m_vault->syncKey());
    } else {
        m_connectionKey.clear();
        m_beaconKey.clear();
        m_digestKey.clear();
        m_stateTag.clear();
    }
}

void SyncService::updateActivity()
{
    const bool unlocked = m_vault->isUnlocked();
    if (!unlocked) {
        if (pairing())
            finishPairing(false, QString());
        if (joining())
            finishJoin(false, QString());
    }
    refreshKeys();
    const bool should = unlocked && (m_vault->hasSyncGroup() || pairing() || joining());
    if (should && !m_running)
        start();
    else if (!should && m_running)
        stop();
    else if (m_running)
        refreshState();
    emit stateChanged();
}

void SyncService::start()
{
    m_running = true;
    m_udp = new QUdpSocket(this);
    if (!m_udp->bind(QHostAddress::AnyIPv4, m_discoveryPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
        setMessage(QStringLiteral("Le port %1 est occupé : les autres appareils ne seront pas détectés automatiquement.")
                       .arg(m_discoveryPort));
    connect(m_udp, &QUdpSocket::readyRead, this, &SyncService::readDatagrams);

    m_server = new QTcpServer(this);
    if (!m_server->listen(QHostAddress::AnyIPv4, m_preferredTcpPort))
        m_server->listen(QHostAddress::AnyIPv4, 0);
    connect(m_server, &QTcpServer::newConnection, this, &SyncService::acceptConnections);

#ifdef Q_OS_ANDROID
    setMulticastLock(true);
#endif
    refreshState();
    m_beaconTimer.start();
    m_onlineTimer.start();
    sendBeacons();
}

void SyncService::stop()
{
    m_running = false;
    m_beaconTimer.stop();
    m_stateTimer.stop();
    m_onlineTimer.stop();
    const QList<Session *> sessions = m_sessions;
    m_sessions.clear();
    for (Session *s : sessions) {
        if (s->channel)
            s->channel->deleteLater();
        delete s;
    }
    if (m_udp)
        m_udp->deleteLater();
    if (m_server)
        m_server->deleteLater();
    m_udp = nullptr;
    m_server = nullptr;
    m_runtime.clear();
    m_manualPending = 0;
#ifdef Q_OS_ANDROID
    setMulticastLock(false);
#endif
    emit syncingChanged();
    emit devicesChanged();
}

void SyncService::refreshState()
{
    if (m_digestKey.isEmpty()) {
        m_stateTag.clear();
        return;
    }
    m_stateTag = SyncProtocol::stateTag(m_vault->syncRecords(m_digestKey), m_digestKey);
    // Devices that showed a different state are compared again.
    for (auto it = m_runtime.begin(); it != m_runtime.end(); ++it) {
        if (it->state == m_stateTag)
            it->differingSince = 0;
    }
}

QList<QHostAddress> SyncService::broadcastTargets() const
{
    QList<QHostAddress> targets{QHostAddress::Broadcast};
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &i : interfaces) {
        const auto flags = i.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
            || (flags & QNetworkInterface::IsLoopBack) || !(flags & QNetworkInterface::CanBroadcast))
            continue;
        for (const QNetworkAddressEntry &entry : i.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.broadcast().isNull()
                && !targets.contains(entry.broadcast()))
                targets.append(entry.broadcast());
        }
    }
    return targets;
}

QStringList SyncService::localAddresses() const
{
    QStringList addresses;
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &i : interfaces) {
        const auto flags = i.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning)
            || (flags & QNetworkInterface::IsLoopBack))
            continue;
        for (const QNetworkAddressEntry &entry : i.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.ip().isLinkLocal())
                addresses.append(entry.ip().toString());
        }
    }
    return addresses.mid(0, 4);
}

void SyncService::sendBeacons()
{
    if (!m_udp || m_beaconKey.isEmpty() || !m_server)
        return;
    Beacon beacon;
    beacon.type = BeaconType::Member;
    beacon.device = m_deviceId;
    beacon.port = tcpPort();
    beacon.state = m_stateTag;
    beacon.name = deviceName();
    const QByteArray datagram = SyncProtocol::encodeBeacon(beacon, m_beaconKey);
    for (const QHostAddress &target : broadcastTargets())
        m_udp->writeDatagram(datagram, target, m_discoveryPort);
    // Networks that drop broadcasts: the last known addresses too.
    for (const SyncPeer &peer : m_vault->syncPeers()) {
        const QHostAddress address(peer.address);
        if (!address.isNull())
            m_udp->writeDatagram(datagram, address, m_discoveryPort);
    }
    for (const auto &target : std::as_const(m_extraTargets))
        m_udp->writeDatagram(datagram, target.first, target.second);
}

void SyncService::sendPairingBeacon()
{
    if (!m_udp || !pairing() || !m_server)
        return;
    Beacon beacon;
    beacon.type = BeaconType::PairingOffer;
    beacon.device = m_deviceId;
    beacon.port = tcpPort();
    beacon.name = deviceName();
    const QByteArray datagram = SyncProtocol::encodeBeacon(beacon, m_pairBeaconKey);
    for (const QHostAddress &target : broadcastTargets())
        m_udp->writeDatagram(datagram, target, m_discoveryPort);
    for (const auto &target : std::as_const(m_extraTargets))
        m_udp->writeDatagram(datagram, target.first, target.second);
}

void SyncService::readDatagrams()
{
    while (m_udp && m_udp->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_udp->receiveDatagram(1024);
        bool ok = false;
        const QHostAddress from(datagram.senderAddress().toIPv4Address(&ok));
        if (!ok)
            continue;
        Beacon beacon;
        if (!m_beaconKey.isEmpty() && SyncProtocol::decodeBeacon(datagram.data(), m_beaconKey, &beacon)
            && beacon.type == BeaconType::Member) {
            handleMemberBeacon(beacon, from);
            continue;
        }
        if (joining() && !m_joinChannel && SyncProtocol::decodeBeacon(datagram.data(), m_joinBeaconKey, &beacon)
            && beacon.type == BeaconType::PairingOffer && beacon.device != m_deviceId) {
            m_joinAddresses = {from.toString()};
            m_joinPort = beacon.port;
            tryNextJoinAddress();
        }
    }
}

void SyncService::handleMemberBeacon(const Beacon &beacon, const QHostAddress &from)
{
    if (beacon.device == m_deviceId || beacon.port == 0)
        return;
    const QString device = hex(beacon.device);
    Runtime &r = m_runtime[device];
    const bool wasOnline = isOnline(r);
    const bool renamed = r.name != beacon.name;
    r.address = from;
    r.port = beacon.port;
    r.name = beacon.name;
    r.lastSeen = now();
    if (r.state != beacon.state) {
        r.state = beacon.state;
        r.differingSince = 0;
    }
    if (!wasOnline || renamed)
        emit devicesChanged();
    maybeSync(device);
}

void SyncService::maybeSync(const QString &device)
{
    if (!autoSync() || !m_running)
        return;
    Runtime &r = m_runtime[device];
    if (r.syncing > 0 || r.state == m_stateTag || m_stateTag.isEmpty()) {
        if (r.state == m_stateTag)
            r.differingSince = 0;
        return;
    }
    const qint64 t = now();
    if (t < r.backoffUntil)
        return;
    if (r.differingSince == 0)
        r.differingSince = t;
    const bool leader = m_deviceId < QByteArray::fromHex(device.toLatin1());
    if (leader || t - r.differingSince >= FollowerDelay)
        connectSync(device, r.address, r.port, false);
}

// --- Sessions ---------------------------------------------------------------------------------------

SecureBuffer SyncService::keyForMode(Mode mode) const
{
    if (mode == Mode::Pair)
        return pairing() ? m_pairKey.clone() : SecureBuffer();
    return m_connectionKey.clone();
}

void SyncService::acceptConnections()
{
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        auto *channel = new SyncChannel(socket, [this](Mode mode) { return keyForMode(mode); }, this);
        // The kind is known once the hello is read.
        Session *session = startSession(Kind::Sync, channel, QString());
        session->address = channel->peerAddress();
    }
}

SyncService::Session *SyncService::startSession(Kind kind, SyncChannel *channel, const QString &device)
{
    auto *session = new Session;
    session->kind = kind;
    session->channel = channel;
    session->device = device;
    m_sessions.append(session);
    if (!device.isEmpty()) {
        session->counted = true;
        setRuntimeSyncing(device, +1);
    }
    connect(channel, &SyncChannel::ready, this, [this, session] { onSessionReady(session); });
    connect(channel, &SyncChannel::message, this, [this, session](const QJsonObject &m) { onSessionMessage(session, m); });
    connect(channel, &SyncChannel::failed, this,
            [this, session](const QString &reason, bool wrongKey) { onSessionFailed(session, reason, wrongKey); });
    connect(channel, &SyncChannel::finished, this, [this, session] { endSession(session); });
    emit syncingChanged();
    return session;
}

void SyncService::setRuntimeSyncing(const QString &device, int delta)
{
    Runtime &r = m_runtime[device];
    r.syncing = qMax(0, r.syncing + delta);
    emit devicesChanged();
}

void SyncService::connectSync(const QString &device, const QHostAddress &address, quint16 port, bool manual)
{
    if (m_connectionKey.isEmpty() || address.isNull() || port == 0)
        return;
    auto *channel = new SyncChannel(Mode::Sync, m_connectionKey, this);
    Session *session = startSession(Kind::Sync, channel, device);
    session->address = address;
    session->port = port;
    session->manual = manual;
    if (manual)
        ++m_manualPending;
    channel->connectTo(address, port);
}

void SyncService::onSessionReady(Session *session)
{
    qCDebug(lcSync) << "ready" << int(session->kind) << session->device;
    if (!m_sessions.contains(session) || !session->channel)
        return;
    SyncChannel *channel = session->channel;
    if (!channel->isInitiator() && channel->mode() == Mode::Pair)
        session->kind = Kind::PairHost;
    switch (session->kind) {
    case Kind::Join:
        channel->send({{QStringLiteral("t"), QStringLiteral("join")},
                       {QStringLiteral("device"), m_deviceIdHex},
                       {QStringLiteral("name"), deviceName()}});
        break;
    case Kind::PairHost:
        break;   // waits for "join"
    case Kind::Sync:
        channel->send({{QStringLiteral("t"), QStringLiteral("hello")},
                       {QStringLiteral("device"), m_deviceIdHex},
                       {QStringLiteral("name"), deviceName()},
                       {QStringLiteral("port"), int(tcpPort())}});
        break;
    }
}

void SyncService::onSessionMessage(Session *session, const QJsonObject &message)
{
    if (!m_sessions.contains(session) || !session->channel)
        return;
    SyncChannel *channel = session->channel;
    const QString type = message.value(QStringLiteral("t")).toString();
    qCDebug(lcSync) << deviceName() << "received" << type << int(session->kind);

    if (session->kind == Kind::PairHost) {
        if (type != QLatin1String("join") || !pairing() || !m_vault->hasSyncGroup()) {
            channel->close();
            return;
        }
        SyncPeer peer;
        peer.device = message.value(QStringLiteral("device")).toString();
        peer.name = message.value(QStringLiteral("name")).toString().left(64);
        peer.address = channel->peerAddress().toString();
        if (QByteArray::fromHex(peer.device.toLatin1()).size() != SyncProtocol::DeviceIdSize || peer.device == m_deviceIdHex) {
            channel->close();
            return;
        }
        const SecureBuffer &key = m_vault->syncKey();
        const QByteArray group(reinterpret_cast<const char *>(key.data()), qsizetype(key.size()));
        channel->send({{QStringLiteral("t"), QStringLiteral("welcome")},
                       {QStringLiteral("group"), QString::fromLatin1(group.toBase64())},
                       {QStringLiteral("device"), m_deviceIdHex},
                       {QStringLiteral("name"), deviceName()},
                       {QStringLiteral("port"), int(tcpPort())}});
        QString error;
        m_vault->rememberSyncPeer(peer, &error);
        channel->close();
        finishPairing(true, QStringLiteral("« %1 » est associé : la synchronisation commence.").arg(peer.name));
        return;
    }

    if (session->kind == Kind::Join) {
        if (type != QLatin1String("welcome")) {
            channel->close();
            return;
        }
        QByteArray group = QByteArray::fromBase64(message.value(QStringLiteral("group")).toString().toLatin1());
        const QString device = message.value(QStringLiteral("device")).toString();
        if (group.size() != Crypto::KeySize || QByteArray::fromHex(device.toLatin1()).size() != SyncProtocol::DeviceIdSize) {
            Crypto::wipe(group);
            channel->close();
            finishJoin(false, QStringLiteral("Réponse non valide de l'autre appareil."));
            return;
        }
        QString error;
        const SecureBuffer key(group.constData(), std::size_t(group.size()));
        Crypto::wipe(group);
        if (!m_vault->setSyncGroup(key, &error)) {
            channel->close();
            finishJoin(false, error);
            return;
        }
        SyncPeer host;
        host.device = device;
        host.name = message.value(QStringLiteral("name")).toString().left(64);
        host.address = channel->peerAddress().toString();
        host.port = quint16(message.value(QStringLiteral("port")).toInt());
        m_vault->rememberSyncPeer(host, &error);
        const QHostAddress address = channel->peerAddress();
        channel->close();
        finishJoin(true, QStringLiteral("Associé à « %1 » : la synchronisation commence.").arg(host.name));
        connectSync(host.device, address, host.port, true);
        return;
    }

    // Sync
    if (type == QLatin1String("hello")) {
        const QString device = message.value(QStringLiteral("device")).toString();
        if (QByteArray::fromHex(device.toLatin1()).size() != SyncProtocol::DeviceIdSize || device == m_deviceIdHex) {
            channel->close();
            return;
        }
        if (session->device.isEmpty()) {
            session->device = device;
            session->counted = true;
            setRuntimeSyncing(device, +1);
        }
        session->name = message.value(QStringLiteral("name")).toString().left(64);
        session->port = quint16(message.value(QStringLiteral("port")).toInt());
        session->local = m_vault->syncRecords(m_digestKey);
        channel->send({{QStringLiteral("t"), QStringLiteral("manifest")},
                       {QStringLiteral("records"), SyncProtocol::recordsToJson(session->local)}});
        session->manifestSent = true;
    } else if (type == QLatin1String("manifest") && session->manifestSent) {
        const auto remote = SyncProtocol::recordsFromJson(message.value(QStringLiteral("records")).toArray());
        const QStringList ids = SyncProtocol::idsToSend(session->local, remote);
        sendData(session, ids);
    } else if (type == QLatin1String("data")) {
        for (const QJsonValue &v : message.value(QStringLiteral("entries")).toArray())
            session->entries.append(v);
        for (const QJsonValue &v : message.value(QStringLiteral("tombstones")).toArray())
            session->tombstones.append(v);
    } else if (type == QLatin1String("end")) {
        QByteArray json = QJsonDocument(QJsonObject{{QStringLiteral("entries"), session->entries},
                                                    {QStringLiteral("tombstones"), session->tombstones}})
                              .toJson(QJsonDocument::Compact);
        session->entries = QJsonArray();
        session->tombstones = QJsonArray();
        QString error;
        const int changed = m_vault->syncApply(json, m_digestKey, &error);
        Crypto::wipe(json);
        if (changed < 0) {
            onSessionFailed(session, error, false);
            return;
        }
        session->received = changed;
        channel->send({{QStringLiteral("t"), QStringLiteral("done")}, {QStringLiteral("changed"), changed}});
        session->doneSent = true;
        if (session->doneReceived)
            finishSync(session);
    } else if (type == QLatin1String("done")) {
        session->doneReceived = true;
        if (session->doneSent)
            finishSync(session);
    }
}

void SyncService::sendData(Session *session, const QStringList &ids)
{
    for (int i = 0; i < ids.size(); i += EntriesPerFrame) {
        QByteArray json = m_vault->syncExport(ids.mid(i, EntriesPerFrame));
        QJsonObject data = QJsonDocument::fromJson(json).object();
        Crypto::wipe(json);
        data.insert(QStringLiteral("t"), QStringLiteral("data"));
        session->channel->send(data);
    }
    session->sent = int(ids.size());
    session->channel->send({{QStringLiteral("t"), QStringLiteral("end")}, {QStringLiteral("count"), int(ids.size())}});
}

void SyncService::finishSync(Session *session)
{
    SyncPeer peer;
    peer.device = session->device;
    peer.name = session->name;
    peer.lastSync = QDateTime::currentDateTimeUtc();
    peer.address = session->address.toString();
    peer.port = session->port;
    QString error;
    m_vault->rememberSyncPeer(peer, &error);
    Runtime &r = m_runtime[session->device];
    r.differingSince = 0;
    r.backoffUntil = 0;
    if (!session->address.isNull())
        r.address = session->address;
    if (session->port)
        r.port = session->port;
    if (session->manual)
        setMessage(QString());
    emit synced(session->name, session->received, session->sent);
    if (session->channel)
        session->channel->close();   // ends the session through finished()
}

void SyncService::onSessionFailed(Session *session, const QString &reason, bool wrongKey)
{
    qCDebug(lcSync) << "failed" << int(session->kind) << session->device << reason << wrongKey;
    if (!m_sessions.contains(session))
        return;
    const bool pairHost = session->kind == Kind::PairHost
                          || (session->channel && !session->channel->isInitiator() && session->channel->mode() == Mode::Pair);
    if (pairHost && wrongKey && pairing()) {
        finishPairing(false, QStringLiteral("Code incorrect : l'association a été annulée par sécurité. Recommencez."));
    } else if (session->kind == Kind::Join) {
        if (wrongKey) {
            finishJoin(false, QStringLiteral("Code incorrect : vérifiez le code affiché sur l'autre appareil."));
        } else {
            // Next address of the QR code, if any.
            m_joinChannel = nullptr;
            m_joinTimer.stop();
            endSession(session);
            tryNextJoinAddress();
            return;
        }
    } else if (session->kind == Kind::Sync && !session->device.isEmpty()) {
        m_runtime[session->device].backoffUntil = now() + RetryDelay;
        if (session->manual) {
            const QString name = session->name.isEmpty() ? m_runtime.value(session->device).name : session->name;
            setMessage(name.isEmpty() ? reason : QStringLiteral("%1 : %2").arg(name, reason));
        }
    }
    endSession(session);
}

void SyncService::endSession(Session *session)
{
    if (!m_sessions.removeOne(session))
        return;
    if (session->counted && !session->device.isEmpty())
        setRuntimeSyncing(session->device, -1);
    if (session->manual && m_manualPending > 0)
        --m_manualPending;
    if (session->channel)
        session->channel->deleteLater();
    delete session;
    emit syncingChanged();
}

// --- Pairing ----------------------------------------------------------------------------------------

void SyncService::startPairing()
{
    if (!m_vault->isUnlocked())
        return;
    if (!m_vault->hasSyncGroup()) {
        QString error;
        if (!m_vault->setSyncGroup(Crypto::randomKey(), &error)) {
            emit pairingFinished(false, error);
            return;
        }
    }
    m_pairCode = SyncProtocol::newPairingCode();
    m_pairKey = SyncProtocol::pairingKey(m_pairCode);
    m_pairBeaconKey = SyncProtocol::pairingBeaconKey(m_pairCode);
    m_pairDeadline = now() + PairingDuration;
    updateActivity();
    m_pairingTimer.start();
    sendPairingBeacon();
    emit pairingChanged();
    emit pairingTick();
}

void SyncService::cancelPairing()
{
    finishPairing(false, QString());
}

void SyncService::finishPairing(bool ok, const QString &message)
{
    if (!pairing())
        return;
    m_pairCode.clear();
    m_pairKey.clear();
    m_pairBeaconKey.clear();
    if (!joining())
        m_pairingTimer.stop();
    emit pairingChanged();
    if (!message.isEmpty() || ok)
        emit pairingFinished(ok, message);
    updateActivity();
}

QVariantMap SyncService::checkPairingText(const QString &text) const
{
    QString code;
    QStringList addresses;
    quint16 port = 0;
    if (!SyncProtocol::parsePairingText(text, &code, &addresses, &port))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("Code non valide : 12 caractères, chiffres de 2 à 9 et lettres sans I, L ni O.")}};
    return {{QStringLiteral("ok"), true}};
}

void SyncService::join(const QString &text)
{
    if (!m_vault->isUnlocked() || joining())
        return;
    QString code;
    QStringList addresses;
    quint16 port = 0;
    if (!SyncProtocol::parsePairingText(text, &code, &addresses, &port)) {
        emit joinFinished(false, checkPairingText(text).value(QStringLiteral("error")).toString());
        return;
    }
    m_joinCode = code;
    m_joinKey = SyncProtocol::pairingKey(code);
    m_joinBeaconKey = SyncProtocol::pairingBeaconKey(code);
    m_joinAddresses = addresses;
    m_joinPort = port;
    m_joinDeadline = now() + JoinDuration;
    emit joiningChanged();
    updateActivity();
    m_pairingTimer.start();
    if (!m_joinAddresses.isEmpty())
        tryNextJoinAddress();
}

void SyncService::tryNextJoinAddress()
{
    if (!joining() || m_joinChannel)
        return;
    if (m_joinAddresses.isEmpty()) {
        // Only the code: wait for the host's beacons, until the deadline.
        if (now() >= m_joinDeadline)
            finishJoin(false, QStringLiteral("L'appareil qui affiche le code ne répond pas. Vérifiez que les deux "
                                             "appareils sont sur le même Wi-Fi."));
        return;
    }
    const QHostAddress address(m_joinAddresses.takeFirst());
    qCDebug(lcSync) << "joining" << address << m_joinPort;
    auto *channel = new SyncChannel(Mode::Pair, m_joinKey, this);
    m_joinChannel = channel;
    startSession(Kind::Join, channel, QString());
    connect(channel, &SyncChannel::ready, &m_joinTimer, &QTimer::stop);
    channel->connectTo(address, m_joinPort);
    m_joinTimer.start(JoinAttemptTimeout);
    if (m_joinAddresses.isEmpty())
        m_joinDeadline = qMax(m_joinDeadline, now() + JoinAttemptTimeout);
}

void SyncService::cancelJoin()
{
    finishJoin(false, QString());
}

void SyncService::finishJoin(bool ok, const QString &message)
{
    if (!joining())
        return;
    m_joinCode.clear();
    m_joinKey.clear();
    m_joinBeaconKey.clear();
    m_joinAddresses.clear();
    m_joinTimer.stop();
    if (m_joinChannel && !ok) {
        for (Session *s : std::as_const(m_sessions)) {
            if (s->channel == m_joinChannel) {
                endSession(s);
                break;
            }
        }
    }
    m_joinChannel = nullptr;
    if (!pairing())
        m_pairingTimer.stop();
    emit joiningChanged();
    if (!message.isEmpty() || ok)
        emit joinFinished(ok, message);
    updateActivity();
}

// --- Group ------------------------------------------------------------------------------------------

void SyncService::syncNow()
{
    if (!configured() || !m_running)
        return;
    setMessage(QString());
    int started = 0;
    QSet<QString> done;
    for (auto it = m_runtime.cbegin(); it != m_runtime.cend(); ++it) {
        if (isOnline(it.value()) && it->syncing == 0) {
            connectSync(it.key(), it->address, it->port, true);
            done.insert(it.key());
            ++started;
        }
    }
    // Devices not heard from: their last known address.
    for (const SyncPeer &peer : m_vault->syncPeers()) {
        if (done.contains(peer.device) || m_runtime.value(peer.device).syncing > 0)
            continue;
        const QHostAddress address(peer.address);
        if (!address.isNull() && peer.port) {
            connectSync(peer.device, address, peer.port, true);
            ++started;
        }
    }
    if (started == 0)
        setMessage(QStringLiteral("Aucun autre appareil trouvé : ouvrez et déverrouillez Passkeep sur l'autre appareil, "
                                  "sur le même réseau."));
}

bool SyncService::leaveGroup()
{
    QString error;
    if (!m_vault->leaveSyncGroup(&error)) {
        setMessage(error);
        return false;
    }
    m_runtime.clear();
    setMessage(QString());
    return true;
}

bool SyncService::forgetDevice(const QString &device)
{
    QString error;
    if (!m_vault->forgetSyncPeer(device, &error)) {
        setMessage(error);
        return false;
    }
    m_runtime.remove(device);
    emit devicesChanged();
    return true;
}

#ifdef Q_OS_ANDROID
void SyncService::setMulticastLock(bool on)
{
    // Android drops broadcast and multicast packets on Wi-Fi unless an application holds this lock.
    if (!m_multicastLock.isValid()) {
        if (!on)
            return;
        QJniObject context = QNativeInterface::QAndroidApplication::context();
        QJniObject wifi = context.callObjectMethod("getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;",
                                                   QJniObject::fromString(QStringLiteral("wifi")).object<jstring>());
        if (!wifi.isValid())
            return;
        m_multicastLock = wifi.callObjectMethod("createMulticastLock",
                                                "(Ljava/lang/String;)Landroid/net/wifi/WifiManager$MulticastLock;",
                                                QJniObject::fromString(QStringLiteral("passkeep-sync")).object<jstring>());
        if (!m_multicastLock.isValid())
            return;
        m_multicastLock.callMethod<void>("setReferenceCounted", "(Z)V", jboolean(false));
    }
    m_multicastLock.callMethod<void>(on ? "acquire" : "release");
}
#endif
