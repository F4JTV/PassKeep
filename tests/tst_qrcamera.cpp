#include "qrcamera.h"

#include <QImage>
#include <QSignalSpy>
#include <QTest>
#include <QVideoFrame>
#include <QVideoFrameFormat>
#include <QVideoSink>

#include <cstring>

// Frames of a stand-in camera: the scanner is fed through a QVideoSink, as by a VideoOutput.
static QVideoFrame nv12Frame(const QImage &picture)
{
    const QImage gray = picture.convertToFormat(QImage::Format_Grayscale8);
    const int w = gray.width() & ~1, h = gray.height() & ~1;
    QVideoFrame frame(QVideoFrameFormat(QSize(w, h), QVideoFrameFormat::Format_NV12));
    if (!frame.map(QVideoFrame::WriteOnly))
        return {};
    for (int y = 0; y < h; ++y)
        std::memcpy(frame.bits(0) + y * frame.bytesPerLine(0), gray.constScanLine(y), size_t(w));
    for (int y = 0; y < h / 2; ++y)
        std::memset(frame.bits(1) + y * frame.bytesPerLine(1), 128, size_t(w));
    frame.unmap();
    return frame;
}

class TestQrCamera : public QObject
{
    Q_OBJECT

private slots:
    void findsKeyInFrames()
    {
        QrCamera camera;
        QVideoSink sink;
        camera.watch(&sink);
        QSignalSpy found(&camera, &QrCamera::found);

        // Frames without a code, then the photo of a screen.
        const QVideoFrame empty = nv12Frame(QImage(QStringLiteral(PASSKEEP_TEST_DATA "/no_qr.png")));
        QVERIFY(empty.isValid());
        sink.setVideoFrame(empty);
        QTest::qWait(200);
        QVERIFY(found.isEmpty());

        const QVideoFrame photo = nv12Frame(QImage(QStringLiteral(PASSKEEP_TEST_DATA "/qr_photo.jpg")));
        for (int i = 0; i < 20 && found.isEmpty(); ++i) {
            sink.setVideoFrame(photo);
            QTest::qWait(100);
        }
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.at(0).at(0).toString(),
                 QStringLiteral("otpauth://totp/Example:alice@google.com?secret=JBSWY3DPEHPK3PXP&issuer=Example"));

        // Stops after the first key.
        sink.setVideoFrame(photo);
        QTest::qWait(300);
        QCOMPARE(found.size(), 1);
    }

    void reportsOtherCodes()
    {
        QrCamera camera;
        QVideoSink sink;
        camera.watch(&sink);
        QSignalSpy message(&camera, &QrCamera::messageChanged);
        const QVideoFrame url = nv12Frame(QImage(QStringLiteral(PASSKEEP_TEST_DATA "/qr_url.png")));
        for (int i = 0; i < 20 && camera.message().isEmpty(); ++i) {
            sink.setVideoFrame(url);
            QTest::qWait(100);
        }
        QCOMPARE(camera.message(), QStringLiteral("Ce QR code ne contient pas de clé de double authentification."));
        camera.watch(nullptr);
        QVERIFY(camera.message().isEmpty());
    }
};

QTEST_MAIN(TestQrCamera)
#include "tst_qrcamera.moc"
