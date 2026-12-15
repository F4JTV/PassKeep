#include "totp.h"

#include <QTest>

using Totp::Algorithm;

class TestTotp : public QObject
{
    Q_OBJECT

private slots:
    void base32Vectors_data()
    {
        // RFC 4648, section 10 (without padding).
        QTest::addColumn<QByteArray>("plain");
        QTest::addColumn<QString>("encoded");
        QTest::newRow("empty") << QByteArray() << QString();
        QTest::newRow("f") << QByteArray("f") << QStringLiteral("MY");
        QTest::newRow("fo") << QByteArray("fo") << QStringLiteral("MZXQ");
        QTest::newRow("foo") << QByteArray("foo") << QStringLiteral("MZXW6");
        QTest::newRow("foob") << QByteArray("foob") << QStringLiteral("MZXW6YQ");
        QTest::newRow("fooba") << QByteArray("fooba") << QStringLiteral("MZXW6YTB");
        QTest::newRow("foobar") << QByteArray("foobar") << QStringLiteral("MZXW6YTBOI");
    }

    void base32Vectors()
    {
        QFETCH(QByteArray, plain);
        QFETCH(QString, encoded);
        QCOMPARE(Totp::base32Encode(plain), encoded);
        QByteArray decoded;
        QVERIFY(Totp::base32Decode(encoded, &decoded));
        QCOMPARE(decoded, plain);
    }

    void base32Tolerance()
    {
        QByteArray decoded;
        QVERIFY(Totp::base32Decode(QStringLiteral("mzxw 6ytb-oi=="), &decoded));
        QCOMPARE(decoded, QByteArray("foobar"));
        QVERIFY(!Totp::base32Decode(QStringLiteral("MZXW1"), &decoded));   // 1 is not Base32
        QVERIFY(decoded.isEmpty());
        QVERIFY(!Totp::base32Decode(QStringLiteral("MZXW6!"), &decoded));
    }

    void hotpRfc4226()
    {
        // RFC 4226, appendix D.
        const QByteArray key("12345678901234567890");
        const char *expected[] = {"755224", "287082", "359152", "969429", "338314",
                                  "254676", "287922", "162583", "399871", "520489"};
        for (int i = 0; i < 10; ++i)
            QCOMPARE(Totp::hotp(key, quint64(i), Algorithm::Sha1, 6), QString::fromLatin1(expected[i]));
    }

    void totpRfc6238_data()
    {
        // RFC 6238, appendix B: 8 digits, 30 seconds.
        QTest::addColumn<int>("algorithm");
        QTest::addColumn<qint64>("time");
        QTest::addColumn<QString>("code");
        const qint64 times[] = {59, 1111111109, 1111111111, 1234567890, 2000000000, 20000000000};
        const char *sha1[] = {"94287082", "07081804", "14050471", "89005924", "69279037", "65353130"};
        const char *sha256[] = {"46119246", "68084774", "67062674", "91819424", "90698825", "77737706"};
        const char *sha512[] = {"90693936", "25091201", "99943326", "93441116", "38618901", "47863826"};
        for (int i = 0; i < 6; ++i) {
            QTest::addRow("sha1 %lld", times[i]) << int(Algorithm::Sha1) << times[i] << QString::fromLatin1(sha1[i]);
            QTest::addRow("sha256 %lld", times[i]) << int(Algorithm::Sha256) << times[i] << QString::fromLatin1(sha256[i]);
            QTest::addRow("sha512 %lld", times[i]) << int(Algorithm::Sha512) << times[i] << QString::fromLatin1(sha512[i]);
        }
    }

    void totpRfc6238()
    {
        QFETCH(int, algorithm);
        QFETCH(qint64, time);
        QFETCH(QString, code);
        Totp::Params p;
        p.algorithm = Algorithm(algorithm);
        p.digits = 8;
        switch (p.algorithm) {
        case Algorithm::Sha1:
            p.secret = "12345678901234567890";
            break;
        case Algorithm::Sha256:
            p.secret = "12345678901234567890123456789012";
            break;
        case Algorithm::Sha512:
            p.secret = "1234567890123456789012345678901234567890123456789012345678901234";
            break;
        }
        QCOMPARE(Totp::code(p, time), code);
    }

    void googleAuthenticatorUri()
    {
        // Example of the Google Authenticator key URI format; codes checked with oathtool.
        Totp::Params p;
        QString error;
        QVERIFY(Totp::parse(QStringLiteral("otpauth://totp/Example:alice@google.com?secret=JBSWY3DPEHPK3PXP&issuer=Example"),
                            &p, &error));
        QCOMPARE(p.issuer, QStringLiteral("Example"));
        QCOMPARE(p.account, QStringLiteral("alice@google.com"));
        QVERIFY(p.isDefault());
        QCOMPARE(Totp::code(p, 59), QStringLiteral("996554"));
        QCOMPARE(Totp::code(p, 1111111109), QStringLiteral("071271"));
        QCOMPARE(Totp::code(p, 1700000000), QStringLiteral("324550"));
        QCOMPARE(Totp::remaining(p, 1700000000), 10);
        QCOMPARE(Totp::editableForm(p), QStringLiteral("JBSW Y3DP EHPK 3PXP"));
        QCOMPARE(Totp::toUri(p),
                 QStringLiteral("otpauth://totp/Example:alice@google.com?secret=JBSWY3DPEHPK3PXP&issuer=Example"));
    }

