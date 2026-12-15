#include "appsettings.h"
#include "autolock.h"
#include "fakebiometrics.h"
#include "quickunlock.h"
#include "secureclipboard.h"
#include "vault.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace {

const Crypto::KdfParams kFast{8 * 1024, 1, 1};
const QString kMaster = QStringLiteral("maître secret");

QVariantMap entryData(const QString &service, const QString &password)
{
    return {
        {QStringLiteral("service"), service},
        {QStringLiteral("identifier"), QStringLiteral("moi@exemple.fr")},
        {QStringLiteral("identifierType"), QStringLiteral("email")},
        {QStringLiteral("password"), password},
    };
}

} // namespace

class TestQuickUnlock : public QObject
{
    Q_OBJECT

    struct Setup
    {
        QTemporaryDir dir;
        std::unique_ptr<AppSettings> settings;
        std::unique_ptr<SecureClipboard> clipboard;
        std::unique_ptr<Vault> vault;
        std::unique_ptr<AutoLock> autoLock;
        FakeBiometrics *backend = nullptr;
        std::unique_ptr<QuickUnlock> quick;

        Setup()
        {
            settings = std::make_unique<AppSettings>(dir.filePath(QStringLiteral("settings.ini")));
            clipboard = std::make_unique<SecureClipboard>(settings.get());
            vault = std::make_unique<Vault>(dir.filePath(QStringLiteral("vault.pkv")), clipboard.get());
            vault->setKdfParams(kFast);
            autoLock = std::make_unique<AutoLock>(vault.get(), settings.get());
            auto fake = std::make_unique<FakeBiometrics>();
            backend = fake.get();
            quick = std::make_unique<QuickUnlock>(vault.get(), settings.get(), autoLock.get(), dir.path(), std::move(fake));
        }
    };

    static bool createVault(Setup &s)
    {
        QSignalSpy spy(s.vault.get(), &Vault::createFinished);
        s.vault->create(kMaster);
        return spy.wait(10000) && spy.at(0).at(0).toBool();
    }

    static bool enable(Setup &s, QString *message = nullptr)
    {
        QSignalSpy spy(s.quick.get(), &QuickUnlock::enableFinished);
        s.quick->enable();
        if (!spy.count() && !spy.wait(5000))
            return false;
        if (message)
            *message = spy.at(0).at(1).toString();
        return spy.at(0).at(0).toBool();
    }

