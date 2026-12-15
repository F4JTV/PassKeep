#include "appsettings.h"
#include "secureclipboard.h"
#include "sync/syncprotocol.h"
#include "sync/syncservice.h"
#include "vault.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

// Devices of one process synced over localhost: each has its own vault, settings, UDP port and
// TCP port; beacons are also sent to the UDP ports of the others.
struct Device
{
    std::unique_ptr<AppSettings> settings;
    std::unique_ptr<SecureClipboard> clipboard;
    std::unique_ptr<Vault> vault;
    std::unique_ptr<SyncService> sync;
    quint16 udpPort = 0;
};

class TestSync : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    int m_next = 0;
    QList<quint16> m_ports;

    std::unique_ptr<Device> makeDevice(const QString &name)
    {
        auto d = std::make_unique<Device>();
        const QString base = m_dir.filePath(name + QString::number(m_next++));
        d->settings = std::make_unique<AppSettings>(base + QStringLiteral(".ini"));
        d->settings->setSyncDeviceName(name);
        d->clipboard = std::make_unique<SecureClipboard>(d->settings.get());
        d->vault = std::make_unique<Vault>(base + QStringLiteral(".pkv"), d->clipboard.get());
        d->vault->setKdfParams({8 * 1024, 1, 1});
        d->sync = std::make_unique<SyncService>(d->vault.get(), d->settings.get());
        d->udpPort = quint16(46100 + m_next);
        d->sync->setPorts(d->udpPort, 0);
        d->sync->setBeaconInterval(400);
        QSignalSpy created(d->vault.get(), &Vault::createFinished);
        d->vault->create(QStringLiteral("maître"));
        if (!created.wait(10000) || !created.at(0).at(0).toBool())
            return nullptr;
        return d;
    }

    // Beacons of every device reach every other one through localhost.
    static void link(const QList<Device *> &devices)
    {
        for (Device *a : devices) {
            for (Device *b : devices) {
                if (a != b)
                    a->sync->addBeaconTarget(QHostAddress::LocalHost, b->udpPort);
            }
        }
    }

    static QString add(Device &d, const QString &service, const QString &identifier, const QString &password)
    {
        const QVariantMap r = d.vault->saveEntry({{QStringLiteral("service"), service},
                                                  {QStringLiteral("identifier"), identifier},
                                                  {QStringLiteral("identifierType"), QStringLiteral("username")},
                                                  {QStringLiteral("password"), password}});
        return r.value(QStringLiteral("id")).toString();
    }

    static QStringList services(Device &d)
    {
        QStringList list;
        for (int row = 0; row < d.vault->model()->rowCount(); ++row)
            list.append(d.vault->model()->index(row).data(EntryListModel::ServiceRole).toString());
        list.sort();
        return list;
    }

    // Pairs joiner with host through the QR text, restricted to localhost.
    static bool pair(Device &host, Device &joiner, const QString &codeOverride = QString())
    {
        QSignalSpy hostDone(host.sync.get(), &SyncService::pairingFinished);
        QSignalSpy joinDone(joiner.sync.get(), &SyncService::joinFinished);
        host.sync->startPairing();
        if (!host.sync->pairing())
            return false;
        const QString code = codeOverride.isEmpty() ? host.sync->pairingCode() : codeOverride;
        joiner.sync->join(SyncProtocol::pairingText(code, host.sync->tcpPort(), {QStringLiteral("127.0.0.1")}));
        if (joinDone.isEmpty() && !joinDone.wait(10000))
            return false;
        if (hostDone.isEmpty())
            hostDone.wait(5000);
        const bool ok = joinDone.at(0).at(0).toBool() && !hostDone.isEmpty() && hostDone.at(0).at(0).toBool();
        if (!ok)
            qWarning("pairing: join %s / host %s", qPrintable(joinDone.at(0).at(1).toString()),
                     hostDone.isEmpty() ? "-" : qPrintable(hostDone.at(0).at(1).toString()));
        return ok;
    }

