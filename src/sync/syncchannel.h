// One encrypted connection of the local network sync (see syncprotocol.h), on either side:
// hello exchange, session keys, then JSON messages in sealed frames. The first frame of each side
// is a confirmation; ready() is emitted once the peer's confirmation has been opened, so nothing
// else is sent to a peer that has not proved it holds the key.
#pragma once

#include "crypto.h"
#include "syncprotocol.h"

#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

class QTcpSocket;

class SyncChannel : public QObject
{
    Q_OBJECT

public:
    // Key of a mode on the server side; an empty buffer refuses the connection.
    using KeyProvider = std::function<Crypto::SecureBuffer(SyncProtocol::Mode)>;

    // Server side, for a socket accepted by a QTcpServer (the channel takes it over).
    SyncChannel(QTcpSocket *socket, KeyProvider keys, QObject *parent = nullptr);
    // Client side: call connectTo().
    SyncChannel(SyncProtocol::Mode mode, const Crypto::SecureBuffer &psk, QObject *parent = nullptr);
    ~SyncChannel() override;

    void connectTo(const QHostAddress &address, quint16 port);
    void send(const QJsonObject &message);
    // Closes after the frames already queued are written.
    void close();

    SyncProtocol::Mode mode() const { return m_mode; }
    bool isInitiator() const { return m_initiator; }
    QHostAddress peerAddress() const;

signals:
    // Both sides hold the key: messages can flow.
    void ready();
    void message(const QJsonObject &message);
    // Ended by an error. wrongKey: the peer does not hold the same key (pairing code, group).
    void failed(const QString &reason, bool wrongKey);
    // Ended normally.
    void finished();

private:
    void setup();
    void onReadyRead();
    void onDisconnected();
    void fail(const QString &reason, bool wrongKey = false);
    void sendFrame(const QByteArray &plain);
    bool handleHello(const QByteArray &data);
    void handleFrame(const QByteArray &frame);

    QPointer<QTcpSocket> m_socket;
    KeyProvider m_keyProvider;
    SyncProtocol::Mode m_mode = SyncProtocol::Mode::Sync;
    bool m_initiator = false;
    Crypto::SecureBuffer m_psk;
    SyncProtocol::Handshake m_handshake;
    SyncProtocol::SessionKeys m_keys;
    QByteArray m_buffer;
    quint64 m_sendCounter = 0;
    quint64 m_receiveCounter = 0;
    bool m_helloSent = false;
    bool m_keysReady = false;
    bool m_confirmed = false;
    bool m_done = false;
    QTimer m_timeout;
};
