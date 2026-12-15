// The password vault: creation, unlocking, locking, entries, master password change, and
// import/export (encrypted backup, CSV).
//
// On disk the vault is a VaultFile container (Argon2id + XChaCha20-Poly1305). While it is unlocked,
// each password and note stays sealed in memory with a random session key and is only decrypted
// when it is shown, copied, edited or saved. Locking wipes the keys and empties the list.
#pragma once

#include "crypto.h"
#include "entry.h"
#include "entrymodel.h"
#include "vaultfile.h"

#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include <functional>
#include <memory>

class SecureClipboard;

class Vault : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool exists READ exists NOTIFY existsChanged)
    Q_PROPERTY(bool unlocked READ isUnlocked NOTIFY unlockedChanged)
    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int weakCount READ weakCount NOTIFY auditChanged)
    Q_PROPERTY(int reusedCount READ reusedCount NOTIFY auditChanged)
    Q_PROPERTY(QObject *entries READ entries CONSTANT)
    Q_PROPERTY(QString path READ path CONSTANT)
    // Seconds to wait before the next unlock attempt, after several wrong passwords.
    Q_PROPERTY(int retryDelay READ retryDelay NOTIFY retryDelayChanged)
    Q_PROPERTY(int pendingImportCount READ pendingImportCount NOTIFY pendingImportChanged)
    Q_PROPERTY(int pendingImportDuplicates READ pendingImportDuplicates NOTIFY pendingImportChanged)

public:
    enum ImportMode { SkipDuplicates = 0, ReplaceDuplicates = 1, KeepBoth = 2 };
    Q_ENUM(ImportMode)

    explicit Vault(const QString &path, SecureClipboard *clipboard, QObject *parent = nullptr);
    ~Vault() override;

    // Key derivation cost of new files (tests use a cheaper one).
    void setKdfParams(const Crypto::KdfParams &params) { m_kdf = params; }

    bool exists() const;
    bool isUnlocked() const { return m_unlocked; }
    bool isBusy() const { return m_busy; }
    int count() const { return m_model.rowCount(); }
    int weakCount() const { return m_model.weakCount(); }
    int reusedCount() const { return m_model.reusedCount(); }
    QObject *entries() { return &m_filter; }
    EntryListModel *model() { return &m_model; }
    QString path() const { return m_path; }
    int retryDelay() const { return m_retryDelay; }
    int pendingImportCount() const { return int(m_pending.size()); }
    int pendingImportDuplicates() const { return m_pendingDuplicates; }

    // --- Vault ----------------------------------------------------------------------------------
    Q_INVOKABLE void create(const QString &masterPassword);          // -> createFinished
    Q_INVOKABLE void unlock(const QString &masterPassword);          // -> unlockFinished
    // Biometric unlock: opens the vault with its data key, without key derivation.
    // done(ok, keyMismatch, message) runs on the GUI thread; keyMismatch: the key does not open
    // this vault. On success unlockFinished(true) is emitted as well.
    void unlockWithKey(const Crypto::SecureBuffer &dataKey,
                       std::function<void(bool ok, bool keyMismatch, const QString &message)> done);
    // Copy of the data key while the vault is unlocked (empty otherwise), to protect it with
    // biometrics.
    Crypto::SecureBuffer dataKeyCopy() const;
    Q_INVOKABLE void lock();
    Q_INVOKABLE void changeMasterPassword(const QString &current, const QString &next); // -> changePasswordFinished
    // Forgotten master password: deletes the (locked) vault file.
    Q_INVOKABLE bool destroyVault();

    // --- Entries --------------------------------------------------------------------------------
    // {id, service, identifier, identifierType, url, hasNotes, strength, strengthLabel, reused,
    //  created, modified}; empty map if not found. No password.
    Q_INVOKABLE QVariantMap entry(const QString &id) const;
    Q_INVOKABLE QString password(const QString &id) const;
    Q_INVOKABLE QString notes(const QString &id) const;
    // data: {id ("" for a new entry), service, identifier, identifierType, password, url, notes}.
    // Returns {ok, id, error}.
    Q_INVOKABLE QVariantMap saveEntry(const QVariantMap &data);
    Q_INVOKABLE bool deleteEntry(const QString &id);
    // Another entry with the same service and identifier, or "".
    Q_INVOKABLE QString findDuplicate(const QString &service, const QString &identifier, const QString &exceptId) const;
    Q_INVOKABLE bool copyPassword(const QString &id);
    Q_INVOKABLE bool copyIdentifier(const QString &id);

    // --- Backup and CSV ------------------------------------------------------------------------
    Q_INVOKABLE void exportBackup(const QUrl &file, const QString &backupPassword);  // -> exportFinished
    Q_INVOKABLE void exportCsv(const QUrl &file);                                     // -> exportFinished
    Q_INVOKABLE void readBackup(const QUrl &file, const QString &backupPassword);    // -> importReady
    Q_INVOKABLE void readCsv(const QUrl &file);                                       // -> importReady
    // Adds the entries read by readBackup/readCsv. Returns {added, replaced, skipped}.
    Q_INVOKABLE QVariantMap applyImport(int mode);
    Q_INVOKABLE void cancelImport();
    Q_INVOKABLE QString suggestedFileName(const QString &extension) const;

    // French message for a container error.
    static QString errorMessage(VaultFile::Error error, bool backup);

signals:
    void existsChanged();
    void unlockedChanged();
    void busyChanged();
    void countChanged();
    void auditChanged();
    void retryDelayChanged();
    void pendingImportChanged();

    void createFinished(bool ok, const QString &message);
    void unlockFinished(bool ok, const QString &message);
    void changePasswordFinished(bool ok, const QString &message);
    void exportFinished(bool ok, const QString &message);
    void importReady(bool ok, const QString &message);
    // The vault could not be written to disk after a change.
    void saveFailed(const QString &message);
    // The data key was replaced (master password change).
    void dataKeyChanged();

private:
    struct OpenResult;

    void setBusy(bool busy);
    void adopt(OpenResult &result);
    void setUnlocked(bool unlocked);
    bool save(QString *error);
    QByteArray serialize(const QVector<Entry> &entries) const;   // plain JSON: wipe after use
    PlainEntry toPlain(const Entry &entry) const;
    Entry seal(PlainEntry &plain) const;                          // wipes plain's secrets
    void setPending(QVector<Entry> entries);
    void startRetryDelay();

    template<typename Result>
    void runAsync(std::function<std::shared_ptr<Result>()> work,
                  std::function<void(std::shared_ptr<Result>, bool current)> done);

    QString m_path;
    SecureClipboard *m_clipboard;
    Crypto::KdfParams m_kdf;
    bool m_unlocked = false;
    bool m_busy = false;
    quint64 m_generation = 0;     // changes at each lock: late results of a closed session are dropped

    VaultFile::Header m_header;
    Crypto::SecureBuffer m_dataKey;
    Crypto::SecureBuffer m_sessionKey;   // seals passwords and notes in memory
    Crypto::SecureBuffer m_printKey;     // keys the fingerprints of passwords
    QDateTime m_createdAt;

    EntryListModel m_model;
    EntryFilterModel m_filter;
    QVector<Entry> m_pending;
    int m_pendingDuplicates = 0;

    int m_failedAttempts = 0;
    int m_retryDelay = 0;
    QTimer m_retryTimer;
};