    // Biometric unlock: true when the vault opened; otherwise *failure holds unlockFailed's message.
    static bool biometricUnlock(Setup &s, QString *failure = nullptr)
    {
        QSignalSpy opened(s.vault.get(), &Vault::unlockFinished);
        QSignalSpy failed(s.quick.get(), &QuickUnlock::unlockFailed);
        s.quick->unlock();
        for (int i = 0; i < 500 && opened.count() + failed.count() == 0; ++i)
            QTest::qWait(10);
        if (opened.count() + failed.count() == 0)
            return false;
        if (failed.count()) {
            if (failure)
                *failure = failed.at(0).at(0).toString();
            return false;
        }
        return opened.at(0).at(0).toBool() && s.vault->isUnlocked();
    }

private slots:
    void enableAndUnlock()
    {
        Setup s;
        QVERIFY(createVault(s));
        const QString id = s.vault->saveEntry(entryData(QStringLiteral("Banque"), QStringLiteral("pw-banque-1")))
                               .value(QStringLiteral("id")).toString();
        QVERIFY(s.quick->supported());
        QVERIFY(!s.quick->enabled());
        QVERIFY(enable(s));
        QVERIFY(s.quick->enabled());
        QCOMPARE(s.settings->unlockMethod(), 1);

        // The stored blob holds no clear data key.
        QFile file(s.quick->blobPath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray stored = file.readAll();
        const Crypto::SecureBuffer key = s.vault->dataKeyCopy();
        QVERIFY(!stored.contains(QByteArray(reinterpret_cast<const char *>(key.data()), int(key.size()))));
        QVERIFY(!stored.contains(QByteArray(reinterpret_cast<const char *>(key.data()), int(key.size())).toBase64()));

        s.vault->lock();
        QVERIFY(s.vault->dataKeyCopy().isEmpty());
        QVERIFY(biometricUnlock(s));
        QCOMPARE(s.vault->password(id), QStringLiteral("pw-banque-1"));
        QCOMPARE(s.backend->prompts, 2);
    }

    void enableNeedsUnlockedVaultAndHardware()
    {
        Setup s;
        QVERIFY(createVault(s));
        s.vault->lock();
        QString message;
        QVERIFY(!enable(s, &message));
        QVERIFY(!s.quick->enabled());

        QVERIFY(biometricUnlock(s) == false);
        Setup t;
        QVERIFY(createVault(t));
        t.backend->availabilityValue = Biometrics::Availability::NoneEnrolled;
        QVERIFY(!t.quick->available());
        QVERIFY(!enable(t, &message));
        QVERIFY(message.contains(QStringLiteral("empreinte")));
    }

    void cancelledPrompts()
    {
        Setup s;
        QVERIFY(createVault(s));
        s.backend->nextStatus = Biometrics::Result::Cancelled;
        QString message = QStringLiteral("x");
        QVERIFY(!enable(s, &message));
        QVERIFY(message.isEmpty());
        QVERIFY(!s.quick->enabled());

        QVERIFY(enable(s));
        s.vault->lock();
        s.backend->nextStatus = Biometrics::Result::Cancelled;
        QString failure = QStringLiteral("x");
        QVERIFY(!biometricUnlock(s, &failure));
        QVERIFY(failure.isEmpty());          // a cancel is not an error
        QVERIFY(s.quick->enabled());         // and keeps biometrics
        QVERIFY(biometricUnlock(s));
    }

    void invalidatedKeyFallsBackToPassword()
    {
        Setup s;
        QVERIFY(createVault(s));
        QVERIFY(enable(s));
        s.vault->lock();
        // A fingerprint was added: the system key is gone.
        s.backend->keys.clear();
        QString failure;
        QVERIFY(!biometricUnlock(s, &failure));
        QVERIFY(!failure.isEmpty());
        QVERIFY(!s.quick->enabled());
        QCOMPARE(s.settings->unlockMethod(), 0);
        QVERIFY(!QFile::exists(s.quick->blobPath()));
    }

    void masterPasswordChangeRenewsTheKey()
    {
        Setup s;
        QVERIFY(createVault(s));
        QVERIFY(enable(s));
        QSignalSpy notices(s.quick.get(), &QuickUnlock::notice);
        QSignalSpy changed(s.vault.get(), &Vault::changePasswordFinished);
        s.vault->changeMasterPassword(kMaster, QStringLiteral("nouveau maître"));
        QVERIFY(changed.wait(10000));
        QVERIFY(changed.at(0).at(0).toBool());
        // A new biometric check protects the new data key.
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QVERIFY(s.quick->enabled());
        s.vault->lock();
        QVERIFY(biometricUnlock(s));

        // Same change, but the user cancels the renewal: back to the master password.
        s.backend->nextStatus = Biometrics::Result::Cancelled;
        s.vault->changeMasterPassword(QStringLiteral("nouveau maître"), QStringLiteral("troisième maître"));
        QVERIFY(changed.wait(10000));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 2, 5000);
        QVERIFY(!s.quick->enabled());
        QCOMPARE(s.settings->unlockMethod(), 0);
    }

