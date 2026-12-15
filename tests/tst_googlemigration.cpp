#include "googlemigration.h"

#include <QTest>

using GoogleMigration::Batch;

// Export in two QR codes, written by the Protocol Buffers encoder of
// tools/make_qr_test_images.py (independent of the reader under test).
static const QString Batch1 = QStringLiteral(
    "otpauth-migration://offline?data=Ci0KCkhlbGxvId6tvu8SEGFsaWNlQGdvb2dsZS5jb20aB0V4YW1wbGUgASgBMAIKNgoUMTIzNDU2Nzg5MDEy"
    "MzQ1Njc4OTASEEdpdEh1YjpmNGp0di1kZXYaBkdpdEh1YiABKAEwAgotCiAxMjM0NTY3ODkwMTIzNDU2Nzg5MDEyMzQ1Njc4OTAxMhIDYm9iIAIoAjAC"
    "EAEYAiAAKLlgTQECAwQ%3D");
static const QString Batch2 = QStringLiteral(
    "otpauth-migration://offline?data=CikKFDEyMzQ1Njc4OTAxMjM0NTY3ODkwEgN2cG4aBENvcnAgASgBMAE4BQopChQxMjM0NTY3ODkwMTIzNDU2"
    "Nzg5MBIDb2xkGgZMZWdhY3kgBCgBMAIKNgoUcmFkaW8ta2V5LTAxMjM%2BPj4%2BPj4SGEZvcnVtIHJhZGlvOnJhZGlvYW1hdGV1ciABKAEwAhABGAIgASi5"
    "YE0BAgME");

class TestGoogleMigration : public QObject
{
    Q_OBJECT

private slots:
    void firstBatch()
    {
        Batch batch;
        QString error;
        QVERIFY2(GoogleMigration::parse(Batch1, &batch, &error), qPrintable(error));
        QCOMPARE(batch.size, 2);
        QCOMPARE(batch.index, 0);
        QCOMPARE(batch.id, 12345);
        QCOMPARE(batch.accounts.size(), 3);

        const Totp::Params &a = batch.accounts.at(0).params;
        QVERIFY(batch.accounts.at(0).usable());
        QCOMPARE(a.issuer, QStringLiteral("Example"));
        QCOMPARE(a.account, QStringLiteral("alice@google.com"));
        QCOMPARE(Totp::base32Encode(a.secret), QStringLiteral("JBSWY3DPEHPK3PXP"));
        QVERIFY(a.isDefault());
        QCOMPARE(Totp::code(a, 1700000000), QStringLiteral("324550"));   // oathtool

        // "GitHub:f4jtv-dev" with issuer GitHub: the prefix is not repeated in the account.
        const Totp::Params &b = batch.accounts.at(1).params;
        QCOMPARE(b.issuer, QStringLiteral("GitHub"));
        QCOMPARE(b.account, QStringLiteral("f4jtv-dev"));
        QCOMPARE(Totp::code(b, 59), QStringLiteral("287082"));            // RFC 6238, 6 digits

        // SHA-256, 8 digits: RFC 6238 vector.
        const Totp::Params &c = batch.accounts.at(2).params;
        QVERIFY(c.issuer.isEmpty());
        QCOMPARE(c.account, QStringLiteral("bob"));
        QCOMPARE(c.algorithm, Totp::Algorithm::Sha256);
        QCOMPARE(c.digits, 8);
        QCOMPARE(Totp::code(c, 1111111109), QStringLiteral("68084774"));
        batch.wipe();
        QVERIFY(batch.accounts.isEmpty());
    }

    void secondBatch()
    {
        Batch batch;
        QVERIFY(GoogleMigration::parse(Batch2, &batch));
        QCOMPARE(batch.index, 1);
        QCOMPARE(batch.id, 12345);
        QCOMPARE(batch.accounts.size(), 3);
        QVERIFY(batch.accounts.at(0).problem.contains(QLatin1String("HOTP")));
        QVERIFY(batch.accounts.at(1).problem.contains(QLatin1String("MD5")));
        // No issuer field: taken from the name.
        const GoogleMigration::Account &d = batch.accounts.at(2);
        QVERIFY(d.usable());
        QCOMPARE(d.params.issuer, QStringLiteral("Forum radio"));
        QCOMPARE(d.params.account, QStringLiteral("radioamateur"));
    }

    void rejected_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("messagePart");
        QTest::newRow("not an export") << QStringLiteral("otpauth://totp/x?secret=JBSWY3DPEHPK3PXP") << QStringLiteral("n'est pas");
        QTest::newRow("no data") << QStringLiteral("otpauth-migration://offline") << QStringLiteral("incomplet");
        QTest::newRow("not base64") << QStringLiteral("otpauth-migration://offline?data=%%%%") << QStringLiteral("illisible");
        // Field 1 announces 45 bytes and the payload stops after 4.
        QTest::newRow("truncated") << QStringLiteral("otpauth-migration://offline?data=Ci0KCkhl") << QStringLiteral("illisible");
        // version 1 only.
        QTest::newRow("no account") << QStringLiteral("otpauth-migration://offline?data=EAE%3D") << QStringLiteral("aucun compte");
    }

    void rejected()
    {
        QFETCH(QString, text);
        QFETCH(QString, messagePart);
        Batch batch;
        QString error;
        QVERIFY(!GoogleMigration::parse(text, &batch, &error));
        QVERIFY2(error.contains(messagePart), qPrintable(error));
        QVERIFY(batch.accounts.isEmpty());
    }

    void plusDecodedAsSpace()
    {
        // Some QR readers turn "+" into a space in the address.
        QString text = Batch2;
        text.replace(QStringLiteral("%2B"), QStringLiteral(" "));
        Batch batch;
        QVERIFY(GoogleMigration::parse(text, &batch));
        QCOMPARE(batch.accounts.size(), 3);
    }
};

QTEST_APPLESS_MAIN(TestGoogleMigration)
#include "tst_googlemigration.moc"
