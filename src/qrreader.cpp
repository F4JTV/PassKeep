#include "qrreader.h"

#include "crypto.h"
#include "fileio.h"
#include "googlemigration.h"
#include "totp.h"

#include <QClipboard>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QtConcurrent>

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

extern "C" {
#include "quirc.h"
#include "quirc_internal.h"
}

namespace {

constexpr qint64 MaxPixels = 16 * 1024 * 1024;   // larger images are scaled down first
constexpr int MagnifyBelow = 1200;               // small images are also tried at twice the size
constexpr qint64 MaxFileSize = 32 * 1024 * 1024;

struct QuircDeleter
{
    void operator()(quirc *q) const
    {
        // The thresholded image still shows the code: cleared before it is freed.
        if (q->image)
            Crypto::wipe(q->image, std::size_t(q->w) * std::size_t(q->h));
#if !QUIRC_PIXEL_ALIAS_IMAGE
        if (q->pixels)
            Crypto::wipe(q->pixels, std::size_t(q->w) * std::size_t(q->h) * sizeof(quirc_pixel_t));
#endif
        quirc_destroy(q);
    }
};

// One quirc pass over grayscale pixels; invert reads light codes on a dark background.
QStringList scan(const uchar *pixels, int width, int height, int bytesPerLine, bool invert)
{
    std::unique_ptr<quirc, QuircDeleter> q(quirc_new());
    if (!q || quirc_resize(q.get(), width, height) < 0)
        return {};
    int w = 0, h = 0;
    uint8_t *buffer = quirc_begin(q.get(), &w, &h);
    for (int y = 0; y < height; ++y) {
        const uchar *in = pixels + std::size_t(y) * std::size_t(bytesPerLine);
        uint8_t *out = buffer + std::size_t(y) * std::size_t(width);
        if (invert) {
            for (int x = 0; x < width; ++x)
                out[x] = uint8_t(255 - in[x]);
        } else {
            std::memcpy(out, in, std::size_t(width));
        }
    }
    quirc_end(q.get());

    QStringList texts;
    const int count = quirc_count(q.get());
    for (int i = 0; i < count; ++i) {
        quirc_code code;
        quirc_data data;
        quirc_extract(q.get(), i, &code);
        quirc_decode_error_t error = quirc_decode(&code, &data);
        if (error == QUIRC_ERROR_DATA_ECC) {
            // Seen in a mirror (front camera, flipped screenshot).
            quirc_flip(&code);
            error = quirc_decode(&code, &data);
        }
        if (error == QUIRC_SUCCESS && data.payload_len > 0) {
            const QString text = QString::fromUtf8(reinterpret_cast<const char *>(data.payload), data.payload_len);
            if (!texts.contains(text))
                texts.append(text);
        }
        Crypto::wipe(&data, sizeof data);
        Crypto::wipe(&code, sizeof code);
    }
    return texts;
}

QImage opaqueGray(const QImage &source)
{
    QImage image = source;
    if (qint64(image.width()) * image.height() > MaxPixels) {
        const double scale = std::sqrt(double(MaxPixels) / (double(image.width()) * image.height()));
        image = image.scaled(int(image.width() * scale), int(image.height() * scale), Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }
    if (image.hasAlphaChannel()) {
        // A transparent background reads as black: the code would disappear.
        QImage flat(image.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter painter(&flat);
        painter.drawImage(0, 0, image);
        painter.end();
        image = flat;
    }
    return image.convertToFormat(QImage::Format_Grayscale8);
}

} // namespace

QrReader::QrReader(QObject *parent)
    : QObject(parent)
{
}

bool QrReader::cameraAvailable() const
{
#ifdef PASSKEEP_QR_CAMERA
    return true;
#else
    return false;
#endif
}

bool QrReader::screenAvailable() const
{
#if defined(Q_OS_WIN)
    return true;
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    // Under Wayland (even through XWayland) the windows of other applications cannot be read.
    return QGuiApplication::platformName() == QLatin1String("xcb") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
           && qEnvironmentVariable("XDG_SESSION_TYPE") != QLatin1String("wayland");
#else
    return false;
#endif
}

QStringList QrReader::decodeGray(const uchar *pixels, int width, int height, int bytesPerLine)
{
    if (!pixels || width <= 0 || height <= 0)
        return {};
    QStringList texts = scan(pixels, width, height, bytesPerLine, false);
    if (texts.isEmpty())
        texts = scan(pixels, width, height, bytesPerLine, true);
    if (texts.isEmpty() && qMax(width, height) < MagnifyBelow) {
        // Codes with modules of one or two pixels are found more easily at twice the size.
        const int w2 = width * 2, h2 = height * 2;
        std::vector<uchar> big(std::size_t(w2) * std::size_t(h2));
        for (int y = 0; y < h2; ++y) {
            const uchar *in = pixels + std::size_t(y / 2) * std::size_t(bytesPerLine);
            uchar *out = big.data() + std::size_t(y) * std::size_t(w2);
            for (int x = 0; x < w2; ++x)
                out[x] = in[x / 2];
        }
        texts = scan(big.data(), w2, h2, w2, false);
        if (texts.isEmpty())
            texts = scan(big.data(), w2, h2, w2, true);
        Crypto::wipe(big.data(), big.size());
    }
    return texts;
}

QStringList QrReader::decode(const QImage &image)
{
    if (image.isNull())
        return {};
    QImage gray = opaqueGray(image);
    const QStringList texts = decodeGray(gray.constBits(), gray.width(), gray.height(), int(gray.bytesPerLine()));
    if (gray.isDetached())
        gray.fill(0);
    return texts;
}

QVariantMap QrReader::keyFrom(const QStringList &texts)
{
    QString problem;
    QString migration;
    for (const QString &raw : texts) {
        const QString text = raw.trimmed();
        if (text.startsWith(QLatin1String("otpauth://"), Qt::CaseInsensitive)
            || text.startsWith(QLatin1String("steam://"), Qt::CaseInsensitive)) {
            Totp::Params params;
            QString error;
            if (Totp::parse(text, &params, &error)) {
                params.wipe();
                return {{QStringLiteral("ok"), true}, {QStringLiteral("kind"), QStringLiteral("key")},
                        {QStringLiteral("text"), text}};
            }
            problem = error;
        } else if (GoogleMigration::isMigration(text) && migration.isEmpty()) {
            migration = text;
        } else if (text.startsWith(QLatin1String("passkeep-pair:"), Qt::CaseInsensitive)) {
            // Sync pairing code of another Passkeep.
            return {{QStringLiteral("ok"), true}, {QStringLiteral("kind"), QStringLiteral("pairing")},
                    {QStringLiteral("text"), text}};
        }
    }
    // An export of Google Authenticator: read by the caller (one or several accounts).
    if (!migration.isEmpty())
        return {{QStringLiteral("ok"), true}, {QStringLiteral("kind"), QStringLiteral("migration")},
                {QStringLiteral("text"), migration}};
    const QString message = !problem.isEmpty()
                                ? problem
                                : QStringLiteral("Ce QR code ne contient pas de clé de double authentification.");
    return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), message}};
}

