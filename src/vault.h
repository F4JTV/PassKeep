// The password vault: creation, unlocking, locking, entries, master password change, and
// import/export (encrypted backup, CSV).
//
// On disk the vault is a VaultFile container (Argon2id + XChaCha20-Poly1305). While it is unlocked,
// each password, note and two-factor (TOTP) key stays sealed in memory with a random session key
// and is only decrypted when it is shown, copied, edited or saved, or when a code is computed.
// Locking wipes the keys and empties the list.
//
// For the local network sync (SyncService), the vault also keeps the deleted entries as
// tombstones (id and time of deletion) and the sync group: its key and the devices met.
#pragma once

#include "crypto.h"
#include "entry.h"
#include "entrymodel.h"
#include "sync/syncmerge.h"
#include "vaultfile.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

#include <functional>
#include <memory>

class SecureClipboard;

// A device of the sync group, as remembered by this vault.
struct SyncPeer
{
    QString device;       // random id of the device, in hexadecimal
    QString name;
    QDateTime lastSync;   // UTC, invalid if never synced
    QString address;      // last IPv4 address seen
    quint16 port = 0;     // last TCP port announced
};

class Vault : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool exists READ exists NOTIFY existsChanged)
    Q_PROPERTY(bool unlocked READ isUnlocked NOTIFY unlockedChanged)
    Q_PROPERTY(bool busy READ isBusy NOTIFY busyChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int weakCount READ weakCount NOTIFY auditChanged)
    Q_PROPERTY(int reusedCount READ reusedCount NOTIFY auditChanged)
    // Entries with a two-factor key.
    Q_PROPERTY(int totpCount READ totpCount NOTIFY auditChanged)
    Q_PROPERTY(QObject *entries READ entries CONSTANT)
    Q_PROPERTY(QString path READ path CONSTANT)
    // Seconds to wait before the next unlock attempt, after several wrong passwords.
    Q_PROPERTY(int retryDelay READ retryDelay NOTIFY retryDelayChanged)
    Q_PROPERTY(int pendingImportCount READ pendingImportCount NOTIFY pendingImportChanged)
    Q_PROPERTY(int pendingImportDuplicates READ pendingImportDuplicates NOTIFY pendingImportChanged)
    // Accounts read from the QR codes of a Google Authenticator export, waiting to be imported:
    // [{index, issuer, account, status, target, problem, selected, selectable}], status being
    // "attach" (key added to the entry target), "replace" (target has another key), "same"
    // (target already has this key), "new" (new entry without password) or "unsupported".
    Q_PROPERTY(QVariantList migrationAccounts READ migrationAccounts NOTIFY migrationChanged)
    Q_PROPERTY(int migrationSelectedCount READ migrationSelectedCount NOTIFY migrationChanged)
    // QR codes of the last export read: {size, read (count), missing (1-based numbers, "2, 3")}.
    Q_PROPERTY(QVariantMap migrationProgress READ migrationProgress NOTIFY migrationChanged)

