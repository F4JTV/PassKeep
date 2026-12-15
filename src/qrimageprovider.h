// QR codes drawn for QML: Image { source: "image://qr/" + encodeURIComponent(text) }, black on white
// with the 4-module quiet zone, at the size asked (sourceSize), with the Nayuki generator
// (third_party/qrcodegen).
#pragma once

#include <QQuickImageProvider>

class QrImageProvider : public QQuickImageProvider
{
public:
    QrImageProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
