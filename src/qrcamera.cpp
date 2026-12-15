#include "qrcamera.h"

#include "crypto.h"
#include "qrreader.h"

#include <QCoreApplication>
#include <QVideoFrame>
#include <QVideoSink>
#include <QtConcurrent>

// Runtime permissions (Qt 6.5 and later): needed on Android, absent from desktop builds of Qt 6.4.
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QPermissions>
#if QT_CONFIG(permissions)
#define PASSKEEP_CAMERA_PERMISSION 1
#endif
#endif

#include <cstring>

namespace {

constexpr int FrameInterval = 150;     // ms between two decoded frames
constexpr int MessageDuration = 3000;  // ms a "not a key" message stays after the code is gone

bool hasLumaPlane(QVideoFrameFormat::PixelFormat format)
{
    switch (format) {
    case QVideoFrameFormat::Format_YUV420P:
    case QVideoFrameFormat::Format_YUV422P:
    case QVideoFrameFormat::Format_YV12:
    case QVideoFrameFormat::Format_NV12:
    case QVideoFrameFormat::Format_NV21:
    case QVideoFrameFormat::Format_IMC1:
    case QVideoFrameFormat::Format_IMC2:
    case QVideoFrameFormat::Format_IMC3:
    case QVideoFrameFormat::Format_IMC4:
    case QVideoFrameFormat::Format_Y8:
        return true;
    default:
        return false;
    }
}

} // namespace

QrCamera::QrCamera(QObject *parent)
    : QObject(parent)
{
    connect(&m_watcher, &QFutureWatcher<QStringList>::finished, this, &QrCamera::onDecoded);
    m_messageTimer.setSingleShot(true);
    m_messageTimer.setInterval(MessageDuration);
    connect(&m_messageTimer, &QTimer::timeout, this, [this] { setMessage(QString()); });
}

QrCamera::~QrCamera()
{
    watch(nullptr);
    m_watcher.waitForFinished();
}

void QrCamera::requestPermission()
{
#ifdef PASSKEEP_CAMERA_PERMISSION
    const QCameraPermission camera;
    switch (qApp->checkPermission(camera)) {
    case Qt::PermissionStatus::Granted:
        setPermission(Granted);
        return;
    case Qt::PermissionStatus::Denied:
        setPermission(Denied);
        return;
    case Qt::PermissionStatus::Undetermined:
        break;
    }
    qApp->requestPermission(camera, this, [this](const QPermission &result) {
        setPermission(result.status() == Qt::PermissionStatus::Granted ? Granted : Denied);
    });
#else
    setPermission(Granted);
#endif
}

void QrCamera::watch(QObject *videoSink)
{
    if (m_connection)
        disconnect(m_connection);
    m_sink = qobject_cast<QVideoSink *>(videoSink);
    m_done = false;
    setMessage(QString());
    if (m_sink)
        m_connection = connect(m_sink, &QVideoSink::videoFrameChanged, this, &QrCamera::onFrame);
}

QImage QrCamera::lumaOf(const QVideoFrame &source)
{
    QVideoFrame frame = source;
    if (!frame.isValid())
        return {};
    // Most cameras deliver YUV: the first plane is already a grayscale image.
    if (hasLumaPlane(frame.pixelFormat()) && frame.map(QVideoFrame::ReadOnly)) {
        QImage gray(frame.width(), frame.height(), QImage::Format_Grayscale8);
        const uchar *bits = frame.bits(0);
        const int stride = frame.bytesPerLine(0);
        if (bits && stride >= frame.width()) {
            for (int y = 0; y < frame.height(); ++y)
                std::memcpy(gray.scanLine(y), bits + std::size_t(y) * std::size_t(stride), std::size_t(frame.width()));
        } else {
            gray = QImage();
        }
        frame.unmap();
        if (!gray.isNull())
            return gray;
    }
    return frame.toImage().convertToFormat(QImage::Format_Grayscale8);
}

void QrCamera::onFrame(const QVideoFrame &frame)
{
    if (m_done || m_decoding || (m_lastFrame.isValid() && m_lastFrame.elapsed() < FrameInterval))
        return;
    m_lastFrame.start();
    QImage gray = lumaOf(frame);
    if (gray.isNull())
        return;
    m_decoding = true;
    m_watcher.setFuture(QtConcurrent::run([gray]() mutable {
        const QStringList texts = QrReader::decodeGray(gray.constBits(), gray.width(), gray.height(),
                                                       int(gray.bytesPerLine()));
        gray.fill(0);
        return texts;
    }));
}

void QrCamera::onDecoded()
{
    m_decoding = false;
    QStringList texts = m_watcher.result();
    if (texts.isEmpty() || m_done || !m_sink)
        return;
    const QVariantMap key = QrReader::keyFrom(texts);
    for (QString &text : texts)
        Crypto::wipe(text);
    if (key.value(QStringLiteral("ok")).toBool()) {
        m_done = true;
        setMessage(QString());
        emit found(key.value(QStringLiteral("text")).toString());
    } else {
        setMessage(key.value(QStringLiteral("error")).toString());
        m_messageTimer.start();
    }
}

void QrCamera::setPermission(Permission permission)
{
    if (m_permission == permission)
        return;
    m_permission = permission;
    emit permissionChanged();
}

void QrCamera::setMessage(const QString &message)
{
    if (m_message == message)
        return;
    m_message = message;
    emit messageChanged();
}