public:
    enum ImportMode { SkipDuplicates = 0, ReplaceDuplicates = 1, KeepBoth = 2 };
    Q_ENUM(ImportMode)

    explicit Vault(const QString &path, SecureClipboard *clipboard, QObject *parent = nullptr);
    ~Vault() override;

    // Key derivation cost of new files (tests use a cheaper one).
    void setKdfParams(const Crypto::KdfParams &params) { m_kdf = params; }
    // Clock of the TOTP codes, in seconds since 1970 (tests set a fixed time).
    void setClock(std::function<qint64()> clock) { m_clock = std::move(clock); }

    // --- Local network sync (used by SyncService) ---------------------------------------------
    bool hasSyncGroup() const { return !m_syncKey.isEmpty(); }
    const Crypto::SecureBuffer &syncKey() const { return m_syncKey; }
    bool syncAuto() const { return m_syncAuto; }
    QVector<SyncPeer> syncPeers() const { return m_syncPeers; }
    // Creates or replaces the group key; joining another group forgets the devices met.
    bool setSyncGroup(const Crypto::SecureBuffer &key, QString *error);
    bool leaveSyncGroup(QString *error);
    bool setSyncAuto(bool on, QString *error);
    // Adds or updates a device of the group.
    bool rememberSyncPeer(const SyncPeer &peer, QString *error);
    bool forgetSyncPeer(const QString &device, QString *error);
    // One record per entry and per tombstone, with digests keyed by digestKey.
    QVector<SyncMerge::Record> syncRecords(const Crypto::SecureBuffer &digestKey) const;
    // Entries and tombstones of ids, for a peer: {"entries": [...], "tombstones": [...]}.
    QByteArray syncExport(const QStringList &ids) const;
    // Applies what a peer sent, where it wins over the local record (SyncMerge), in one save.
    // Returns the number of entries added, changed or deleted, or -1 if the vault could not be
    // saved (*error set, nothing changed).
    int syncApply(const QByteArray &json, const Crypto::SecureBuffer &digestKey, QString *error);

    bool exists() const;
    bool isUnlocked() const { return m_unlocked; }
    bool isBusy() const { return m_busy; }
    int count() const { return m_model.rowCount(); }
    int weakCount() const { return m_model.weakCount(); }
    int reusedCount() const { return m_model.reusedCount(); }
    int totpCount() const { return m_model.totpCount(); }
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
    // {id, service, identifier, identifierType, url, hasNotes, hasTotp, strength, strengthLabel,
    //  reused, created, modified}; empty map if not found. No password.
    Q_INVOKABLE QVariantMap entry(const QString &id) const;
    Q_INVOKABLE QString password(const QString &id) const;
    Q_INVOKABLE QString notes(const QString &id) const;
    // Two-factor key of an entry as the editor shows it (Totp::editableForm), "" if none.
    Q_INVOKABLE QString totpKey(const QString &id) const;
    // Current code of an entry: {ok, code, display (grouped digits), period, remaining (seconds),
    // counter (time step), steam}; ok is false when the entry has no usable key.
    Q_INVOKABLE QVariantMap totp(const QString &id) const;
    // Checks what is typed in the editor, with the code it gives now so that it can be compared
    // with the site: {empty, ok, error, code, display, period, remaining, counter, issuer, account}.
    Q_INVOKABLE QVariantMap checkTotp(const QString &text) const;
    // data: {id ("" for a new entry), service, identifier, identifierType, password, url, notes,
    // totp (Base32 key or otpauth:// URI, "" for none)}. Returns {ok, id, error}.
    Q_INVOKABLE QVariantMap saveEntry(const QVariantMap &data);
    Q_INVOKABLE bool deleteEntry(const QString &id);
    // Another entry with the same service and identifier, or "".
    Q_INVOKABLE QString findDuplicate(const QString &service, const QString &identifier, const QString &exceptId) const;
    Q_INVOKABLE bool copyPassword(const QString &id);
    Q_INVOKABLE bool copyIdentifier(const QString &id);
    // Copies the current TOTP code (cleared like a password).
    Q_INVOKABLE bool copyTotp(const QString &id);

    // --- Backup and CSV ------------------------------------------------------------------------
    Q_INVOKABLE void exportBackup(const QUrl &file, const QString &backupPassword);  // -> exportFinished
    Q_INVOKABLE void exportCsv(const QUrl &file);                                     // -> exportFinished
    Q_INVOKABLE void readBackup(const QUrl &file, const QString &backupPassword);    // -> importReady
    Q_INVOKABLE void readCsv(const QUrl &file);                                       // -> importReady
    // Adds the entries read by readBackup/readCsv. Returns {added, replaced, skipped}.
    Q_INVOKABLE QVariantMap applyImport(int mode);
    Q_INVOKABLE void cancelImport();
    Q_INVOKABLE QString suggestedFileName(const QString &extension) const;

    // --- Google Authenticator export ----------------------------------------------------------
    // Reads the address of one QR code of an export: {ok, error, added, already}.
    Q_INVOKABLE QVariantMap addMigration(const QString &text);
    Q_INVOKABLE void selectMigrationAccount(int index, bool selected);
    // Imports the selected accounts, in one save: {ok, error, attached, replaced, created}.
    Q_INVOKABLE QVariantMap applyMigration();
    Q_INVOKABLE void clearMigration();
    // For the entry editor: the key of an export that holds one usable account, as an
    // otpauth:// address: {ok, text} or {ok: false, error}.
    Q_INVOKABLE QVariantMap keyFromMigration(const QString &text) const;
    QVariantList migrationAccounts() const;
    int migrationSelectedCount() const;
    QVariantMap migrationProgress() const;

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
    void migrationChanged();

    void createFinished(bool ok, const QString &message);
    void unlockFinished(bool ok, const QString &message);
    void changePasswordFinished(bool ok, const QString &message);
    void exportFinished(bool ok, const QString &message);
    void importReady(bool ok, const QString &message);
    // The vault could not be written to disk after a change.
    void saveFailed(const QString &message);
    // The data key was replaced (master password change).
    void dataKeyChanged();
    // Entries or tombstones were saved: the sync service announces the new state.
    void contentChanged();
    // The sync group or its devices changed.
    void syncConfigChanged();

