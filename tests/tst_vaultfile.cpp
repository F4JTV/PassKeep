#include "vaultfile.h"

#include <QTest>
#include <QtEndian>

namespace {

const Crypto::KdfParams kFast{8 * 1024, 1, 1};

QByteArray makeFile(const QString &password, const QByteArray &json, VaultFile::Header *header = nullptr)
{
    const Crypto::SecureBuffer key = Crypto::randomKey();
    VaultFile::Header h;
    if (VaultFile::makeHeader(VaultFile::Kind::Vault, kFast, Crypto::utf8(password), key, &h) != VaultFile::Error::None)
        return {};
    if (header)
        *header = h;
    return VaultFile::encode(h, key, json);
}

QByteArray text(const Crypto::SecureBuffer &buffer)
{
    return QByteArray(reinterpret_cast<const char *>(buffer.data()), int(buffer.size()));
}

} // namespace

class TestVaultFile : public QObject
{
    Q_OBJECT

private slots:
    void roundTrip()
    {
        const QByteArray json = R"({"entries":[{"service":"Banque","password":"s3cret"}]})";
        const QByteArray file = makeFile(QStringLiteral("maître"), json);
        QVERIFY(file.startsWith("PASSKEEP"));
        QVERIFY(!file.contains("Banque"));
        QVERIFY(!file.contains("s3cret"));

        VaultFile::Header header;
        Crypto::SecureBuffer key, payload;
        QCOMPARE(VaultFile::decrypt(file, Crypto::utf8(QStringLiteral("maître")), &header, &key, &payload),
                 VaultFile::Error::None);
        QCOMPARE(text(payload), json);
        QCOMPARE(header.kdf.memoryKiB, kFast.memoryKiB);
        QCOMPARE(header.kind, VaultFile::Kind::Vault);

        // Re-encoding with the same header and key gives a file that opens with the password.
        const QByteArray again = VaultFile::encode(header, key, QByteArray("{}"));
        QCOMPARE(VaultFile::decrypt(again, Crypto::utf8(QStringLiteral("maître")), &header, &key, &payload),
                 VaultFile::Error::None);
        QCOMPARE(text(payload), QByteArray("{}"));
    }

    void wrongPassword()
    {
        const QByteArray file = makeFile(QStringLiteral("bon"), "{}");
        VaultFile::Header header;
        Crypto::SecureBuffer key, payload;
        QCOMPARE(VaultFile::decrypt(file, Crypto::utf8(QStringLiteral("mauvais")), &header, &key, &payload),
                 VaultFile::Error::WrongPassword);
        QVERIFY(key.isEmpty());
        QVERIFY(payload.isEmpty());
    }

    void sizeIsPadded()
    {
        const QByteArray small = makeFile(QStringLiteral("p"), QByteArray(10, 'a'));
        const QByteArray medium = makeFile(QStringLiteral("p"), QByteArray(400, 'a'));
        QCOMPARE(small.size(), medium.size());
        QCOMPARE((small.size() - VaultFile::HeaderSize - Crypto::SealOverhead) % VaultFile::PaddingBlock, 0);
    }

    void tamperedPayload()
    {
        const QByteArray file = makeFile(QStringLiteral("p"), "{}");
        QByteArray bad = file;
        bad[bad.size() - 1] = char(bad.at(bad.size() - 1) ^ 0x80);
        VaultFile::Header header;
        Crypto::SecureBuffer key, payload;
        QCOMPARE(VaultFile::decrypt(bad, Crypto::utf8(QStringLiteral("p")), &header, &key, &payload),
                 VaultFile::Error::Corrupted);
    }

    void tamperedHeader()
    {
        const QByteArray file = makeFile(QStringLiteral("p"), "{}");
        VaultFile::Header header;
        Crypto::SecureBuffer key, payload;
        // Iterations raised from 1 to 2: the derived key changes, so the data key does not unseal.
        QByteArray bad = file;
        qToLittleEndian<quint32>(2, bad.data() + 16);
        QCOMPARE(VaultFile::decrypt(bad, Crypto::utf8(QStringLiteral("p")), &header, &key, &payload),
                 VaultFile::Error::WrongPassword);
        // Kind changed from vault to backup: authenticated data, rejected.
        bad = file;
        bad[10] = char(2);
        QCOMPARE(VaultFile::decrypt(bad, Crypto::utf8(QStringLiteral("p")), &header, &key, &payload),
                 VaultFile::Error::WrongPassword);
    }

    void invalidFiles()
    {
        VaultFile::Header header;
        QCOMPARE(VaultFile::parseHeader(QByteArray("hello world"), &header), VaultFile::Error::NotPasskeep);
        QCOMPARE(VaultFile::parseHeader(QByteArray(), &header), VaultFile::Error::NotPasskeep);

        const QByteArray file = makeFile(QStringLiteral("p"), "{}");
        QCOMPARE(VaultFile::parseHeader(file.left(60), &header), VaultFile::Error::BadHeader);

        QByteArray future = file;
        qToLittleEndian<quint16>(2, future.data() + 8);
        QCOMPARE(VaultFile::parseHeader(future, &header), VaultFile::Error::UnsupportedVersion);

        // 4 GiB of Argon2 memory is refused before any allocation.
        QByteArray greedy = file;
        qToLittleEndian<quint32>(4u << 20, greedy.data() + 12);
        QCOMPARE(VaultFile::parseHeader(greedy, &header), VaultFile::Error::BadHeader);

        QByteArray unknownKdf = file;
        unknownKdf[11] = char(9);
        QCOMPARE(VaultFile::parseHeader(unknownKdf, &header), VaultFile::Error::BadHeader);
    }
};

QTEST_GUILESS_MAIN(TestVaultFile)
#include "tst_vaultfile.moc"