    void uriWithSettings()
    {
        Totp::Params p;
        QVERIFY(Totp::parse(QStringLiteral("otpauth://TOTP/ACME%20Co:john%20doe?Secret=jbswy3dpehpk3pxp"
                                           "&algorithm=SHA256&digits=8&period=60"), &p));
        QCOMPARE(p.issuer, QStringLiteral("ACME Co"));
        QCOMPARE(p.account, QStringLiteral("john doe"));
        QCOMPARE(p.algorithm, Algorithm::Sha256);
        QCOMPARE(p.digits, 8);
        QCOMPARE(p.period, 60);
        QCOMPARE(Totp::code(p, 1700000000), QStringLiteral("71205722"));   // oathtool --totp=sha256 -d 8 -s 60
        // The canonical URI reads back to the same settings.
        const QString uri = Totp::toUri(p);
        QCOMPARE(uri, QStringLiteral("otpauth://totp/ACME%20Co:john%20doe?secret=JBSWY3DPEHPK3PXP&issuer=ACME%20Co"
                                     "&algorithm=SHA256&digits=8&period=60"));
        QCOMPARE(Totp::editableForm(p), uri);
        Totp::Params again;
        QVERIFY(Totp::parse(uri, &again));
        QCOMPARE(again.secret, p.secret);
        QCOMPARE(again.issuer, p.issuer);
        QCOMPARE(Totp::code(again, 1700000000), QStringLiteral("71205722"));
    }

    void bareKeys()
    {
        Totp::Params p;
        QVERIFY(Totp::parse(QStringLiteral("  jbsw y3dp ehpk 3pxp "), &p));
        QVERIFY(p.isDefault());
        QVERIFY(p.issuer.isEmpty());
        QCOMPARE(Totp::code(p, 59), QStringLiteral("996554"));
    }

    void steamGuard()
    {
        // Steam alphabet, computed with an independent implementation.
        Totp::Params p;
        QVERIFY(Totp::parse(QStringLiteral("otpauth://totp/Steam:gamer?secret=JBSWY3DPEHPK3PXP&issuer=Steam&encoder=steam"), &p));
        QVERIFY(p.steam);
        QCOMPARE(p.digits, 5);
        QCOMPARE(Totp::code(p, 59), QStringLiteral("2YXGV"));
        QCOMPARE(Totp::code(p, 1111111109), QStringLiteral("CWDGV"));
        QCOMPARE(Totp::code(p, 1700000000), QStringLiteral("2KM2P"));
        QCOMPARE(Totp::grouped(QStringLiteral("2KM2P")), QStringLiteral("2KM2P"));

        Totp::Params q;
        QVERIFY(Totp::parse(QStringLiteral("steam://JBSWY3DPEHPK3PXP"), &q));
        QVERIFY(q.steam);
        QCOMPARE(Totp::code(q, 59), QStringLiteral("2YXGV"));
        QVERIFY(Totp::toUri(q).contains(QLatin1String("encoder=steam")));
    }

    void rejected_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("messagePart");
        QTest::newRow("empty") << QStringLiteral("  ") << QStringLiteral("Indiquez");
        QTest::newRow("bad char") << QStringLiteral("JBSWY3DPEHPK3PX1") << QStringLiteral("caractères");
        QTest::newRow("too short") << QStringLiteral("JBSW") << QStringLiteral("trop courte");
        QTest::newRow("hotp") << QStringLiteral("otpauth://hotp/x?secret=JBSWY3DPEHPK3PXP&counter=1") << QStringLiteral("HOTP");
        QTest::newRow("no secret") << QStringLiteral("otpauth://totp/x?issuer=y") << QStringLiteral("secret");
        QTest::newRow("algorithm") << QStringLiteral("otpauth://totp/x?secret=JBSWY3DPEHPK3PXP&algorithm=MD5") << QStringLiteral("MD5");
        QTest::newRow("digits") << QStringLiteral("otpauth://totp/x?secret=JBSWY3DPEHPK3PXP&digits=4") << QStringLiteral("chiffres");
        QTest::newRow("period") << QStringLiteral("otpauth://totp/x?secret=JBSWY3DPEHPK3PXP&period=0") << QStringLiteral("Période");
        QTest::newRow("other uri") << QStringLiteral("otpauth://foo/x?secret=JBSWY3DPEHPK3PXP") << QStringLiteral("otpauth");
    }

    void rejected()
    {
        QFETCH(QString, text);
        QFETCH(QString, messagePart);
        Totp::Params p;
        QString error;
        QVERIFY(!Totp::parse(text, &p, &error));
        QVERIFY2(error.contains(messagePart), qPrintable(error));
        QVERIFY(p.secret.isEmpty());
    }

    void grouping()
    {
        QCOMPARE(Totp::grouped(QStringLiteral("123456")), QStringLiteral("123 456"));
        QCOMPARE(Totp::grouped(QStringLiteral("1234567")), QStringLiteral("123 4567"));
        QCOMPARE(Totp::grouped(QStringLiteral("12345678")), QStringLiteral("1234 5678"));
    }
};

QTEST_APPLESS_MAIN(TestTotp)
#include "tst_totp.moc"