private:
    struct OpenResult;

    struct MigrationAccount
    {
        QString issuer;
        QString account;
        QByteArray sealedUri;     // canonical otpauth:// address, sealed with the session key
        QByteArray print;         // keyed fingerprint of the address: the same code read twice
        QByteArray secretPrint;   // keyed fingerprint of the key alone
        QString problem;          // unsupported account
        int choice = -1;          // -1: default selection, 0 or 1: chosen by the user
    };
    struct MigrationMatch
    {
        QString status;
        QString entryId;
        QString target;
    };
    // Keyed fingerprint of a two-factor key (the secret alone), "" if text is not a key.
    QByteArray keyPrint(const QString &totpText) const;
    // Fingerprint of the key of each entry that has one -> entry id.
    QHash<QByteArray, QString> entryKeyPrints() const;
    MigrationMatch matchMigration(const MigrationAccount &account, const QHash<QByteArray, QString> &keyPrints) const;
    static bool migrationSelected(const MigrationAccount &account, const MigrationMatch &match);
    void refreshMigration();

    void setBusy(bool busy);
    void adopt(OpenResult &result);
    void setUnlocked(bool unlocked);
    // Writes the vault; content: entries or tombstones changed (contentChanged() is emitted).
    bool save(QString *error, bool content = true);
    // Plain JSON, to wipe after use. withSync: tombstones and sync group, left out of backups.
    QByteArray serialize(const QVector<Entry> &entries, bool withSync = true) const;
    // Reads the tombstones and the sync group of a vault payload.
    void readSyncData(const QJsonObject &root);
    void addTombstone(const QString &id);
    // An imported entry whose id was deleted before comes back as a new change.
    void reviveImported(Entry &entry);
    PlainEntry toPlain(const Entry &entry) const;
    Entry seal(PlainEntry &plain) const;                          // wipes plain's secrets
    void setPending(QVector<Entry> entries);
    void startRetryDelay();

    template<typename Result>
    void runAsync(std::function<std::shared_ptr<Result>()> work,
                  std::function<void(std::shared_ptr<Result>, bool current)> done);

    QVariantMap codeMap(const QString &totpText) const;

    QString m_path;
    SecureClipboard *m_clipboard;
    std::function<qint64()> m_clock;
    Crypto::KdfParams m_kdf;
    bool m_unlocked = false;
    bool m_busy = false;
    quint64 m_generation = 0;     // changes at each lock: late results of a closed session are dropped

    VaultFile::Header m_header;
    Crypto::SecureBuffer m_dataKey;
    Crypto::SecureBuffer m_sessionKey;   // seals passwords and notes in memory
    Crypto::SecureBuffer m_printKey;     // keys the fingerprints of passwords
    QDateTime m_createdAt;
    QHash<QString, QDateTime> m_tombstones;   // deleted entry id -> time of deletion (UTC)
    Crypto::SecureBuffer m_syncKey;           // key of the sync group, empty if none
    QVector<SyncPeer> m_syncPeers;
    bool m_syncAuto = true;

    EntryListModel m_model;
    EntryFilterModel m_filter;
    QVector<Entry> m_pending;
    int m_pendingDuplicates = 0;
    QVector<MigrationAccount> m_migration;
    int m_migrationId = -1;              // batch id of the last export read
    int m_migrationSize = 0;
    QList<int> m_migrationRead;          // batch indexes of that export already read
    QVariantList m_migrationView;        // migrationAccounts, computed by refreshMigration()
    int m_migrationSelectedCount = 0;

    int m_failedAttempts = 0;
    int m_retryDelay = 0;
    QTimer m_retryTimer;
};
