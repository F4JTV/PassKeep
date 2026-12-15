#include "appsettings.h"
#include "secureclipboard.h"
#include "totp.h"
#include "vault.h"

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace {

const Crypto::KdfParams kFast{8 * 1024, 1, 1};

QVariantMap entryData(const QString &service, const QString &identifier, const QString &password,
                      const QString &type = QStringLiteral("email"))
{
    return {
        {QStringLiteral("service"), service},
        {QStringLiteral("identifier"), identifier},
        {QStringLiteral("identifierType"), type},
        {QStringLiteral("password"), password},
        {QStringLiteral("url"), QStringLiteral("https://exemple.fr")},
        {QStringLiteral("notes"), QStringLiteral("note secrète")},
    };
}

// Google Authenticator export in two QR codes (see tests/tst_googlemigration.cpp), and an export
// of one account.
const QString Export1 = QStringLiteral(
    "otpauth-migration://offline?data=Ci0KCkhlbGxvId6tvu8SEGFsaWNlQGdvb2dsZS5jb20aB0V4YW1wbGUgASgBMAIKNgoUMTIzNDU2Nzg5MDEy"
    "MzQ1Njc4OTASEEdpdEh1YjpmNGp0di1kZXYaBkdpdEh1YiABKAEwAgotCiAxMjM0NTY3ODkwMTIzNDU2Nzg5MDEyMzQ1Njc4OTAxMhIDYm9iIAIoAjAC"
    "EAEYAiAAKLlgTQECAwQ%3D");
const QString Export2 = QStringLiteral(
    "otpauth-migration://offline?data=CikKFDEyMzQ1Njc4OTAxMjM0NTY3ODkwEgN2cG4aBENvcnAgASgBMAE4BQopChQxMjM0NTY3ODkwMTIzNDU2"
    "Nzg5MBIDb2xkGgZMZWdhY3kgBCgBMAIKNgoUcmFkaW8ta2V5LTAxMjM%2BPj4%2BPj4SGEZvcnVtIHJhZGlvOnJhZGlvYW1hdGV1ciABKAEwAhABGAIgASi5"
    "YE0BAgME");
const QString ExportOne = QStringLiteral(
    "otpauth-migration://offline?data=Ci0KCkhlbGxvId6tvu8SEGFsaWNlQGdvb2dsZS5jb20aB0V4YW1wbGUgASgBMAIQARgBIAAoB00BAgME");

} // namespace