    void staleBlobIsDropped()
    {
        Setup s;
        QVERIFY(createVault(s));
        QVERIFY(enable(s));
        const QByteArray blob = [&] {
            QFile f(s.quick->blobPath());
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        }();
        const auto systemKeys = s.backend->keys;
        // Master password changed elsewhere (a copy of the vault from another device, say):
        // the old blob opens the old data key only.
        s.backend->nextStatus = Biometrics::Result::Cancelled;
        QSignalSpy changed(s.vault.get(), &Vault::changePasswordFinished);
        QSignalSpy notices(s.quick.get(), &QuickUnlock::notice);
        s.vault->changeMasterPassword(kMaster, QStringLiteral("nouveau maître"));
        QVERIFY(changed.wait(10000));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);   // renewal cancelled
        QVERIFY(!s.quick->enabled());
        {
            QFile f(s.quick->blobPath());
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(blob);
        }
        s.backend->keys = systemKeys;
        s.settings->setUnlockMethod(1);
        QVERIFY(s.quick->enabled());
        s.vault->lock();
        QString failure;
        QVERIFY(!biometricUnlock(s, &failure));
        QVERIFY2(failure.contains(QStringLiteral("n'ouvre pas ce coffre")), qPrintable(failure));
        QVERIFY(!s.quick->enabled());
        QVERIFY(!s.vault->isUnlocked());
    }

    void linuxSessionKey()
    {
        Setup s;
        s.backend->session = true;
        QVERIFY(createVault(s));
        const QString id = s.vault->saveEntry(entryData(QStringLiteral("Banque"), QStringLiteral("pw-banque-1")))
                               .value(QStringLiteral("id")).toString();
        QVERIFY(s.quick->sessionBound());
        QVERIFY(enable(s));                       // the finger confirms the activation
        QCOMPARE(s.backend->prompts, 1);
        QVERIFY(s.quick->ready());
        s.vault->lock();
        QVERIFY(biometricUnlock(s));
        QCOMPARE(s.backend->prompts, 2);

        // Restart of the computer: the session key is gone, the choice stays.
        s.vault->lock();
        s.backend->keys.clear();
        QVERIFY(s.quick->enabled());
        QVERIFY(!s.quick->ready());
        QString failure;
        QVERIFY(!biometricUnlock(s, &failure));
        QVERIFY(failure.contains(QStringLiteral("mot de passe maître")));
        QVERIFY(s.quick->enabled());
        QCOMPARE(s.backend->prompts, 2);          // the reader was not used

        // The master password opens the vault once: a new session key, without a fingerprint.
        QSignalSpy unlocked(s.vault.get(), &Vault::unlockFinished);
        s.vault->unlock(kMaster);
        QVERIFY(unlocked.wait(10000));
        QTRY_VERIFY_WITH_TIMEOUT(s.quick->ready(), 5000);
        QCOMPARE(s.backend->prompts, 2);
        s.vault->lock();
        QVERIFY(biometricUnlock(s));
        QCOMPARE(s.vault->password(id), QStringLiteral("pw-banque-1"));

        // Master password change: renewed without a fingerprint either.
        QSignalSpy changed(s.vault.get(), &Vault::changePasswordFinished);
        QSignalSpy notices(s.quick.get(), &QuickUnlock::notice);
        s.vault->changeMasterPassword(kMaster, QStringLiteral("nouveau maître"));
        QVERIFY(changed.wait(10000));
        QTRY_COMPARE_WITH_TIMEOUT(notices.count(), 1, 5000);
        QVERIFY(s.quick->ready());
        QCOMPARE(s.backend->prompts, 3);
        s.vault->lock();
        QVERIFY(biometricUnlock(s));
    }

    void disableAndDeletedVault()
    {
        Setup s;
        QVERIFY(createVault(s));
        QVERIFY(enable(s));
        s.quick->disable();
        QVERIFY(!s.quick->enabled());
        QVERIFY(s.backend->keys.isEmpty());
        QVERIFY(!QFile::exists(s.quick->blobPath()));

        QVERIFY(enable(s));
        s.vault->lock();
        QVERIFY(s.vault->destroyVault());
        QVERIFY(!s.quick->enabled());
        QVERIFY(s.backend->keys.isEmpty());
    }
};

QTEST_MAIN(TestQuickUnlock)
#include "tst_quickunlock.moc"
