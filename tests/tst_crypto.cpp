#include "crypto.h"

#include <QTest>

class TestCrypto : public QObject
{
    Q_OBJECT

private slots:
    void deriveKeyIsDeterministic()
    {
        const Crypto::KdfParams params{8 * 1024, 1, 1};
        const QByteArray salt(Crypto::SaltSize, 'S');
        const Crypto::SecureBuffer password = Crypto::utf8(QStringLiteral("mot de passe"));
        const Crypto::SecureBuffer a = Crypto::deriveKey(password, salt, params);
        const Crypto::SecureBuffer b = Crypto::deriveKey(password, salt, params);
        QCOMPARE(int(a.size()), Crypto::KeySize);
        QVERIFY(std::equal(a.data(), a.data() + a.size(), b.data()));

        const Crypto::SecureBuffer other = Crypto::deriveKey(Crypto::utf8(QStringLiteral("mot de passE")), salt, params);
        QVERIFY(!std::equal(a.data(), a.data() + a.size(), other.data()));
        const Crypto::SecureBuffer otherSalt = Crypto::deriveKey(password, QByteArray(Crypto::SaltSize, 'T'), params);
        QVERIFY(!std::equal(a.data(), a.data() + a.size(), otherSalt.data()));
    }

    void deriveKeyRejectsBadParameters()
    {
        const Crypto::SecureBuffer password = Crypto::utf8(QStringLiteral("x"));
        QVERIFY(Crypto::deriveKey(password, QByteArray(Crypto::SaltSize, 0), {1024, 1, 1}).isEmpty());        // too little memory
        QVERIFY(Crypto::deriveKey(password, QByteArray(Crypto::SaltSize, 0), {4u << 20, 1, 1}).isEmpty());    // 4 GiB
        QVERIFY(Crypto::deriveKey(password, QByteArray(8, 0), {8192, 1, 1}).isEmpty());                       // short salt
    }

    // Same result as the reference implementation of Argon2id (see tests/CMakeLists.txt).
    void argon2idKnownAnswer()
    {
        const QByteArray salt("somesaltsomesalt");
        const Crypto::SecureBuffer key = Crypto::deriveKey(Crypto::utf8(QStringLiteral("password")), salt, {8192, 2, 1});
        const QByteArray hex = QByteArray(reinterpret_cast<const char *>(key.data()), int(key.size())).toHex();
        QCOMPARE(hex, QByteArray(PASSKEEP_ARGON2_KAT));
    }

    void sealAndOpen()
    {
        const Crypto::SecureBuffer key = Crypto::randomKey();
        const QByteArray plain = "identifiants secrets";
        const QByteArray ad = "header";
        const QByteArray sealed = Crypto::seal(key, plain, ad);
        QCOMPARE(sealed.size(), plain.size() + Crypto::SealOverhead);
        QVERIFY(!sealed.contains(plain));

        Crypto::SecureBuffer out;
        QVERIFY(Crypto::open(key, sealed, ad, &out));
        QCOMPARE(QByteArray(reinterpret_cast<const char *>(out.data()), int(out.size())), plain);

        // Two seals of the same text differ (random nonce).
        QVERIFY(Crypto::seal(key, plain, ad) != sealed);
    }

    void openDetectsTampering()
    {
        const Crypto::SecureBuffer key = Crypto::randomKey();
        const QByteArray sealed = Crypto::seal(key, QByteArray("abc"), QByteArray("ad"));
        Crypto::SecureBuffer out;
        for (int i = 0; i < sealed.size(); ++i) {
            QByteArray bad = sealed;
            bad[i] = char(bad.at(i) ^ 0x01);
            QVERIFY2(!Crypto::open(key, bad, QByteArray("ad"), &out), qPrintable(QString::number(i)));
            QVERIFY(out.isEmpty());
        }
        QVERIFY(!Crypto::open(key, sealed, QByteArray("other"), &out));
        QVERIFY(!Crypto::open(Crypto::randomKey(), sealed, QByteArray("ad"), &out));
        QVERIFY(!Crypto::open(key, sealed.left(10), QByteArray("ad"), &out));
    }

    void emptyPlaintext()
    {
        const Crypto::SecureBuffer key = Crypto::randomKey();
        const QByteArray sealed = Crypto::seal(key, QByteArray());
        Crypto::SecureBuffer out;
        QVERIFY(Crypto::open(key, sealed, {}, &out));
        QVERIFY(out.isEmpty());
    }

    void fingerprints()
    {
        const Crypto::SecureBuffer key = Crypto::randomKey();
        QCOMPARE(Crypto::fingerprint(key, "a"), Crypto::fingerprint(key, "a"));
        QVERIFY(Crypto::fingerprint(key, "a") != Crypto::fingerprint(key, "b"));
        QVERIFY(Crypto::fingerprint(key, "a") != Crypto::fingerprint(Crypto::randomKey(), "a"));
    }

    void wipeClearsBytes()
    {
        QByteArray secret("secret");
        const char *data = secret.constData();
        Crypto::wipe(secret);
        QVERIFY(secret.isEmpty());
        Q_UNUSED(data)
        Crypto::SecureBuffer buffer("abc", 3);
        buffer.clear();
        QVERIFY(buffer.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCrypto)
#include "tst_crypto.moc"