class TestVault : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    std::unique_ptr<AppSettings> m_settings;
    std::unique_ptr<SecureClipboard> m_clipboard;

    std::unique_ptr<Vault> makeVault(const QString &name)
    {
        auto vault = std::make_unique<Vault>(m_dir.filePath(name), m_clipboard.get());
        vault->setKdfParams(kFast);
        return vault;
    }

    static bool create(Vault &vault, const QString &password)
    {
        QSignalSpy spy(&vault, &Vault::createFinished);
        vault.create(password);
        return spy.wait(10000) && spy.at(0).at(0).toBool();
    }

    static QPair<bool, QString> unlock(Vault &vault, const QString &password)
    {
        QSignalSpy spy(&vault, &Vault::unlockFinished);
        vault.unlock(password);
        if (!spy.count() && !spy.wait(10000))
            return {false, QStringLiteral("timeout")};
        return {spy.at(0).at(0).toBool(), spy.at(0).at(1).toString()};
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        m_settings = std::make_unique<AppSettings>(m_dir.filePath(QStringLiteral("settings.ini")));
        m_clipboard = std::make_unique<SecureClipboard>(m_settings.get());
    }

    void createAddLockUnlock()
    {
        auto vault = makeVault(QStringLiteral("a.pkv"));
        QVERIFY(!vault->exists());
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        QVERIFY(vault->exists());
        QVERIFY(vault->isUnlocked());

        QVariantMap r = vault->saveEntry(entryData(QStringLiteral("Banque"), QStringLiteral("jean@exemple.fr"), QStringLiteral("Mdp-très-secret-1")));
        QVERIFY2(r.value(QStringLiteral("ok")).toBool(), qPrintable(r.value(QStringLiteral("error")).toString()));
        const QString id = r.value(QStringLiteral("id")).toString();
        r = vault->saveEntry(entryData(QStringLiteral("Forum"), QStringLiteral("pseudo42"), QStringLiteral("azerty"), QStringLiteral("username")));
        QVERIFY(r.value(QStringLiteral("ok")).toBool());
        QCOMPARE(vault->count(), 2);
        QCOMPARE(vault->password(id), QStringLiteral("Mdp-très-secret-1"));
        QCOMPARE(vault->notes(id), QStringLiteral("note secrète"));
        QCOMPARE(vault->weakCount(), 1);

        // Nothing readable on disk.
        QFile file(vault->path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        for (const char *word : {"Banque", "jean@exemple.fr", "pseudo42", "azerty", "secr", "Forum"})
            QVERIFY2(!bytes.contains(word), word);

        vault->lock();
        QVERIFY(!vault->isUnlocked());
        QCOMPARE(vault->count(), 0);
        QVERIFY(vault->password(id).isEmpty());

        // A new instance (new launch) reads the file.
        auto again = makeVault(QStringLiteral("a.pkv"));
        auto result = unlock(*again, QStringLiteral("mauvais"));
        QVERIFY(!result.first);
        QCOMPARE(result.second, QStringLiteral("Mot de passe incorrect."));
        result = unlock(*again, QStringLiteral("maître secret"));
        QVERIFY2(result.first, qPrintable(result.second));
        QCOMPARE(again->count(), 2);
        QCOMPARE(again->password(id), QStringLiteral("Mdp-très-secret-1"));
        const QVariantMap e = again->entry(id);
        QCOMPARE(e.value(QStringLiteral("service")).toString(), QStringLiteral("Banque"));
        QCOMPARE(e.value(QStringLiteral("identifierType")).toString(), QStringLiteral("email"));
        QCOMPARE(e.value(QStringLiteral("url")).toString(), QStringLiteral("https://exemple.fr"));
    }

    void editAndDelete()
    {
        auto vault = makeVault(QStringLiteral("b.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        const QString id = vault->saveEntry(entryData(QStringLiteral("A"), QStringLiteral("a@exemple.fr"), QStringLiteral("pw-1-long")))
                               .value(QStringLiteral("id")).toString();
        QVariantMap changed = entryData(QStringLiteral("A2"), QStringLiteral("a@exemple.fr"), QStringLiteral("pw-2-long"));
        changed.insert(QStringLiteral("id"), id);
        QVERIFY(vault->saveEntry(changed).value(QStringLiteral("ok")).toBool());
        QCOMPARE(vault->count(), 1);
        QCOMPARE(vault->password(id), QStringLiteral("pw-2-long"));
        QCOMPARE(vault->entry(id).value(QStringLiteral("service")).toString(), QStringLiteral("A2"));
        QVERIFY(vault->deleteEntry(id));
        QCOMPARE(vault->count(), 0);
    }

    void validation()
    {
        auto vault = makeVault(QStringLiteral("c.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        QVERIFY(!vault->saveEntry(entryData(QString(), QStringLiteral("a@b.fr"), QStringLiteral("x"))).value(QStringLiteral("ok")).toBool());
        QVERIFY(!vault->saveEntry(entryData(QStringLiteral("S"), QString(), QStringLiteral("x"))).value(QStringLiteral("ok")).toBool());
        QVERIFY(!vault->saveEntry(entryData(QStringLiteral("S"), QStringLiteral("pas-un-mail"), QStringLiteral("x"))).value(QStringLiteral("ok")).toBool());
        QVERIFY(vault->saveEntry(entryData(QStringLiteral("S"), QStringLiteral("pas-un-mail"), QStringLiteral("x"), QStringLiteral("username"))).value(QStringLiteral("ok")).toBool());
        QVERIFY(!vault->saveEntry(entryData(QStringLiteral("S"), QStringLiteral("a@b.fr"), QString())).value(QStringLiteral("ok")).toBool());
        QCOMPARE(vault->count(), 1);
        QVERIFY(!vault->findDuplicate(QStringLiteral(" s "), QStringLiteral("PAS-UN-MAIL"), QString()).isEmpty());
    }

    void reusedPasswords()
    {
        auto vault = makeVault(QStringLiteral("d.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        vault->saveEntry(entryData(QStringLiteral("A"), QStringLiteral("a@exemple.fr"), QStringLiteral("même-mot-de-passe-1")));
        vault->saveEntry(entryData(QStringLiteral("B"), QStringLiteral("b@exemple.fr"), QStringLiteral("même-mot-de-passe-1")));
        vault->saveEntry(entryData(QStringLiteral("C"), QStringLiteral("c@exemple.fr"), QStringLiteral("autre-mot-de-passe-2")));
        QCOMPARE(vault->reusedCount(), 2);
    }

    void changeMasterPassword()
    {
        auto vault = makeVault(QStringLiteral("e.pkv"));
        QVERIFY(create(*vault, QStringLiteral("ancien mot de passe")));
        const QString id = vault->saveEntry(entryData(QStringLiteral("A"), QStringLiteral("a@exemple.fr"), QStringLiteral("pw-long-1")))
                               .value(QStringLiteral("id")).toString();
        QSignalSpy spy(vault.get(), &Vault::changePasswordFinished);
        vault->changeMasterPassword(QStringLiteral("faux"), QStringLiteral("nouveau mot de passe"));
        QVERIFY(spy.wait(10000));
        QVERIFY(!spy.at(0).at(0).toBool());
        vault->changeMasterPassword(QStringLiteral("ancien mot de passe"), QStringLiteral("nouveau mot de passe"));
        QVERIFY(spy.wait(10000));
        QVERIFY(spy.at(1).at(0).toBool());
        QCOMPARE(vault->password(id), QStringLiteral("pw-long-1"));
        vault->lock();

        auto again = makeVault(QStringLiteral("e.pkv"));
        QVERIFY(!unlock(*again, QStringLiteral("ancien mot de passe")).first);
        QVERIFY(unlock(*again, QStringLiteral("nouveau mot de passe")).first);
        QCOMPARE(again->password(id), QStringLiteral("pw-long-1"));
    }

    void backupExportImport()
    {
        auto source = makeVault(QStringLiteral("f.pkv"));
        QVERIFY(create(*source, QStringLiteral("maître secret")));
        source->saveEntry(entryData(QStringLiteral("Banque"), QStringLiteral("a@exemple.fr"), QStringLiteral("pw-banque-1")));
        source->saveEntry(entryData(QStringLiteral("Forum"), QStringLiteral("pseudo"), QStringLiteral("pw-forum-1"), QStringLiteral("username")));

        const QUrl backup = QUrl::fromLocalFile(m_dir.filePath(QStringLiteral("backup.passkeep")));
        QSignalSpy exported(source.get(), &Vault::exportFinished);
        source->exportBackup(backup, QStringLiteral("mot de passe sauvegarde"));
        QVERIFY(exported.wait(10000));
        QVERIFY2(exported.at(0).at(0).toBool(), qPrintable(exported.at(0).at(1).toString()));

        // Another vault, with one of the two entries already present (other password).
        auto target = makeVault(QStringLiteral("g.pkv"));
        QVERIFY(create(*target, QStringLiteral("autre maître")));
        const QString existing = target->saveEntry(entryData(QStringLiteral("banque"), QStringLiteral("A@exemple.fr"), QStringLiteral("ancien-pw-1")))
                                     .value(QStringLiteral("id")).toString();

        QSignalSpy ready(target.get(), &Vault::importReady);
        target->readBackup(backup, QStringLiteral("mauvais"));
        QVERIFY(ready.wait(10000));
        QVERIFY(!ready.at(0).at(0).toBool());
        QCOMPARE(ready.at(0).at(1).toString(), QStringLiteral("Mot de passe de la sauvegarde incorrect."));

        target->readBackup(backup, QStringLiteral("mot de passe sauvegarde"));
        QVERIFY(ready.wait(10000));
        QVERIFY(ready.at(1).at(0).toBool());
        QCOMPARE(target->pendingImportCount(), 2);
        QCOMPARE(target->pendingImportDuplicates(), 1);

        QVariantMap result = target->applyImport(Vault::SkipDuplicates);
        QCOMPARE(result.value(QStringLiteral("added")).toInt(), 1);
        QCOMPARE(result.value(QStringLiteral("skipped")).toInt(), 1);
        QCOMPARE(target->count(), 2);
        QCOMPARE(target->password(existing), QStringLiteral("ancien-pw-1"));

        target->readBackup(backup, QStringLiteral("mot de passe sauvegarde"));
        QVERIFY(ready.wait(10000));
        result = target->applyImport(Vault::ReplaceDuplicates);
        QCOMPARE(result.value(QStringLiteral("replaced")).toInt(), 2);
        QCOMPARE(target->count(), 2);
        QCOMPARE(target->password(existing), QStringLiteral("pw-banque-1"));

        target->readBackup(backup, QStringLiteral("mot de passe sauvegarde"));
        QVERIFY(ready.wait(10000));
        result = target->applyImport(Vault::KeepBoth);
        QCOMPARE(result.value(QStringLiteral("added")).toInt(), 2);
        QCOMPARE(target->count(), 4);

        // The vault file itself can be imported with its master password.
        auto third = makeVault(QStringLiteral("h.pkv"));
        QVERIFY(create(*third, QStringLiteral("troisième")));
        QSignalSpy ready3(third.get(), &Vault::importReady);
        third->readBackup(QUrl::fromLocalFile(source->path()), QStringLiteral("maître secret"));
        QVERIFY(ready3.wait(10000));
        QVERIFY(ready3.at(0).at(0).toBool());
        QCOMPARE(third->pendingImportCount(), 2);
        third->cancelImport();
        QCOMPARE(third->count(), 0);
    }

    void csvExportImport()
    {
        auto vault = makeVault(QStringLiteral("i.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        vault->saveEntry(entryData(QStringLiteral("Banque"), QStringLiteral("a@exemple.fr"), QStringLiteral("pw,\"1\"")));
        const QUrl csv = QUrl::fromLocalFile(m_dir.filePath(QStringLiteral("export.csv")));
        QSignalSpy exported(vault.get(), &Vault::exportFinished);
        vault->exportCsv(csv);
        QCOMPARE(exported.count(), 1);
        QVERIFY(exported.at(0).at(0).toBool());

        auto other = makeVault(QStringLiteral("j.pkv"));
        QVERIFY(create(*other, QStringLiteral("maître secret")));
        QSignalSpy ready(other.get(), &Vault::importReady);
        other->readCsv(csv);
        QCOMPARE(ready.count(), 1);
        QVERIFY(ready.at(0).at(0).toBool());
        QCOMPARE(other->applyImport(Vault::SkipDuplicates).value(QStringLiteral("added")).toInt(), 1);
        const QString id = other->findDuplicate(QStringLiteral("Banque"), QStringLiteral("a@exemple.fr"), QString());
        QCOMPARE(other->password(id), QStringLiteral("pw,\"1\""));
        QCOMPARE(other->entry(id).value(QStringLiteral("identifierType")).toString(), QStringLiteral("email"));
    }

    void retryDelayAfterFailures()
    {
        auto vault = makeVault(QStringLiteral("k.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        vault->lock();
        for (int i = 0; i < 3; ++i)
            QVERIFY(!unlock(*vault, QStringLiteral("faux")).first);
        QVERIFY(vault->retryDelay() > 0);
        // Even the right password waits.
        const auto result = unlock(*vault, QStringLiteral("maître secret"));
        QVERIFY(!result.first);
        QVERIFY(result.second.startsWith(QStringLiteral("Patientez")));
    }

    void destroyLockedVault()
    {
        auto vault = makeVault(QStringLiteral("l.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        QVERIFY(!vault->destroyVault());   // not while unlocked
        vault->lock();
        QVERIFY(vault->destroyVault());
        QVERIFY(!vault->exists());
    }

    void twoFactorCodes()
    {
        auto vault = makeVault(QStringLiteral("t.pkv"));
        vault->setClock([] { return qint64(1700000000); });   // codes checked with oathtool
        QVERIFY(create(*vault, QStringLiteral("maître secret")));

        // What the editor checks while the key is typed.
        QVERIFY(vault->checkTotp(QStringLiteral("  ")).value(QStringLiteral("empty")).toBool());
        QVariantMap check = vault->checkTotp(QStringLiteral("jbsw y3dp ehpk 3pxp"));
        QVERIFY(check.value(QStringLiteral("ok")).toBool());
        QCOMPARE(check.value(QStringLiteral("code")).toString(), QStringLiteral("324550"));
        QCOMPARE(check.value(QStringLiteral("display")).toString(), QStringLiteral("324 550"));
        QCOMPARE(check.value(QStringLiteral("remaining")).toInt(), 10);
        check = vault->checkTotp(QStringLiteral("otpauth://totp/Forge:dev?secret=JBSWY3DPEHPK3PXP&issuer=Forge"));
        QCOMPARE(check.value(QStringLiteral("issuer")).toString(), QStringLiteral("Forge"));
        QCOMPARE(check.value(QStringLiteral("account")).toString(), QStringLiteral("dev"));
        check = vault->checkTotp(QStringLiteral("0000"));
        QVERIFY(!check.value(QStringLiteral("ok")).toBool());
        QVERIFY(!check.value(QStringLiteral("error")).toString().isEmpty());

        // A wrong key is refused; a right one is kept sealed.
        QVariantMap data = entryData(QStringLiteral("Banque"), QStringLiteral("jean@exemple.fr"), QStringLiteral("Mdp-très-secret-1"));
        data.insert(QStringLiteral("totp"), QStringLiteral("pas une clé"));
        QVariantMap r = vault->saveEntry(data);
        QVERIFY(!r.value(QStringLiteral("ok")).toBool());
        QVERIFY(r.value(QStringLiteral("error")).toString().startsWith(QStringLiteral("Clé de double authentification")));
        QCOMPARE(vault->count(), 0);
        data.insert(QStringLiteral("totp"), QStringLiteral("jbsw y3dp ehpk 3pxp"));
        r = vault->saveEntry(data);
        QVERIFY2(r.value(QStringLiteral("ok")).toBool(), qPrintable(r.value(QStringLiteral("error")).toString()));
        const QString id = r.value(QStringLiteral("id")).toString();
        QVERIFY(vault->entry(id).value(QStringLiteral("hasTotp")).toBool());
        QVERIFY(vault->model()->index(0).data(EntryListModel::HasTotpRole).toBool());
        QCOMPARE(vault->totpKey(id), QStringLiteral("JBSW Y3DP EHPK 3PXP"));
        QVariantMap code = vault->totp(id);
        QVERIFY(code.value(QStringLiteral("ok")).toBool());
        QCOMPARE(code.value(QStringLiteral("code")).toString(), QStringLiteral("324550"));
        QCOMPARE(code.value(QStringLiteral("period")).toInt(), 30);
        QVERIFY(vault->copyTotp(id));
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("324550"));
        m_clipboard->clearNow();

        // Other settings are kept as an otpauth:// URI.
        QVariantMap other = entryData(QStringLiteral("Forge"), QStringLiteral("dev"), QStringLiteral("pw-forge-123"), QStringLiteral("username"));
        other.insert(QStringLiteral("totp"), QStringLiteral("otpauth://totp/?secret=JBSWY3DPEHPK3PXP&algorithm=SHA256&digits=8&period=60"));
        const QString otherId = vault->saveEntry(other).value(QStringLiteral("id")).toString();
        QCOMPARE(vault->totp(otherId).value(QStringLiteral("code")).toString(), QStringLiteral("71205722"));
        QCOMPARE(vault->totpKey(otherId),
                 QStringLiteral("otpauth://totp/Forge:dev?secret=JBSWY3DPEHPK3PXP&issuer=Forge&algorithm=SHA256&digits=8&period=60"));

        // Not readable on disk, read back after locking.
        QFile file(vault->path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        QVERIFY(!bytes.contains("JBSWY3DP"));
        QVERIFY(!bytes.contains("otpauth"));
        vault->lock();
        QVERIFY(!vault->totp(id).value(QStringLiteral("ok")).toBool());
        QVERIFY(unlock(*vault, QStringLiteral("maître secret")).first);
        QCOMPARE(vault->totp(id).value(QStringLiteral("code")).toString(), QStringLiteral("324550"));

        // Through an encrypted backup.
        const QUrl backup = QUrl::fromLocalFile(m_dir.filePath(QStringLiteral("totp.passkeep")));
        QSignalSpy exported(vault.get(), &Vault::exportFinished);
        vault->exportBackup(backup, QStringLiteral("sauvegarde"));
        QVERIFY(exported.wait(10000));
        QVERIFY(exported.at(0).at(0).toBool());
        auto target = makeVault(QStringLiteral("t2.pkv"));
        target->setClock([] { return qint64(1700000000); });
        QVERIFY(create(*target, QStringLiteral("autre maître")));
        QSignalSpy ready(target.get(), &Vault::importReady);
        target->readBackup(backup, QStringLiteral("sauvegarde"));
        QVERIFY(ready.wait(10000));
        target->applyImport(Vault::KeepBoth);
        QCOMPARE(target->count(), 2);
        QCOMPARE(target->totp(id).value(QStringLiteral("code")).toString(), QStringLiteral("324550"));

        // Removing the key.
        data.insert(QStringLiteral("id"), id);
        data.insert(QStringLiteral("totp"), QString());
        QVERIFY(vault->saveEntry(data).value(QStringLiteral("ok")).toBool());
        QVERIFY(!vault->entry(id).value(QStringLiteral("hasTotp")).toBool());
        QVERIFY(vault->totpKey(id).isEmpty());
        QVERIFY(!vault->copyTotp(id));
    }

    void entriesWithoutPassword()
    {
        auto vault = makeVault(QStringLiteral("np.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        QVariantMap data = entryData(QStringLiteral("Banque"), QStringLiteral("jean@exemple.fr"), QString());
        QVariantMap r = vault->saveEntry(data);
        QVERIFY(!r.value(QStringLiteral("ok")).toBool());
        QCOMPARE(r.value(QStringLiteral("error")).toString(),
                 QStringLiteral("Indiquez le mot de passe (ou une clé de double authentification)."));
        // A two-factor key alone is enough; such an entry is not counted as a weak password.
        data.insert(QStringLiteral("totp"), QStringLiteral("JBSWY3DPEHPK3PXP"));
        r = vault->saveEntry(data);
        QVERIFY(r.value(QStringLiteral("ok")).toBool());
        const QString id = r.value(QStringLiteral("id")).toString();
        QVERIFY(!vault->entry(id).value(QStringLiteral("hasPassword")).toBool());
        QCOMPARE(vault->weakCount(), 0);
        QVERIFY(!vault->copyPassword(id) || vault->password(id).isEmpty());
        vault->saveEntry(entryData(QStringLiteral("Forum"), QStringLiteral("x@exemple.fr"), QStringLiteral("azerty")));
        QCOMPARE(vault->weakCount(), 1);
    }

    void googleAuthenticatorImport()
    {
        auto vault = makeVault(QStringLiteral("ga.pkv"));
        vault->setClock([] { return qint64(1700000000); });
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        auto add = [&](const QString &service, const QString &identifier, const QString &totp) {
            QVariantMap data = entryData(service, identifier, QStringLiteral("Mdp-très-secret-") + service,
                                         identifier.contains(QLatin1Char('@')) ? QStringLiteral("email") : QStringLiteral("username"));
            data.insert(QStringLiteral("totp"), totp);
            const QVariantMap r = vault->saveEntry(data);
            return r.value(QStringLiteral("id")).toString();
        };
        const QString github = add(QStringLiteral("Git Hub"), QStringLiteral("f4jtv-dev"), QString());
        const QString example = add(QStringLiteral("Example"), QStringLiteral("alice@google.com"), QStringLiteral("GEZDGNBVGY3TQOJQ"));
        const QString forum = add(QStringLiteral("Le forum"), QStringLiteral("autre"), QStringLiteral("OJQWI2LPFVVWK6JNGAYTEMZ6HY7D4PR6"));
        QVERIFY(!github.isEmpty() && !example.isEmpty() && !forum.isEmpty());
        const int weakBefore = vault->weakCount();

        // First QR code, twice, then the second one.
        QVariantMap r = vault->addMigration(Export1);
        QVERIFY2(r.value(QStringLiteral("ok")).toBool(), qPrintable(r.value(QStringLiteral("error")).toString()));
        QCOMPARE(r.value(QStringLiteral("added")).toInt(), 3);
        QCOMPARE(r.value(QStringLiteral("index")).toInt(), 1);
        QCOMPARE(r.value(QStringLiteral("size")).toInt(), 2);
        QCOMPARE(vault->migrationProgress().value(QStringLiteral("missing")).toString(), QStringLiteral("2"));
        r = vault->addMigration(Export1);
        QCOMPARE(r.value(QStringLiteral("added")).toInt(), 0);
        QCOMPARE(r.value(QStringLiteral("already")).toInt(), 3);
        QVERIFY(vault->addMigration(Export2).value(QStringLiteral("ok")).toBool());
        QCOMPARE(vault->migrationProgress().value(QStringLiteral("read")).toInt(), 2);
        QVERIFY(vault->migrationProgress().value(QStringLiteral("missing")).toString().isEmpty());
        QVERIFY(!vault->addMigration(QStringLiteral("otpauth-migration://offline?data=EAE%3D")).value(QStringLiteral("ok")).toBool());

        const QVariantList accounts = vault->migrationAccounts();
        QCOMPARE(accounts.size(), 6);
        auto status = [&](int i) { return accounts.at(i).toMap().value(QStringLiteral("status")).toString(); };
        QCOMPARE(status(0), QStringLiteral("replace"));      // Example: another key already there
        QCOMPARE(accounts.at(0).toMap().value(QStringLiteral("target")).toString(), QStringLiteral("Example (alice@google.com)"));
        QCOMPARE(status(1), QStringLiteral("attach"));       // GitHub ~ "Git Hub", same identifier
        QCOMPARE(status(2), QStringLiteral("new"));          // bob, nowhere in the vault
        QCOMPARE(status(3), QStringLiteral("unsupported"));  // HOTP
        QCOMPARE(status(4), QStringLiteral("unsupported"));  // MD5
        QCOMPARE(status(5), QStringLiteral("same"));         // same key as "Le forum", other name
        QVERIFY(!accounts.at(0).toMap().value(QStringLiteral("selected")).toBool());
        QCOMPARE(vault->migrationSelectedCount(), 2);
        vault->selectMigrationAccount(0, true);
        QCOMPARE(vault->migrationSelectedCount(), 3);

        r = vault->applyMigration();
        QVERIFY2(r.value(QStringLiteral("ok")).toBool(), qPrintable(r.value(QStringLiteral("error")).toString()));
        QCOMPARE(r.value(QStringLiteral("attached")).toInt(), 1);
        QCOMPARE(r.value(QStringLiteral("replaced")).toInt(), 1);
        QCOMPARE(r.value(QStringLiteral("created")).toInt(), 1);
        QVERIFY(vault->migrationAccounts().isEmpty());
        QCOMPARE(vault->count(), 4);
        QCOMPARE(vault->weakCount(), weakBefore);

        Totp::Params githubKey;
        githubKey.secret = "12345678901234567890";
        QCOMPARE(vault->totp(github).value(QStringLiteral("code")).toString(), Totp::code(githubKey, 1700000000));
        QCOMPARE(vault->password(github), QStringLiteral("Mdp-très-secret-Git Hub"));   // password kept
        QCOMPARE(vault->totp(example).value(QStringLiteral("code")).toString(), QStringLiteral("324550"));

        // The new entry: service and identifier from the account, no password, 8-digit SHA-256 code.
        QString bob;
        for (int row = 0; row < vault->model()->rowCount(); ++row) {
            const QModelIndex index = vault->model()->index(row);
            if (index.data(EntryListModel::IdentifierRole).toString() == QLatin1String("bob"))
                bob = index.data(EntryListModel::IdRole).toString();
        }
        QVERIFY(!bob.isEmpty());
        QCOMPARE(vault->entry(bob).value(QStringLiteral("service")).toString(), QStringLiteral("bob"));
        QVERIFY(!vault->entry(bob).value(QStringLiteral("hasPassword")).toBool());
        QCOMPARE(vault->totp(bob).value(QStringLiteral("code")).toString().size(), 8);

        // Saved: still there after a lock.
        vault->lock();
        QVERIFY(unlock(*vault, QStringLiteral("maître secret")).first);
        QCOMPARE(vault->count(), 4);
        QCOMPARE(vault->totp(bob).value(QStringLiteral("period")).toInt(), 30);

        // Locking forgets accounts read but not imported.
        QVERIFY(vault->addMigration(Export1).value(QStringLiteral("ok")).toBool());
        QCOMPARE(vault->migrationAccounts().size(), 3);
        vault->lock();
        QVERIFY(vault->migrationAccounts().isEmpty());
    }

    void editorKeyFromExport()
    {
        auto vault = makeVault(QStringLiteral("ge.pkv"));
        QVariantMap r = vault->keyFromMigration(ExportOne);
        QVERIFY(r.value(QStringLiteral("ok")).toBool());
        QCOMPARE(r.value(QStringLiteral("text")).toString(),
                 QStringLiteral("otpauth://totp/Example:alice@google.com?secret=JBSWY3DPEHPK3PXP&issuer=Example"));
        r = vault->keyFromMigration(Export1);
        QVERIFY(!r.value(QStringLiteral("ok")).toBool());
        QVERIFY(r.value(QStringLiteral("error")).toString().contains(QLatin1String("3 comptes")));
    }

    void clipboardIsCleared()
    {
        m_settings->setClipboardSeconds(1);
        auto vault = makeVault(QStringLiteral("m.pkv"));
        QVERIFY(create(*vault, QStringLiteral("maître secret")));
        const QString id = vault->saveEntry(entryData(QStringLiteral("A"), QStringLiteral("a@exemple.fr"), QStringLiteral("copie-moi")))
                               .value(QStringLiteral("id")).toString();
        QVERIFY(vault->copyPassword(id));
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("copie-moi"));
        QTRY_VERIFY_WITH_TIMEOUT(QGuiApplication::clipboard()->text().isEmpty(), 4000);

        // Something copied by another application in the meantime is left alone.
        QVERIFY(vault->copyPassword(id));
        QGuiApplication::clipboard()->setText(QStringLiteral("autre chose"));
        QTest::qWait(1500);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("autre chose"));
    }
};

QTEST_MAIN(TestVault)
#include "tst_vault.moc"
