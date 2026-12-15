#include "syncchannel.h"

#include <QJsonDocument>
#include <QTcpSocket>
#include <QtEndian>

using SyncProtocol::Mode;

namespace {
constexpr int HandshakeTimeout = 15000;  // ms to connect and exchange the confirmations
constexpr int IdleTimeout = 60000;       // ms without any frame once connected
} // namespace

SyncChannel::SyncChannel(QTcpSocket *socket, KeyProvider keys, QObject *parent)
    : QObject(parent)
    , m_socket(socket)
    , m_keyProvider(std::move(keys))
    , m_initiator(false)
{
    socket->setParent(this);
    setup();
}

SyncChannel::SyncChannel(Mode mode, const Crypto::SecureBuffer &psk, QObject *parent)
    : QObject(parent)
    , m_socket(new QTcpSocket(this))
    , m_mode(mode)
    , m_initiator(true)
    , m_psk(psk.clone())
{
    setup();
    connect(m_socket, &QTcpSocket::connected, this, [this] {
        m_socket->write(SyncProtocol::hello(m_mode, m_handshake));
        m_helloSent = true;
    });
}

SyncChannel::~SyncChannel()
{
    if (m_socket)
        m_socket->abort();
}

void SyncChannel::setup()
{
    m_handshake = SyncProtocol::Handshake::create();
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QTcpSocket::readyRead, this, &SyncChannel::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &SyncChannel::onDisconnected);
    connect(m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        if (error == QAbstractSocket::RemoteHostClosedError)
            return;   // handled by onDisconnected
        fail(m_socket->errorString());
    });
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        fail(m_confirmed ? QStringLiteral("L'autre appareil ne répond plus.")
                         : QStringLiteral("L'autre appareil n'a pas répondu à temps."));
    });
    m_timeout.start(HandshakeTimeout);
}

void SyncChannel::connectTo(const QHostAddress &address, quint16 port)
{
    m_socket->connectToHost(address, port);
}

QHostAddress SyncChannel::peerAddress() const
{
    if (!m_socket)
        return {};
    bool ok = false;
    const quint32 v4 = m_socket->peerAddress().toIPv4Address(&ok);
    return ok ? QHostAddress(v4) : m_socket->peerAddress();
}

void SyncChannel::send(const QJsonObject &message)
{
    if (!m_confirmed || m_done)
        return;
    QByteArray plain = QJsonDocument(message).toJson(QJsonDocument::Compact);
    sendFrame(plain);
    Crypto::wipe(plain);
}

void SyncChannel::sendFrame(const QByteArray &plain)
{
    if (!m_socket || !m_keysReady)
        return;
    const QByteArray sealed = SyncProtocol::sealFrame(m_keys.send, m_sendCounter++, plain);
    char length[4];
    qToBigEndian(quint32(sealed.size()), length);
    m_socket->write(length, 4);
    m_socket->write(sealed);
}

void SyncChannel::close()
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    if (m_socket) {
        // The socket outlives the channel until the frames already queued are written.
        QTcpSocket *socket = m_socket;
        m_socket = nullptr;
        socket->disconnect(this);
        socket->setParent(nullptr);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(10000, socket, &QObject::deleteLater);
        socket->disconnectFromHost();
        if (socket->state() == QAbstractSocket::UnconnectedState)
            socket->deleteLater();
    }
    emit finished();
}

void SyncChannel::fail(const QString &reason, bool wrongKey)
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    if (m_socket)
        m_socket->abort();
    emit failed(reason, wrongKey);
}

void SyncChannel::onDisconnected()
{
    if (m_done)
        return;
    if (m_keysReady && !m_confirmed)
        fail(QStringLiteral("L'autre appareil a refusé la connexion (clé différente)."), true);
    else
        fail(QStringLiteral("La connexion a été coupée."));
}

bool SyncChannel::handleHello(const QByteArray &data)
{
    Mode mode;
    QByteArray theirPublic, theirRandom;
    if (!SyncProtocol::parseHello(data, &mode, &theirPublic, &theirRandom)) {
        fail(QStringLiteral("L'autre appareil ne parle pas le même protocole (versions différentes de Passkeep ?)."));
        return false;
    }
    if (!m_initiator) {
        m_mode = mode;
        m_psk = m_keyProvider ? m_keyProvider(mode) : Crypto::SecureBuffer();
        if (m_psk.isEmpty()) {
            fail(QStringLiteral("Connexion refusée."));
            return false;
        }
        m_socket->write(SyncProtocol::hello(m_mode, m_handshake));
        m_helloSent = true;
    } else if (mode != m_mode) {
        fail(QStringLiteral("Réponse inattendue de l'autre appareil."));
        return false;
    }
    if (!SyncProtocol::sessionKeys(m_psk, m_mode, m_initiator, m_handshake, theirPublic, theirRandom, &m_keys)) {
        fail(QStringLiteral("Clé de l'autre appareil inutilisable."));
        return false;
    }
    m_psk.clear();
    m_handshake.secret.clear();
    m_keysReady = true;
    // Key confirmation: the peer can only open this frame with the same key.
    sendFrame(QByteArrayLiteral("{\"t\":\"confirm\"}"));
    return true;
}

void SyncChannel::onReadyRead()
{
    if (!m_socket)
        return;
    m_buffer.append(m_socket->readAll());
    while (!m_done) {
        if (!m_keysReady) {
            if (m_buffer.size() < SyncProtocol::HelloSize)
                return;
            const QByteArray data = m_buffer.left(SyncProtocol::HelloSize);
            m_buffer.remove(0, SyncProtocol::HelloSize);
            if (!handleHello(data))
                return;
            continue;
        }
        if (m_buffer.size() < 4)
            return;
        const quint32 length = qFromBigEndian<quint32>(m_buffer.constData());
        if (length < 16 || length > quint32(SyncProtocol::MaxFrameSize) + 16) {
            fail(QStringLiteral("Message reçu non valide."));
            return;
        }
        if (m_buffer.size() < qsizetype(4 + length))
            return;
        const QByteArray frame = m_buffer.mid(4, length);
        m_buffer.remove(0, 4 + length);
        handleFrame(frame);
    }
}

void SyncChannel::handleFrame(const QByteArray &frame)
{
    QByteArray plain;
    if (!SyncProtocol::openFrame(m_keys.receive, m_receiveCounter++, frame, &plain)) {
        fail(m_confirmed ? QStringLiteral("Message reçu altéré.")
                         : QStringLiteral("L'autre appareil n'a pas la même clé."),
             !m_confirmed);
        return;
    }
    m_timeout.start(IdleTimeout);
    const QJsonObject received = QJsonDocument::fromJson(plain).object();
    Crypto::wipe(plain);
    if (!m_confirmed) {
        if (received.value(QStringLiteral("t")).toString() != QLatin1String("confirm")) {
            fail(QStringLiteral("Réponse inattendue de l'autre appareil."));
            return;
        }
        m_confirmed = true;
        emit ready();
        return;
    }
    emit message(received);
}
