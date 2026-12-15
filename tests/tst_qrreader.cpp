#include "qrreader.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QSignalSpy>
#include <QTest>

#include <functional>

// Images made by tools/make_qr_test_images.py.
static QString dataFile(const char *name)
{
    return QStringLiteral(PASSKEEP_TEST_DATA "/") + QLatin1String(name);
}

static const QString Key = QStringLiteral("otpauth://totp/Example:alice@google.com?secret=JBSWY3DPEHPK3PXP&issuer=Example");

class TestQrReader : public QObject
{
    Q_OBJECT

private:
    static QVariantMap read(QrReader &reader, const std::function<void()> &start)
    {
        QSignalSpy spy(&reader, &QrReader::finished);
        start();
        if (spy.isEmpty() && !spy.wait(10000))
            return {{QStringLiteral("error"), QStringLiteral("timeout")}};
        return spy.at(0).at(0).toMap();
    }

private slots:
    void decodesKeys_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("screenshot of a page") << dataFile("qr_screenshot.png");
        QTest::newRow("dark mode") << dataFile("qr_dark.png");
        QTest::newRow("photo of a screen") << dataFile("qr_photo.jpg");
        QTest::newRow("transparent background") << dataFile("qr_transparent.png");
        QTest::newRow("two-pixel modules") << dataFile("qr_small.png");
        QTest::newRow("mirrored") << dataFile("qr_mirrored.png");
    }

    void decodesKeys()
    {
        QFETCH(QString, file);
        const QImage image(file);
        QVERIFY2(!image.isNull(), qPrintable(file));
        const QStringList texts = QrReader::decode(image);
        QCOMPARE(texts, QStringList{Key});
        const QVariantMap key = QrReader::keyFrom(texts);
        QVERIFY(key.value(QStringLiteral("ok")).toBool());
        QCOMPARE(key.value(QStringLiteral("text")).toString(), Key);
        QCOMPARE(key.value(QStringLiteral("kind")).toString(), QStringLiteral("key"));
    }

    void otherCodes()
    {
        QCOMPARE(QrReader::decode(QImage(dataFile("no_qr.png"))), QStringList());
        QCOMPARE(QrReader::decode(QImage()), QStringList());

        QVariantMap r = QrReader::keyFrom(QrReader::decode(QImage(dataFile("qr_url.png"))));
        QVERIFY(!r.value(QStringLiteral("ok")).toBool());
        QCOMPARE(r.value(QStringLiteral("error")).toString(),
                 QStringLiteral("Ce QR code ne contient pas de clé de double authentification."));

        // Exports of Google Authenticator are handed over as such.
        r = QrReader::keyFrom(QrReader::decode(QImage(dataFile("ga_export_1.png"))));
        QVERIFY(r.value(QStringLiteral("ok")).toBool());
        QCOMPARE(r.value(QStringLiteral("kind")).toString(), QStringLiteral("migration"));
        QVERIFY(r.value(QStringLiteral("text")).toString().startsWith(QLatin1String("otpauth-migration://offline?data=")));

        r = QrReader::keyFrom(QrReader::decode(QImage(dataFile("qr_hotp.png"))));
        QVERIFY(!r.value(QStringLiteral("ok")).toBool());
        QVERIFY(r.value(QStringLiteral("error")).toString().contains(QLatin1String("HOTP")));

        // A key wins over other codes of the same image.
        r = QrReader::keyFrom({QStringLiteral("https://www.example.com"), Key});
        QCOMPARE(r.value(QStringLiteral("text")).toString(), Key);
    }

    void grayPixels()
    {
        // The camera path: a luma plane with padding at the end of each line.
        const QImage gray = QImage(dataFile("qr_screenshot.png")).convertToFormat(QImage::Format_Grayscale8);
        const int stride = gray.width() + 64;
        QByteArray plane(stride * gray.height(), char(0x7f));
        for (int y = 0; y < gray.height(); ++y)
            memcpy(plane.data() + y * stride, gray.constScanLine(y), size_t(gray.width()));
        QCOMPARE(QrReader::decodeGray(reinterpret_cast<const uchar *>(plane.constData()), gray.width(), gray.height(), stride),
                 QStringList{Key});
    }

    void readFile()
    {
        QrReader reader;
        QVariantMap r = read(reader, [&] { reader.readFile(QUrl::fromLocalFile(dataFile("qr_photo.jpg"))); });
        QVERIFY2(r.value(QStringLiteral("ok")).toBool(), qPrintable(r.value(QStringLiteral("error")).toString()));
        QCOMPARE(r.value(QStringLiteral("text")).toString(), Key);
        QVERIFY(!reader.isBusy());

        r = read(reader, [&] { reader.readFile(QUrl::fromLocalFile(dataFile("no_qr.png"))); });
        QCOMPARE(r.value(QStringLiteral("error")).toString(), QStringLiteral("Aucun QR code n'a été trouvé dans l'image."));

        r = read(reader, [&] { reader.readFile(QUrl::fromLocalFile(QStringLiteral(PASSKEEP_TEST_DATA "/../tst_qrreader.cpp"))); });
        QCOMPARE(r.value(QStringLiteral("error")).toString(), QStringLiteral("Ce fichier n'est pas une image lisible (PNG ou JPEG)."));
    }

    void readClipboard()
    {
        QrReader reader;
        QClipboard *clipboard = QGuiApplication::clipboard();
        clipboard->setImage(QImage(dataFile("qr_screenshot.png")));
        QVariantMap r = read(reader, [&] { reader.readClipboard(); });
        QCOMPARE(r.value(QStringLiteral("text")).toString(), Key);

        // The address copied as text is accepted too.
        clipboard->setText(Key);
        r = read(reader, [&] { reader.readClipboard(); });
        QCOMPARE(r.value(QStringLiteral("text")).toString(), Key);

        clipboard->setText(QStringLiteral("bonjour"));
        r = read(reader, [&] { reader.readClipboard(); });
        QVERIFY(!r.value(QStringLiteral("ok")).toBool());
        QVERIFY(r.value(QStringLiteral("error")).toString().startsWith(QStringLiteral("Le presse-papiers ne contient pas d'image")));
        clipboard->clear();
    }

    void screenNotReadableOffscreen()
    {
        QrReader reader;
        QVERIFY(!reader.screenAvailable());   // offscreen platform of the tests
        const QVariantMap r = read(reader, [&] { reader.readScreen(); });
        QVERIFY(!r.value(QStringLiteral("ok")).toBool());
    }
};

QTEST_MAIN(TestQrReader)
#include "tst_qrreader.moc"
