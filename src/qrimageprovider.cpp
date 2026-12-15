#include "qrimageprovider.h"

#include "qrcodegen.hpp"

#include <QPainter>
#include <QUrl>

QrImageProvider::QrImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QImage QrImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    const QByteArray text = QUrl::fromPercentEncoding(id.toUtf8()).toUtf8();
    QImage image;
    try {
        const qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(text.constData(), qrcodegen::QrCode::Ecc::MEDIUM);
        const int modules = qr.getSize() + 8;
        const int wanted = qMax(requestedSize.width(), requestedSize.height());
        const int scale = qMax(1, wanted > 0 ? wanted / modules : 8);
        image = QImage(modules * scale, modules * scale, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        for (int y = 0; y < qr.getSize(); ++y) {
            for (int x = 0; x < qr.getSize(); ++x) {
                if (qr.getModule(x, y))
                    painter.fillRect((x + 4) * scale, (y + 4) * scale, scale, scale, Qt::black);
            }
        }
    } catch (const std::exception &) {
        image = QImage(1, 1, QImage::Format_RGB32);
        image.fill(Qt::white);
    }
    if (size)
        *size = image.size();
    return image;
}