void QrReader::readFile(const QUrl &file)
{
    if (m_busy)
        return;
    QByteArray bytes;
    QString error;
    if (!FileIO::read(file, &bytes, &error, MaxFileSize)) {
        fail(error);
        return;
    }
    QImage image = QImage::fromData(bytes);
    Crypto::wipe(bytes);
    if (image.isNull()) {
        fail(QStringLiteral("Ce fichier n'est pas une image lisible (PNG ou JPEG)."));
        return;
    }
    decodeLater({image}, QStringLiteral("Aucun QR code n'a été trouvé dans l'image."));
}

void QrReader::readClipboard()
{
    if (m_busy)
        return;
    QClipboard *clipboard = QGuiApplication::clipboard();
    const QImage image = clipboard->image();
    if (image.isNull()) {
        // The address itself may have been copied ("copy the setup key" links).
        QString text = clipboard->text().trimmed();
        if (text.startsWith(QLatin1String("otpauth"), Qt::CaseInsensitive)
            || text.startsWith(QLatin1String("steam://"), Qt::CaseInsensitive)) {
            const QVariantMap result = keyFrom({text});
            Crypto::wipe(text);
            emit finished(result);
            return;
        }
        Crypto::wipe(text);
        fail(QStringLiteral("Le presse-papiers ne contient pas d'image. Copiez d'abord une capture du QR code "
                            "(touches Windows + Maj + S sous Windows, Impr. écran sous Ubuntu), puis réessayez."));
        return;
    }
    decodeLater({image}, QStringLiteral("Aucun QR code n'a été trouvé dans l'image du presse-papiers : "
                                        "la capture doit montrer le QR code en entier."));
}

void QrReader::readScreen()
{
    if (m_busy)
        return;
    QList<QImage> images;
    if (screenAvailable()) {
        const auto screens = QGuiApplication::screens();
        for (QScreen *screen : screens) {
            const QPixmap shot = screen->grabWindow(0);
            if (!shot.isNull())
                images.append(shot.toImage());
        }
    }
    if (images.isEmpty()) {
        fail(QStringLiteral("L'écran ne peut pas être lu ici : faites une capture du QR code et utilisez "
                            "« Coller une capture d'écran »."));
        return;
    }
    decodeLater(images, QStringLiteral("Aucun QR code n'a été trouvé à l'écran : affichez-le en entier, sans "
                                       "fenêtre devant, puis réessayez."));
}

void QrReader::decodeLater(QList<QImage> images, const QString &noCodeMessage)
{
    setBusy(true);
    auto *watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcher<QStringList>::finished, this, [this, watcher, noCodeMessage] {
        QStringList texts = watcher->result();
        watcher->deleteLater();
        setBusy(false);
        if (texts.isEmpty()) {
            fail(noCodeMessage);
            return;
        }
        const QVariantMap result = keyFrom(texts);
        for (QString &text : texts)
            Crypto::wipe(text);
        emit finished(result);
    });
    watcher->setFuture(QtConcurrent::run([images = std::move(images)]() mutable {
        QStringList texts;
        for (QImage &image : images) {
            for (const QString &text : decode(image)) {
                if (!texts.contains(text))
                    texts.append(text);
            }
            if (image.isDetached())
                image.fill(0);
        }
        return texts;
    }));
}

void QrReader::fail(const QString &message)
{
    emit finished({{QStringLiteral("ok"), false}, {QStringLiteral("error"), message}});
}

void QrReader::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}
