#include "sync/syncmerge.h"
#include "sync/syncprotocol.h"

#include <QJsonArray>
#include <QTest>

using Crypto::SecureBuffer;
using SyncMerge::Record;
using namespace SyncProtocol;

class TestSyncProtocol : public QObject
{
    Q_OBJECT

private:
    static QByteArray raw(const SecureBuffer &b) { return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size())); }

private slots:
    void pairingCodes()
    {
        QSet<QString> seen;
        for (int i = 0; i < 200; ++i) {
            const QString code = newPairingCode();
            QCOMPARE(code.size(), 12);
            QCOMPARE(normalizeCode(code), code);
            for (const QChar c : code)
                QVERIFY2(!QStringLiteral("01ILO").contains(c), qPrintable(code));
            seen.insert(code);
        }
        QCOMPARE(seen.size(), 200);
        QCOMPARE(normalizeCode(QStringLiteral("abcd-efgh-jkmn")), QStringLiteral("ABCDEFGHJKMN"));
        QCOMPARE(normalizeCode(QStringLiteral(" ab cd ef gh jk mn ")), QStringLiteral("ABCDEFGHJKMN"));
        QVERIFY(normalizeCode(QStringLiteral("ABCD-EFGH-JKM")).isEmpty());     // too short
        QVERIFY(normalizeCode(QStringLiteral("ABCD-EFGH-JKMO")).isEmpty());    // O is not used
        QVERIFY(normalizeCode(QStringLiteral("ABCD-EFGH-JKM1")).isEmpty());
        QCOMPARE(formatCode(QStringLiteral("ABCDEFGHJKMN")), QStringLiteral("ABCD-EFGH-JKMN"));
        // Same code, same key; another code, another key.
        QCOMPARE(raw(pairingKey(QStringLiteral("abcd efgh jkmn"))), raw(pairingKey(QStringLiteral("ABCD-EFGH-JKMN"))));
        QVERIFY(raw(pairingKey(QStringLiteral("ABCDEFGHJKMN"))) != raw(pairingKey(QStringLiteral("ABCDEFGHJKMP"))));
        QVERIFY(raw(pairingKey(QStringLiteral("ABCDEFGHJKMN"))) != raw(pairingBeaconKey(QStringLiteral("ABCDEFGHJKMN"))));
    }

    void pairingTexts()
    {
        const QString text = pairingText(QStringLiteral("ABCD-EFGH-JKMN"), 45833, {QStringLiteral("192.168.1.20"), QStringLiteral("10.0.0.5")});
        QCOMPARE(text, QStringLiteral("passkeep-pair:1:ABCDEFGHJKMN:45833:192.168.1.20,10.0.0.5"));
        QString code;
        QStringList addresses;
        quint16 port = 0;
        QVERIFY(parsePairingText(text, &code, &addresses, &port));
        QCOMPARE(code, QStringLiteral("ABCDEFGHJKMN"));
        QCOMPARE(port, quint16(45833));
        QCOMPARE(addresses, (QStringList{QStringLiteral("192.168.1.20"), QStringLiteral("10.0.0.5")}));
        // A typed code alone.
        QVERIFY(parsePairingText(QStringLiteral("abcd-efgh-jkmn"), &code, &addresses, &port));
        QVERIFY(addresses.isEmpty());
        QCOMPARE(port, quint16(0));
        // Not ours, other version, bad port, junk addresses dropped.
        QVERIFY(!parsePairingText(QStringLiteral("otpauth://totp/x?secret=A"), &code, &addresses, &port));
        QVERIFY(!parsePairingText(QStringLiteral("passkeep-pair:2:ABCDEFGHJKMN:45833:"), &code, &addresses, &port));
        QVERIFY(!parsePairingText(QStringLiteral("passkeep-pair:1:ABCDEFGHJKMN:0:"), &code, &addresses, &port));
        QVERIFY(parsePairingText(QStringLiteral("passkeep-pair:1:ABCDEFGHJKMN:1234:nothing,::1,10.1.2.3"), &code, &addresses, &port));
        QCOMPARE(addresses, QStringList{QStringLiteral("10.1.2.3")});
    }

    void beacons()
    {
        const SecureBuffer group = Crypto::randomKey();
        const SecureBuffer key = beaconKey(group);
        Beacon b;
        b.type = BeaconType::Member;
        b.device = QByteArray(16, '\x42');
        b.port = 45833;
        b.state = QByteArray("12345678");
        b.name = QStringLiteral("Téléphone de Yoann");
        const QByteArray datagram = encodeBeacon(b, key);
        QVERIFY(!datagram.contains("Yoann"));          // sealed
        Beacon out;
        QVERIFY(decodeBeacon(datagram, key, &out));
        QCOMPARE(out.type, BeaconType::Member);
        QCOMPARE(out.device, b.device);
        QCOMPARE(out.port, b.port);
        QCOMPARE(out.state, b.state);
        QCOMPARE(out.name, b.name);
        // Two beacons of the same state look different (random nonce).
        QVERIFY(encodeBeacon(b, key) != datagram);
        // Another group, a modified byte, a truncated datagram.
        QVERIFY(!decodeBeacon(datagram, beaconKey(Crypto::randomKey()), &out));
        QByteArray tampered = datagram;
        tampered[40] = char(tampered.at(40) ^ 1);
        QVERIFY(!decodeBeacon(tampered, key, &out));
        QVERIFY(!decodeBeacon(datagram.left(30), key, &out));
        QVERIFY(!decodeBeacon(QByteArray(200, 'x'), key, &out));
        // Long names are cut to 64 bytes.
        b.name = QString(100, QLatin1Char('n'));
        QVERIFY(decodeBeacon(encodeBeacon(b, key), key, &out));
        QCOMPARE(out.name.size(), 64);
    }

    void handshake()
    {
        const SecureBuffer psk = connectionKey(Crypto::randomKey());
        const Handshake a = Handshake::create();
        const Handshake b = Handshake::create();
        Mode mode;
        QByteArray pub, rnd;
        QVERIFY(parseHello(hello(Mode::Sync, a), &mode, &pub, &rnd));
        QCOMPARE(mode, Mode::Sync);
        QCOMPARE(pub, a.publicKey);
        QCOMPARE(rnd, a.random);
        QVERIFY(!parseHello(hello(Mode::Sync, a).left(20), &mode, &pub, &rnd));

        SessionKeys ka, kb;
        QVERIFY(sessionKeys(psk, Mode::Sync, true, a, b.publicKey, b.random, &ka));
        QVERIFY(sessionKeys(psk, Mode::Sync, false, b, a.publicKey, a.random, &kb));
        QCOMPARE(raw(ka.send), raw(kb.receive));
        QCOMPARE(raw(ka.receive), raw(kb.send));
        QVERIFY(raw(ka.send) != raw(ka.receive));

        // Frames: in order, with the right key only, and not modified.
        const QByteArray f0 = sealFrame(ka.send, 0, QByteArray("bonjour"));
        const QByteArray f1 = sealFrame(ka.send, 1, QByteArray("au revoir"));
        QByteArray plain;
        QVERIFY(openFrame(kb.receive, 0, f0, &plain));
        QCOMPARE(plain, QByteArray("bonjour"));
        QVERIFY(!openFrame(kb.receive, 0, f1, &plain));   // replayed or reordered
        QVERIFY(openFrame(kb.receive, 1, f1, &plain));
        QByteArray bad = f0;
        bad[0] = char(bad.at(0) ^ 1);
        QVERIFY(!openFrame(kb.receive, 0, bad, &plain));

        // Another pre-shared key (wrong pairing code), or another mode: other keys.
        SessionKeys wrong;
        QVERIFY(sessionKeys(connectionKey(Crypto::randomKey()), Mode::Sync, false, b, a.publicKey, a.random, &wrong));
        QVERIFY(!openFrame(wrong.receive, 0, f0, &plain));
        QVERIFY(sessionKeys(psk, Mode::Pair, false, b, a.publicKey, a.random, &wrong));
        QVERIFY(!openFrame(wrong.receive, 0, f0, &plain));
        // A low-order public key is refused.
        QVERIFY(!sessionKeys(psk, Mode::Sync, true, a, QByteArray(32, '\0'), b.random, &wrong));
    }

    void mergeRule()
    {
        const Record older{QStringLiteral("x"), 1000, false, QByteArray(16, 'a')};
        const Record newer{QStringLiteral("x"), 2000, false, QByteArray(16, 'a')};
        const Record deleted{QStringLiteral("x"), 1000, true, QByteArray(16, 'a')};
        const Record other{QStringLiteral("x"), 1000, false, QByteArray(16, 'b')};
        QVERIFY(SyncMerge::compare(newer, older) > 0);
        QVERIFY(SyncMerge::compare(older, newer) < 0);
        QVERIFY(SyncMerge::compare(deleted, older) > 0);       // same time: deletion wins
        QVERIFY(SyncMerge::compare(other, older) > 0);         // then the greater digest
        QVERIFY(SyncMerge::compare(older, other) < 0);
        QCOMPARE(SyncMerge::compare(older, older), 0);
    }

    void plansAndTags()
    {
        const SecureBuffer key = digestKey(Crypto::randomKey());
        const QVector<Record> mine{
            {QStringLiteral("a"), 1000, false, QByteArray(16, 'a')},   // same on both
            {QStringLiteral("b"), 3000, false, QByteArray(16, 'b')},   // newer here
            {QStringLiteral("c"), 1000, false, QByteArray(16, 'c')},   // older here
            {QStringLiteral("d"), 1000, false, QByteArray(16, 'd')},   // only here
            {QStringLiteral("e"), 5000, true, QByteArray(16, 'e')},    // deleted here, later
        };
        const QVector<Record> theirs{
            {QStringLiteral("a"), 1000, false, QByteArray(16, 'a')},
            {QStringLiteral("b"), 2000, false, QByteArray(16, 'B')},
            {QStringLiteral("c"), 4000, false, QByteArray(16, 'C')},
            {QStringLiteral("e"), 2000, false, QByteArray(16, 'E')},
            {QStringLiteral("f"), 1000, false, QByteArray(16, 'f')},   // only there
        };
        QCOMPARE(idsToSend(mine, theirs), (QStringList{QStringLiteral("b"), QStringLiteral("d"), QStringLiteral("e")}));
        QCOMPARE(idsToSend(theirs, mine), (QStringList{QStringLiteral("c"), QStringLiteral("f")}));

        // The tag ignores the order of the records and changes with any of them.
        QVector<Record> shuffled = mine;
        std::reverse(shuffled.begin(), shuffled.end());
        QCOMPARE(stateTag(mine, key), stateTag(shuffled, key));
        QCOMPARE(stateTag(mine, key).size(), StateTagSize);
        QVector<Record> changed = mine;
        changed[2].time += 1;
        QVERIFY(stateTag(changed, key) != stateTag(mine, key));
        QVERIFY(stateTag(mine, digestKey(Crypto::randomKey())) != stateTag(mine, key));

        // Records survive the manifest message.
        QCOMPARE(recordsFromJson(recordsToJson(mine)), mine);
    }
};

QTEST_APPLESS_MAIN(TestSyncProtocol)
#include "tst_syncprotocol.moc"
