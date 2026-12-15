// Reads two-factor keys from QR codes, with the quirc decoder (third_party/quirc): in an image
// file (a screenshot, a photo), in an image on the clipboard, or straight from the screen
// (Windows, and Linux under X11). The camera scanner of Android (QrCamera) uses the same decoder.
//
// Only otpauth:// and steam:// contents count as keys, and otpauth-migration:// exports of Google
// Authenticator: any other QR code is reported as such.
// Decoding runs in a worker thread; images are cleared after use (best effort: Qt may keep
// copies, as for any string).
#pragma once

#include <QImage>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

class QrReader : public QObject
{
    Q_OBJECT
    // A camera scanner is built in (Android).
    Q_PROPERTY(bool cameraAvailable READ cameraAvailable CONSTANT)
    // The screen can be read directly (Windows, Linux under X11; not Wayland, Android or macOS).
    Q_PROPERTY(bool screenAvailable READ screenAvailable CONSTANT)
    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)

public:
    explicit QrReader(QObject *parent = nullptr);

    bool cameraAvailable() const;
    bool screenAvailable() const;
    bool isBusy() const { return m_busy; }

    // Texts of all the QR codes found in an image. Tries the image as it is, mirrored codes,
    // light-on-dark codes and, for small images, a magnified copy. Thread-safe.
    static QStringList decode(const QImage &image);
    // Same, for 8-bit grayscale pixels (the camera's luma plane). Thread-safe.
    static QStringList decodeGray(const uchar *pixels, int width, int height, int bytesPerLine);
    // {ok, kind: "key", text} for the first two-factor key among texts, else {ok, kind:
    // "pairing", text} for the sync pairing code of another Passkeep, else {ok, kind:
    // "migration", text} for an export of Google Authenticator, else {ok: false, error}.
    static QVariantMap keyFrom(const QStringList &texts);

    // Each reading ends with finished(result), a map as given by keyFrom().
    Q_INVOKABLE void readFile(const QUrl &file);
    Q_INVOKABLE void readClipboard();
    Q_INVOKABLE void readScreen();

signals:
    void busyChanged();
    void finished(const QVariantMap &result);

private:
    void decodeLater(QList<QImage> images, const QString &noCodeMessage);
    void fail(const QString &message);
    void setBusy(bool busy);

    bool m_busy = false;
};
