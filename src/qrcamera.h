// Camera scanner for QR codes (built on Android, or on demand with PASSKEEP_QR_CAMERA): reads
// the frames shown by a QML VideoOutput and decodes them a few times per second in a worker
// thread, with the decoder of QrReader. Stops at the first two-factor key.
#pragma once

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>

class QVideoFrame;
class QVideoSink;

class QrCamera : public QObject
{
    Q_OBJECT
    // Camera access: Unknown until requestPermission() answers.
    Q_PROPERTY(int permission READ permission NOTIFY permissionChanged)
    // Why the last code seen is not usable ("not a two-factor key"...), "" otherwise.
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)

public:
    enum Permission { Unknown = 0, Granted = 1, Denied = 2 };
    Q_ENUM(Permission)

    explicit QrCamera(QObject *parent = nullptr);
    ~QrCamera() override;

    int permission() const { return m_permission; }
    QString message() const { return m_message; }

    // Asks Android for the camera (once; the answer is remembered by the system).
    Q_INVOKABLE void requestPermission();
    // Starts reading the frames of a QVideoSink (VideoOutput.videoSink); null stops.
    Q_INVOKABLE void watch(QObject *videoSink);

signals:
    void permissionChanged();
    void messageChanged();
    // A two-factor key (otpauth:// or steam:// address), or an export of Google Authenticator
    // (otpauth-migration:// address).
    void found(const QString &text);

private:
    void onFrame(const QVideoFrame &frame);
    void onDecoded();
    void setPermission(Permission permission);
    void setMessage(const QString &message);
    static QImage lumaOf(const QVideoFrame &frame);

    QPointer<QVideoSink> m_sink;
    QMetaObject::Connection m_connection;
    QFutureWatcher<QStringList> m_watcher;
    QElapsedTimer m_lastFrame;
    QTimer m_messageTimer;
    Permission m_permission = Unknown;
    QString m_message;
    bool m_decoding = false;
    bool m_done = false;
};