private slots:
    void initTestCase() { QVERIFY(m_dir.isValid()); }

    void pairingAndAutomaticSync()
    {
        auto a = makeDevice(QStringLiteral("PC"));
        auto b = makeDevice(QStringLiteral("Téléphone"));
        QVERIFY(a && b);
        link({a.get(), b.get()});
        add(*a, QStringLiteral("Banque"), QStringLiteral("jean"), QStringLiteral("pw-banque-1"));
        add(*b, QStringLiteral("Forum"), QStringLiteral("radio"), QStringLiteral("pw-forum-1"));
        QVERIFY(!a->sync->configured());

        // Pairing, then the first sync: both vaults hold both entries.
        QSignalSpy syncedB(b->sync.get(), &SyncService::synced);
        QVERIFY(pair(*a, *b));
        QVERIFY(a->sync->configured() && b->sync->configured());
        QVERIFY(!a->sync->pairing() && !b->sync->joining());
        const QStringList both{QStringLiteral("Banque"), QStringLiteral("Forum")};
        QTRY_COMPARE_WITH_TIMEOUT(services(*a), both, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(services(*b), both, 10000);
        // Both remember each other.
        QTRY_COMPARE_WITH_TIMEOUT(a->vault->syncPeers().size(), 1, 5000);
        QCOMPARE(a->vault->syncPeers().at(0).name, QStringLiteral("Téléphone"));
        QCOMPARE(b->vault->syncPeers().at(0).name, QStringLiteral("PC"));
        QTRY_VERIFY_WITH_TIMEOUT(b->vault->syncPeers().at(0).lastSync.isValid(), 5000);
        // Passwords came across.
        QString forumOnA;
        for (int row = 0; row < a->vault->model()->rowCount(); ++row) {
            const QModelIndex i = a->vault->model()->index(row);
            if (i.data(EntryListModel::ServiceRole).toString() == QLatin1String("Forum"))
                forumOnA = i.data(EntryListModel::IdRole).toString();
        }
        QCOMPARE(a->vault->password(forumOnA), QStringLiteral("pw-forum-1"));

        // A change on one side reaches the other by itself (beacons).
        const QString mail = add(*a, QStringLiteral("Messagerie"), QStringLiteral("jean@exemple.fr"), QStringLiteral("pw-mail-1"));
        QTRY_VERIFY_WITH_TIMEOUT(services(*b).contains(QStringLiteral("Messagerie")), 20000);

        // An edit, then a deletion, the other way.
        QTest::qWait(20);
        QVariantMap edit = b->vault->entry(mail);
        edit.insert(QStringLiteral("password"), QStringLiteral("pw-mail-2"));
        edit.insert(QStringLiteral("identifierType"), QStringLiteral("email"));
        QVERIFY(b->vault->saveEntry(edit).value(QStringLiteral("ok")).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(a->vault->password(mail), QStringLiteral("pw-mail-2"), 20000);
        QVERIFY(b->vault->deleteEntry(forumOnA));
        QTRY_VERIFY_WITH_TIMEOUT(!services(*a).contains(QStringLiteral("Forum")), 20000);

        // Settled: same state, nothing more to do.
        QTRY_COMPARE_WITH_TIMEOUT(services(*a), services(*b), 5000);
        QTest::qWait(1500);
        QVERIFY(!a->sync->syncing() && !b->sync->syncing());

        // The deletion survives locking: the tombstone is saved.
        b->vault->lock();
        QSignalSpy unlocked(b->vault.get(), &Vault::unlockFinished);
        b->vault->unlock(QStringLiteral("maître"));
        QVERIFY(unlocked.wait(10000));
        QVERIFY(b->sync->configured());
        QTRY_VERIFY_WITH_TIMEOUT(b->sync->active(), 2000);
        QTest::qWait(1500);
        QVERIFY(!services(*a).contains(QStringLiteral("Forum")));
        QVERIFY(!services(*b).contains(QStringLiteral("Forum")));
    }

    void conflictsAndManualSync()
    {
        auto a = makeDevice(QStringLiteral("A"));
        auto b = makeDevice(QStringLiteral("B"));
        QVERIFY(a && b);
        // No beacons between them: only manual syncs.
        QVERIFY(pair(*a, *b));
        const QString id = add(*a, QStringLiteral("Site"), QStringLiteral("moi"), QStringLiteral("v1"));
        QSignalSpy synced(a->sync.get(), &SyncService::synced);
        a->sync->syncNow();
        QTRY_VERIFY_WITH_TIMEOUT(b->vault->password(id) == QLatin1String("v1"), 10000);

        // Both edit the same entry: the later change wins on both sides.
        QVariantMap first = b->vault->entry(id);
        first.insert(QStringLiteral("password"), QStringLiteral("from-b"));
        QVERIFY(b->vault->saveEntry(first).value(QStringLiteral("ok")).toBool());
        QTest::qWait(30);
        QVariantMap second = a->vault->entry(id);
        second.insert(QStringLiteral("password"), QStringLiteral("from-a-later"));
        QVERIFY(a->vault->saveEntry(second).value(QStringLiteral("ok")).toBool());
        b->sync->syncNow();
        QTRY_COMPARE_WITH_TIMEOUT(b->vault->password(id), QStringLiteral("from-a-later"), 10000);
        QCOMPARE(a->vault->password(id), QStringLiteral("from-a-later"));

        // Deleted on one side, edited earlier on the other: the deletion wins.
        QVariantMap third = b->vault->entry(id);
        third.insert(QStringLiteral("password"), QStringLiteral("edit-before-delete"));
        QVERIFY(b->vault->saveEntry(third).value(QStringLiteral("ok")).toBool());
        QTest::qWait(30);
        QVERIFY(a->vault->deleteEntry(id));
        a->sync->syncNow();
        QTRY_COMPARE_WITH_TIMEOUT(b->vault->count(), 0, 10000);
        QCOMPARE(a->vault->count(), 0);

        // The other device is gone: manual sync reports it.
        b->vault->lock();
        QTest::qWait(200);
        a->sync->syncNow();
        QTRY_VERIFY_WITH_TIMEOUT(!a->sync->message().isEmpty(), 10000);
    }

    void wrongCodeEndsPairing()
    {
        auto a = makeDevice(QStringLiteral("Hôte"));
        auto b = makeDevice(QStringLiteral("Intrus"));
        QVERIFY(a && b);
        QSignalSpy hostDone(a->sync.get(), &SyncService::pairingFinished);
        QSignalSpy joinDone(b->sync.get(), &SyncService::joinFinished);
        a->sync->startPairing();
        QString wrong = SyncProtocol::newPairingCode();
        while (wrong == SyncProtocol::normalizeCode(a->sync->pairingCode()))
            wrong = SyncProtocol::newPairingCode();
        b->sync->join(SyncProtocol::pairingText(wrong, a->sync->tcpPort(), {QStringLiteral("127.0.0.1")}));
        QVERIFY(joinDone.wait(10000));
        QVERIFY(!joinDone.at(0).at(0).toBool());
        QVERIFY(joinDone.at(0).at(1).toString().contains(QStringLiteral("Code incorrect")));
        QTRY_COMPARE_WITH_TIMEOUT(hostDone.size(), 1, 5000);
        QVERIFY(!hostDone.at(0).at(0).toBool());
        QVERIFY(!a->sync->pairing());              // one wrong try closes the pairing
        QVERIFY(!b->vault->hasSyncGroup());
        QVERIFY(a->vault->syncPeers().isEmpty());
        // Invalid codes are refused before any connection.
        QVERIFY(!b->sync->checkPairingText(QStringLiteral("1234")).value(QStringLiteral("ok")).toBool());
    }

    void codeOnlyAndThirdDevice()
    {
        auto a = makeDevice(QStringLiteral("Bureau"));
        auto b = makeDevice(QStringLiteral("Portable"));
        auto c = makeDevice(QStringLiteral("Tablette"));
        QVERIFY(a && b && c);
        link({a.get(), b.get(), c.get()});
        add(*a, QStringLiteral("Un"), QStringLiteral("u"), QStringLiteral("p1"));
        QVERIFY(pair(*a, *b));

        // C types the code only: it finds A through its pairing beacons.
        QSignalSpy joinDone(c->sync.get(), &SyncService::joinFinished);
        a->sync->startPairing();
        c->sync->join(a->sync->pairingCode());
        QVERIFY(joinDone.wait(15000));
        QVERIFY2(joinDone.at(0).at(0).toBool(), qPrintable(joinDone.at(0).at(1).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(services(*c).contains(QStringLiteral("Un")), 10000);

        // A change on C reaches B, which C never paired with directly.
        add(*c, QStringLiteral("Trois"), QStringLiteral("t"), QStringLiteral("p3"));
        QTRY_VERIFY_WITH_TIMEOUT(services(*b).contains(QStringLiteral("Trois")), 25000);
        QTRY_COMPARE_WITH_TIMEOUT(services(*a), services(*c), 10000);

        // Leaving the group: no more sync for this device.
        QVERIFY(c->sync->leaveGroup());
        QVERIFY(!c->vault->hasSyncGroup());
        add(*a, QStringLiteral("Quatre"), QStringLiteral("q"), QStringLiteral("p4"));
        QTRY_VERIFY_WITH_TIMEOUT(services(*b).contains(QStringLiteral("Quatre")), 20000);
        QVERIFY(!services(*c).contains(QStringLiteral("Quatre")));
    }

    void backupsLeaveSyncOut()
    {
        auto a = makeDevice(QStringLiteral("A"));
        auto b = makeDevice(QStringLiteral("B"));
        QVERIFY(a && b);
        QVERIFY(pair(*a, *b));
        const QString id = add(*a, QStringLiteral("Site"), QStringLiteral("moi"), QStringLiteral("pw"));
        QVERIFY(a->vault->deleteEntry(id));
        // A backup restored on another vault brings neither the group key nor the tombstones.
        const QUrl file = QUrl::fromLocalFile(m_dir.filePath(QStringLiteral("backup.passkeep")));
        add(*a, QStringLiteral("Gardé"), QStringLiteral("moi"), QStringLiteral("pw"));
        QSignalSpy exported(a->vault.get(), &Vault::exportFinished);
        a->vault->exportBackup(file, QStringLiteral("sauvegarde"));
        QVERIFY(exported.wait(10000));
        auto c = makeDevice(QStringLiteral("C"));
        QVERIFY(c);
        QSignalSpy ready(c->vault.get(), &Vault::importReady);
        c->vault->readBackup(file, QStringLiteral("sauvegarde"));
        QVERIFY(ready.wait(10000));
        c->vault->applyImport(Vault::KeepBoth);
        QCOMPARE(c->vault->count(), 1);
        QVERIFY(!c->vault->hasSyncGroup());
    }
};

QTEST_MAIN(TestSync)
#include "tst_sync.moc"
