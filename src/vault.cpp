#include "vault.h"

#include "csvio.h"
#include "fileio.h"
#include "googlemigration.h"
#include "passwordtools.h"
#include "secureclipboard.h"
#include "totp.h"

#include <QDate>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <QtConcurrent>

#include <algorithm>
#include <cstring>

namespace {

constexpr int PayloadFormat = 1;

using Crypto::SecureBuffer;

QByteArray rawView(const SecureBuffer &buffer)
{
    return QByteArray::fromRawData(reinterpret_cast<const char *>(buffer.data()), qsizetype(buffer.size()));
}

QString unsealText(const SecureBuffer &key, const QByteArray &sealed)
{
    if (sealed.isEmpty() || key.isEmpty())
        return {};
    SecureBuffer plain;
    if (!Crypto::open(key, sealed, {}, &plain))
        return {};
    return QString::fromUtf8(reinterpret_cast<const char *>(plain.data()), qsizetype(plain.size()));
}

// Seals the secrets of a plain entry with the session key; the plain secrets are wiped.
Entry sealEntry(PlainEntry &p, const SecureBuffer &sessionKey, const SecureBuffer &printKey)
{
    Entry e;
    e.id = p.id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : p.id;
    e.service = p.service;
    e.identifier = p.identifier;
    e.identifierType = p.identifierType;
    e.url = p.url;
    e.created = p.created;
    e.modified = p.modified;
    {
        const SecureBuffer password = Crypto::utf8(p.password);
        e.sealedPassword = Crypto::seal(sessionKey, password.data(), password.size());
        e.hasPassword = !password.isEmpty();
        if (e.hasPassword)
            e.passwordPrint = Crypto::fingerprint(printKey, rawView(password));
    }
    if (!p.notes.isEmpty()) {
        const SecureBuffer notes = Crypto::utf8(p.notes);
        e.sealedNotes = Crypto::seal(sessionKey, notes.data(), notes.size());
    }
    if (!p.totp.isEmpty()) {
        const SecureBuffer totp = Crypto::utf8(p.totp);
        e.sealedTotp = Crypto::seal(sessionKey, totp.data(), totp.size());
    }
    e.strength = PasswordTools::evaluate(p.password).score;
    e.updateSearchKey();
    p.wipe();
    return e;
}

// Letters and digits only, folded: "Git Hub" and "github" compare equal.
QString compact(const QString &text)
{
    QString out;
    for (const QChar c : foldForSearch(text)) {
        if (c.isLetterOrNumber())
            out.append(c);
    }
    return out;
}

// The issuer of an authenticator account names the service of the entry, or its web site.
bool serviceMatches(const Entry &e, const QString &issuer)
{
    const QString i = compact(issuer);
    if (i.isEmpty())
        return false;
    const QString s = compact(e.service);
    if (!s.isEmpty() && (s == i || (s.size() >= 3 && i.contains(s)) || (i.size() >= 3 && s.contains(i))))
        return true;
    const QString host = compact(QUrl::fromUserInput(e.url).host());
    return i.size() >= 3 && host.contains(i);
}

QString entryLabel(const Entry &e)
{
    return QStringLiteral("%1 (%2)").arg(e.service, e.identifier);
}

constexpr qint64 TombstoneDays = 400;   // a device away longer may bring a deleted entry back

// JSON payload -> entries sealed with the session key. root receives the whole payload object
// (tombstones and sync group of a vault).
bool decodeEntries(const SecureBuffer &json, const SecureBuffer &sessionKey, const SecureBuffer &printKey,
                   QVector<Entry> *entries, QDateTime *created, QJsonObject *rootOut = nullptr)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(rawView(json), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toInt(PayloadFormat) > PayloadFormat)
        return false;
    if (created)
        *created = QDateTime::fromString(root.value(QStringLiteral("created")).toString(), Qt::ISODateWithMs);
    const QJsonArray array = root.value(QStringLiteral("entries")).toArray();
    entries->reserve(array.size());
    for (const QJsonValue &value : array) {
        if (!value.isObject())
            continue;
        PlainEntry plain = PlainEntry::fromJson(value.toObject());
        entries->append(sealEntry(plain, sessionKey, printKey));
    }
    if (rootOut) {
        QJsonObject extra;
        extra.insert(QStringLiteral("tombstones"), root.value(QStringLiteral("tombstones")));
        extra.insert(QStringLiteral("sync"), root.value(QStringLiteral("sync")));
        *rootOut = extra;
    }
    return true;
}

qint64 msOf(const QDateTime &date)
{
    return date.isValid() ? date.toMSecsSinceEpoch() : 0;
}

// Digest of an entry for the sync: keyed BLAKE2b of its canonical JSON (QJsonObject sorts keys).
QByteArray entryDigest(const PlainEntry &p, const SecureBuffer &key)
{
    QByteArray json = QJsonDocument(p.toJson()).toJson(QJsonDocument::Compact);
    const QByteArray digest = Crypto::fingerprint(key, json);
    Crypto::wipe(json);
    return digest;
}

QByteArray tombstoneDigest(const QString &id, const SecureBuffer &key)
{
    return Crypto::fingerprint(key, QByteArrayLiteral("tombstone\x1f") + id.toUtf8());
}

} // namespace

// Result of a background operation: keys and entries produced off the GUI thread.
struct Vault::OpenResult
{
    VaultFile::Error error = VaultFile::Error::None;
    QString message;
    VaultFile::Header header;
    SecureBuffer dataKey;
    SecureBuffer sessionKey;
    SecureBuffer printKey;
    QVector<Entry> entries;
    QDateTime created;
    QJsonObject extra;      // tombstones and sync group of a vault
    QByteArray fileBytes;   // export: the file to write
};

Vault::Vault(const QString &path, SecureClipboard *clipboard, QObject *parent)
    : QObject(parent)
    , m_path(path)
    , m_clipboard(clipboard)
    , m_filter(&m_model)
{
    connect(&m_model, &EntryListModel::auditChanged, this, &Vault::auditChanged);
    connect(&m_model, &QAbstractItemModel::rowsInserted, this, &Vault::countChanged);
    connect(&m_model, &QAbstractItemModel::rowsRemoved, this, &Vault::countChanged);
    connect(&m_model, &QAbstractItemModel::modelReset, this, &Vault::countChanged);
    m_retryTimer.setInterval(1000);
    connect(&m_retryTimer, &QTimer::timeout, this, [this] {
        if (--m_retryDelay <= 0) {
            m_retryDelay = 0;
            m_retryTimer.stop();
        }
        emit retryDelayChanged();
    });
}

Vault::~Vault()
{
    lock();
}

bool Vault::exists() const
{
    return QFile::exists(m_path);
}

QString Vault::errorMessage(VaultFile::Error error, bool backup)
{
    switch (error) {
    case VaultFile::Error::None:
        return {};
    case VaultFile::Error::NotPasskeep:
        return QStringLiteral("Ce fichier n'est ni un coffre ni une sauvegarde Passkeep.");
    case VaultFile::Error::UnsupportedVersion:
        return QStringLiteral("Ce fichier a été créé par une version plus récente de Passkeep : mettez l'application à jour.");
    case VaultFile::Error::BadHeader:
        return QStringLiteral("Le fichier est endommagé : son en-tête est illisible.");
    case VaultFile::Error::WrongPassword:
        return backup ? QStringLiteral("Mot de passe de la sauvegarde incorrect.")
                      : QStringLiteral("Mot de passe incorrect.");
    case VaultFile::Error::Corrupted:
        return QStringLiteral("Le fichier est endommagé ou a été modifié : son contenu ne peut pas être authentifié.");
    case VaultFile::Error::OutOfMemory:
        return QStringLiteral("Mémoire insuffisante pour dériver la clé (Argon2id).");
    }
    return {};
}

void Vault::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void Vault::setUnlocked(bool unlocked)
{
    if (m_unlocked == unlocked)
        return;
    m_unlocked = unlocked;
    emit unlockedChanged();
}

template<typename Result>
void Vault::runAsync(std::function<std::shared_ptr<Result>()> work,
                     std::function<void(std::shared_ptr<Result>, bool current)> done)
{
    setBusy(true);
    const quint64 generation = m_generation;
    auto *watcher = new QFutureWatcher<std::shared_ptr<Result>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, done] {
        const std::shared_ptr<Result> result = watcher->result();
        watcher->deleteLater();
        setBusy(false);
        done(result, generation == m_generation);
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

// --- Creation, unlocking, locking ----------------------------------------------------------------

void Vault::create(const QString &masterPassword)
{
    if (m_busy || m_unlocked)
        return;
    if (exists()) {
        emit createFinished(false, QStringLiteral("Un coffre existe déjà."));
        return;
    }
    auto password = std::make_shared<SecureBuffer>(Crypto::utf8(masterPassword));
    const Crypto::KdfParams kdf = m_kdf;
    runAsync<OpenResult>(
        [password, kdf] {
            auto r = std::make_shared<OpenResult>();
            r->dataKey = Crypto::randomKey();
            r->error = VaultFile::makeHeader(VaultFile::Kind::Vault, kdf, *password, r->dataKey, &r->header);
            r->sessionKey = Crypto::randomKey();
            r->printKey = Crypto::randomKey();
            return r;
        },
        [this](std::shared_ptr<OpenResult> r, bool) {
            if (r->error != VaultFile::Error::None) {
                emit createFinished(false, errorMessage(r->error, false));
                return;
            }
            m_header = r->header;
            m_dataKey = std::move(r->dataKey);
            m_sessionKey = std::move(r->sessionKey);
            m_printKey = std::move(r->printKey);
            m_createdAt = QDateTime::currentDateTimeUtc();
            m_model.clear();
            QString error;
            if (!save(&error)) {
                m_dataKey.clear();
                m_sessionKey.clear();
                m_printKey.clear();
                emit createFinished(false, error);
                return;
            }
            m_failedAttempts = 0;
            setUnlocked(true);
            emit existsChanged();
            emit createFinished(true, {});
        });
}

void Vault::unlock(const QString &masterPassword)
{
    if (m_busy || m_unlocked)
        return;
    if (m_retryDelay > 0) {
        emit unlockFinished(false, QStringLiteral("Patientez %1 s avant un nouvel essai.").arg(m_retryDelay));
        return;
    }
    QByteArray file;
    QString error;
    if (!FileIO::read(QUrl::fromLocalFile(m_path), &file, &error)) {
        emit unlockFinished(false, error);
        return;
    }
    auto password = std::make_shared<SecureBuffer>(Crypto::utf8(masterPassword));
    runAsync<OpenResult>(
        [file, password] {
            auto r = std::make_shared<OpenResult>();
            SecureBuffer json;
            r->error = VaultFile::decrypt(file, *password, &r->header, &r->dataKey, &json);
            if (r->error != VaultFile::Error::None)
                return r;
            r->sessionKey = Crypto::randomKey();
            r->printKey = Crypto::randomKey();
            if (!decodeEntries(json, r->sessionKey, r->printKey, &r->entries, &r->created, &r->extra))
                r->error = VaultFile::Error::Corrupted;
            return r;
        },
        [this](std::shared_ptr<OpenResult> r, bool) {
            if (r->error != VaultFile::Error::None) {
                if (r->error == VaultFile::Error::WrongPassword) {
                    ++m_failedAttempts;
                    startRetryDelay();
                }
                emit unlockFinished(false, errorMessage(r->error, false));
                return;
            }
            adopt(*r);
        });
}

void Vault::unlockWithKey(const Crypto::SecureBuffer &dataKey, std::function<void(bool, bool, const QString &)> done)
{
    if (m_busy || m_unlocked) {
        done(false, false, QStringLiteral("Le coffre est occupé."));
        return;
    }
    QByteArray file;
    QString error;
    if (!FileIO::read(QUrl::fromLocalFile(m_path), &file, &error)) {
        done(false, false, error);
        return;
    }
    auto key = std::make_shared<SecureBuffer>(dataKey.clone());
    runAsync<OpenResult>(
        [file, key] {
            auto r = std::make_shared<OpenResult>();
            r->error = VaultFile::parseHeader(file, &r->header);
            if (r->error != VaultFile::Error::None)
                return r;
            // No key derivation: the payload authenticates only with the right data key.
            SecureBuffer json;
            r->error = VaultFile::decodePayload(file, r->header, *key, &json);
            if (r->error != VaultFile::Error::None)
                return r;
            r->dataKey = key->clone();
            r->sessionKey = Crypto::randomKey();
            r->printKey = Crypto::randomKey();
            if (!decodeEntries(json, r->sessionKey, r->printKey, &r->entries, &r->created, &r->extra))
                r->error = VaultFile::Error::Corrupted;
            return r;
        },
        [this, done](std::shared_ptr<OpenResult> r, bool) {
            if (r->error != VaultFile::Error::None) {
                // The payload does not authenticate with this key: it belongs to another vault or
                // to the data key before a master password change.
                const bool mismatch = r->error == VaultFile::Error::Corrupted;
                done(false, mismatch, mismatch ? QStringLiteral("La clé enregistrée pour la biométrie n'ouvre pas ce coffre.")
                                               : errorMessage(r->error, false));
                return;
            }
            adopt(*r);
            done(true, false, QString());
        });
}

void Vault::adopt(OpenResult &r)
{
    m_failedAttempts = 0;
    m_header = r.header;
    m_dataKey = std::move(r.dataKey);
    m_sessionKey = std::move(r.sessionKey);
    m_printKey = std::move(r.printKey);
    m_createdAt = r.created.isValid() ? r.created : QDateTime::currentDateTimeUtc();
    m_model.reset(std::move(r.entries));
    readSyncData(r.extra);
    r.extra = QJsonObject();
    setUnlocked(true);
    emit unlockFinished(true, {});
}

Crypto::SecureBuffer Vault::dataKeyCopy() const
{
    return m_unlocked ? m_dataKey.clone() : Crypto::SecureBuffer();
}

void Vault::startRetryDelay()
{
    // From the third wrong password: 5 s, 10 s, 20 s, 40 s, then 60 s.
    if (m_failedAttempts < 3)
        return;
    m_retryDelay = qMin(5 << qMin(m_failedAttempts - 3, 4), 60);
    m_retryTimer.start();
    emit retryDelayChanged();
}

void Vault::lock()
{
    clearMigration();
    ++m_generation;
    m_pending.clear();
    m_pendingDuplicates = 0;
    emit pendingImportChanged();
    if (!m_unlocked && m_dataKey.isEmpty())
        return;
    m_dataKey.clear();
    m_sessionKey.clear();
    m_printKey.clear();
    m_tombstones.clear();
    m_syncKey.clear();
    m_syncPeers.clear();
    m_syncAuto = true;
    m_header = VaultFile::Header();
    m_filter.setSearch(QString());
    m_filter.setMode(0);
    m_model.clear();
    setUnlocked(false);
}

void Vault::changeMasterPassword(const QString &current, const QString &next)
{
    if (m_busy || !m_unlocked)
        return;
    auto currentPassword = std::make_shared<SecureBuffer>(Crypto::utf8(current));
    auto nextPassword = std::make_shared<SecureBuffer>(Crypto::utf8(next));
    const VaultFile::Header header = m_header;
    const Crypto::KdfParams kdf = m_kdf;
    runAsync<OpenResult>(
        [currentPassword, nextPassword, header, kdf] {
            auto r = std::make_shared<OpenResult>();
            SecureBuffer oldKey;
            r->error = VaultFile::unsealKey(header, *currentPassword, &oldKey);
            if (r->error != VaultFile::Error::None)
                return r;
            // New data key as well: someone who learnt the old password and kept the old data key
            // cannot read the files written from now on.
            r->dataKey = Crypto::randomKey();
            r->error = VaultFile::makeHeader(VaultFile::Kind::Vault, kdf, *nextPassword, r->dataKey, &r->header);
            return r;
        },
        [this](std::shared_ptr<OpenResult> r, bool current) {
            if (!current) {
                emit changePasswordFinished(false, QStringLiteral("Le coffre a été verrouillé entre-temps."));
                return;
            }
            if (r->error != VaultFile::Error::None) {
                emit changePasswordFinished(false, r->error == VaultFile::Error::WrongPassword
                                                       ? QStringLiteral("Le mot de passe maître actuel est incorrect.")
                                                       : errorMessage(r->error, false));
                return;
            }
            VaultFile::Header oldHeader = m_header;
            SecureBuffer oldKey = std::move(m_dataKey);
            m_header = r->header;
            m_dataKey = std::move(r->dataKey);
            QString error;
            if (!save(&error)) {
                m_header = oldHeader;
                m_dataKey = std::move(oldKey);
                emit changePasswordFinished(false, error);
                return;
            }
            emit changePasswordFinished(true, {});
            // Keys derived from the old data key (biometric unlock) no longer open the vault.
            emit dataKeyChanged();
        });
}

bool Vault::destroyVault()
{
    if (m_unlocked || m_busy)
        return false;
    if (exists() && !QFile::remove(m_path))
        return false;
    m_failedAttempts = 0;
    m_retryDelay = 0;
    m_retryTimer.stop();
    emit retryDelayChanged();
    emit existsChanged();
    return true;
}

// --- Persistence -----------------------------------------------------------------------------------

PlainEntry Vault::toPlain(const Entry &e) const
{
    PlainEntry p;
    p.id = e.id;
    p.service = e.service;
    p.identifier = e.identifier;
    p.identifierType = e.identifierType;
    p.url = e.url;
    p.password = unsealText(m_sessionKey, e.sealedPassword);
    p.notes = unsealText(m_sessionKey, e.sealedNotes);
    p.totp = unsealText(m_sessionKey, e.sealedTotp);
    p.created = e.created;
    p.modified = e.modified;
    return p;
}

Entry Vault::seal(PlainEntry &plain) const
{
    return sealEntry(plain, m_sessionKey, m_printKey);
}

QByteArray Vault::serialize(const QVector<Entry> &entries, bool withSync) const
{
    QJsonArray array;
    for (const Entry &e : entries) {
        PlainEntry p = toPlain(e);
        array.append(p.toJson());
        p.wipe();
    }
    QJsonObject root;
    root.insert(QStringLiteral("app"), QStringLiteral("Passkeep"));
    root.insert(QStringLiteral("format"), PayloadFormat);
    root.insert(QStringLiteral("created"), m_createdAt.toUTC().toString(Qt::ISODateWithMs));
    root.insert(QStringLiteral("saved"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    root.insert(QStringLiteral("entries"), array);
    if (withSync) {
        if (!m_tombstones.isEmpty()) {
            QJsonArray tombstones;
            for (auto it = m_tombstones.cbegin(); it != m_tombstones.cend(); ++it) {
                tombstones.append(QJsonObject{{QStringLiteral("id"), it.key()},
                                              {QStringLiteral("deleted"), it.value().toUTC().toString(Qt::ISODateWithMs)}});
            }
            root.insert(QStringLiteral("tombstones"), tombstones);
        }
        if (!m_syncKey.isEmpty()) {
            QJsonArray peers;
            for (const SyncPeer &peer : m_syncPeers) {
                QJsonObject o{{QStringLiteral("device"), peer.device}, {QStringLiteral("name"), peer.name}};
                if (peer.lastSync.isValid())
                    o.insert(QStringLiteral("lastSync"), peer.lastSync.toUTC().toString(Qt::ISODateWithMs));
                if (!peer.address.isEmpty()) {
                    o.insert(QStringLiteral("address"), peer.address);
                    o.insert(QStringLiteral("port"), int(peer.port));
                }
                peers.append(o);
            }
            const QByteArray key(reinterpret_cast<const char *>(m_syncKey.data()), qsizetype(m_syncKey.size()));
            root.insert(QStringLiteral("sync"), QJsonObject{
                {QStringLiteral("group"), QString::fromLatin1(key.toBase64())},
                {QStringLiteral("auto"), m_syncAuto},
                {QStringLiteral("peers"), peers},
            });
        }
    }
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void Vault::readSyncData(const QJsonObject &root)
{
    m_tombstones.clear();
    const qint64 oldest = QDateTime::currentMSecsSinceEpoch() - TombstoneDays * 24 * 3600 * 1000;
    for (const QJsonValue &value : root.value(QStringLiteral("tombstones")).toArray()) {
        const QJsonObject o = value.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        const QDateTime deleted = QDateTime::fromString(o.value(QStringLiteral("deleted")).toString(), Qt::ISODateWithMs);
        if (!id.isEmpty() && deleted.isValid() && deleted.toMSecsSinceEpoch() >= oldest)
            m_tombstones.insert(id, deleted);
    }
    m_syncKey.clear();
    m_syncPeers.clear();
    m_syncAuto = true;
    const QJsonObject sync = root.value(QStringLiteral("sync")).toObject();
    QByteArray key = QByteArray::fromBase64(sync.value(QStringLiteral("group")).toString().toLatin1());
    if (key.size() == Crypto::KeySize) {
        m_syncKey = SecureBuffer(key.constData(), std::size_t(key.size()));
        m_syncAuto = sync.value(QStringLiteral("auto")).toBool(true);
        for (const QJsonValue &value : sync.value(QStringLiteral("peers")).toArray()) {
            const QJsonObject o = value.toObject();
            SyncPeer peer;
            peer.device = o.value(QStringLiteral("device")).toString();
            peer.name = o.value(QStringLiteral("name")).toString();
            peer.lastSync = QDateTime::fromString(o.value(QStringLiteral("lastSync")).toString(), Qt::ISODateWithMs);
            peer.address = o.value(QStringLiteral("address")).toString();
            peer.port = quint16(o.value(QStringLiteral("port")).toInt());
            if (!peer.device.isEmpty())
                m_syncPeers.append(peer);
        }
    }
    Crypto::wipe(key);
    emit syncConfigChanged();
}

void Vault::addTombstone(const QString &id)
{
    m_tombstones.insert(id, QDateTime::currentDateTimeUtc());
}

void Vault::reviveImported(Entry &entry)
{
    if (m_tombstones.remove(entry.id) > 0)
        entry.modified = QDateTime::currentDateTimeUtc();
}

bool Vault::save(QString *error, bool content)
{
    if (m_dataKey.isEmpty()) {
        *error = QStringLiteral("Le coffre est verrouillé.");
        return false;
    }
    QByteArray json = serialize(m_model.entries());
    const QByteArray file = VaultFile::encode(m_header, m_dataKey, json);
    Crypto::wipe(json);
    if (!FileIO::writeLocalAtomic(m_path, file, error))
        return false;
    if (content)
        emit contentChanged();
    return true;
}

// --- Entries -------------------------------------------------------------------------------------

QVariantMap Vault::entry(const QString &id) const
{
    const int row = m_model.indexOf(id);
    if (row < 0)
        return {};
    const Entry *e = &m_model.entries().at(row);
    const QModelIndex index = m_model.index(row);
    return {
        {QStringLiteral("initial"), index.data(EntryListModel::InitialRole)},
        {QStringLiteral("colorIndex"), index.data(EntryListModel::ColorIndexRole)},
        {QStringLiteral("id"), e->id},
        {QStringLiteral("service"), e->service},
        {QStringLiteral("identifier"), e->identifier},
        {QStringLiteral("identifierType"), identifierTypeName(e->identifierType)},
        {QStringLiteral("url"), e->url},
        {QStringLiteral("hasNotes"), e->hasNotes()},
        {QStringLiteral("hasTotp"), e->hasTotp()},
        {QStringLiteral("hasPassword"), e->hasPassword},
        {QStringLiteral("strength"), e->strength},
        {QStringLiteral("strengthLabel"), PasswordTools::scoreLabel(e->strength)},
        {QStringLiteral("reused"), m_model.isReused(*e)},
        {QStringLiteral("created"), e->created.toLocalTime()},
        {QStringLiteral("modified"), e->modified.toLocalTime()},
    };
}

QString Vault::password(const QString &id) const
{
    const Entry *e = m_model.find(id);
    return e ? unsealText(m_sessionKey, e->sealedPassword) : QString();
}

QString Vault::notes(const QString &id) const
{
    const Entry *e = m_model.find(id);
    return e ? unsealText(m_sessionKey, e->sealedNotes) : QString();
}

QString Vault::totpKey(const QString &id) const
{
    const Entry *e = m_model.find(id);
    if (!e || !e->hasTotp())
        return {};
    QString uri = unsealText(m_sessionKey, e->sealedTotp);
    Totp::Params p;
    if (!Totp::parse(uri, &p))
        return uri;     // shown as it is, so that it can be corrected
    Crypto::wipe(uri);
    QString form = Totp::editableForm(p);
    p.wipe();
    return form;
}

QVariantMap Vault::codeMap(const QString &totpText) const
{
    Totp::Params p;
    QString error;
    if (!Totp::parse(totpText, &p, &error))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    const qint64 now = m_clock ? m_clock() : QDateTime::currentSecsSinceEpoch();
    const QString code = Totp::code(p, now);
    QVariantMap map{
        {QStringLiteral("ok"), true},
        {QStringLiteral("code"), code},
        {QStringLiteral("display"), Totp::grouped(code)},
        {QStringLiteral("period"), p.period},
        {QStringLiteral("remaining"), Totp::remaining(p, now)},
        {QStringLiteral("counter"), double(Totp::counter(p, now))},
        {QStringLiteral("steam"), p.steam},
        {QStringLiteral("issuer"), p.issuer},
        {QStringLiteral("account"), p.account},
    };
    p.wipe();
    return map;
}

QVariantMap Vault::totp(const QString &id) const
{
    const Entry *e = m_model.find(id);
    if (!e || !e->hasTotp())
        return {{QStringLiteral("ok"), false}};
    QString uri = unsealText(m_sessionKey, e->sealedTotp);
    QVariantMap map = codeMap(uri);
    Crypto::wipe(uri);
    map.remove(QStringLiteral("issuer"));
    map.remove(QStringLiteral("account"));
    return map;
}

QVariantMap Vault::checkTotp(const QString &text) const
{
    if (text.trimmed().isEmpty())
        return {{QStringLiteral("empty"), true}, {QStringLiteral("ok"), false}};
    QVariantMap map = codeMap(text);
    map.insert(QStringLiteral("empty"), false);
    return map;
}

bool Vault::copyTotp(const QString &id)
{
    const QVariantMap map = totp(id);
    if (!map.value(QStringLiteral("ok")).toBool() || !m_clipboard)
        return false;
    QString code = map.value(QStringLiteral("code")).toString();
    m_clipboard->copy(code, true);
    Crypto::wipe(code);
    return true;
}

QVariantMap Vault::saveEntry(const QVariantMap &data)
{
    auto fail = [](const QString &message) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), message}};
    };
    if (!m_unlocked)
        return fail(QStringLiteral("Le coffre est verrouillé."));

    PlainEntry p;
    p.id = data.value(QStringLiteral("id")).toString();
    p.service = data.value(QStringLiteral("service")).toString().trimmed();
    p.identifier = data.value(QStringLiteral("identifier")).toString().trimmed();
    p.identifierType = identifierTypeFromName(data.value(QStringLiteral("identifierType")).toString());
    p.password = data.value(QStringLiteral("password")).toString();
    p.url = data.value(QStringLiteral("url")).toString().trimmed();
    p.notes = data.value(QStringLiteral("notes")).toString();
    QString totpText = data.value(QStringLiteral("totp")).toString().trimmed();

    QString problem;
    if (p.service.isEmpty())
        problem = QStringLiteral("Indiquez le nom du service ou du site.");
    else if (p.identifier.isEmpty())
        problem = p.identifierType == IdentifierType::Email ? QStringLiteral("Indiquez l'adresse mail.")
                                                             : QStringLiteral("Indiquez le pseudo.");
    else if (p.identifierType == IdentifierType::Email && !looksLikeEmail(p.identifier))
        problem = QStringLiteral("L'adresse mail n'est pas valide.");
    // An entry may hold a two-factor key alone, as in an authenticator application.
    else if (p.password.isEmpty() && totpText.isEmpty())
        problem = QStringLiteral("Indiquez le mot de passe (ou une clé de double authentification).");
    else if (!totpText.isEmpty()) {
        QString error;
        p.totp = Totp::canonical(totpText, p.service, p.identifier, &error);
        if (p.totp.isEmpty())
            problem = QStringLiteral("Clé de double authentification : %1").arg(error);
    }
    Crypto::wipe(totpText);
    if (!problem.isEmpty()) {
        p.wipe();
        return fail(problem);
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const int row = p.id.isEmpty() ? -1 : m_model.indexOf(p.id);
    if (row >= 0) {
        p.created = m_model.entries().at(row).created;
    } else {
        p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        p.created = now;
    }
    p.modified = now;
    const Entry sealed = seal(p);

    // Applies the change, saves, and puts the list back if the file cannot be written.
    const QVector<Entry> before = m_model.entries();
    if (row >= 0)
        m_model.replace(row, sealed);
    else
        m_model.add(sealed);
    QString error;
    if (!save(&error)) {
        m_model.reset(before);
        emit saveFailed(error);
        return fail(error);
    }
    return {{QStringLiteral("ok"), true}, {QStringLiteral("id"), sealed.id}};
}

bool Vault::deleteEntry(const QString &id)
{
    const int row = m_model.indexOf(id);
    if (!m_unlocked || row < 0)
        return false;
    const QVector<Entry> before = m_model.entries();
    const QHash<QString, QDateTime> tombstonesBefore = m_tombstones;
    m_model.remove(row);
    addTombstone(id);
    QString error;
    if (!save(&error)) {
        m_model.reset(before);
        m_tombstones = tombstonesBefore;
        emit saveFailed(error);
        return false;
    }
    return true;
}

QString Vault::findDuplicate(const QString &service, const QString &identifier, const QString &exceptId) const
{
    const int row = m_model.indexOfDuplicate(service, identifier, exceptId);
    return row >= 0 ? m_model.entries().at(row).id : QString();
}

bool Vault::copyPassword(const QString &id)
{
    const Entry *e = m_model.find(id);
    if (!e || !m_clipboard)
        return false;
    QString text = unsealText(m_sessionKey, e->sealedPassword);
    m_clipboard->copy(text, true);
    Crypto::wipe(text);
    return true;
}

bool Vault::copyIdentifier(const QString &id)
{
    const Entry *e = m_model.find(id);
    if (!e || !m_clipboard)
        return false;
    m_clipboard->copy(e->identifier, true);
    return true;
}

// --- Backup and CSV --------------------------------------------------------------------------------

QString Vault::suggestedFileName(const QString &extension) const
{
    return QStringLiteral("passkeep-%1.%2").arg(QDate::currentDate().toString(Qt::ISODate), extension);
}

void Vault::exportBackup(const QUrl &file, const QString &backupPassword)
{
    if (m_busy || !m_unlocked)
        return;
    QByteArray plainJson = serialize(m_model.entries(), false);
    auto json = std::make_shared<SecureBuffer>(plainJson.constData(), std::size_t(plainJson.size()));
    Crypto::wipe(plainJson);
    auto password = std::make_shared<SecureBuffer>(Crypto::utf8(backupPassword));
    const Crypto::KdfParams kdf = m_kdf;
    const int count = m_model.rowCount();
    runAsync<OpenResult>(
        [json, password, kdf] {
            auto r = std::make_shared<OpenResult>();
            const SecureBuffer key = Crypto::randomKey();
            r->error = VaultFile::makeHeader(VaultFile::Kind::Backup, kdf, *password, key, &r->header);
            if (r->error == VaultFile::Error::None)
                r->fileBytes = VaultFile::encode(r->header, key, rawView(*json));
            return r;
        },
        [this, file, count](std::shared_ptr<OpenResult> r, bool) {
            if (r->error != VaultFile::Error::None) {
                emit exportFinished(false, errorMessage(r->error, true));
                return;
            }
            QString error;
            if (!FileIO::write(file, r->fileBytes, &error)) {
                emit exportFinished(false, error);
                return;
            }
            emit exportFinished(true, count > 1 ? QStringLiteral("%1 identifiants sauvegardés.").arg(count)
                                                : QStringLiteral("%1 identifiant sauvegardé.").arg(count));
        });
}

void Vault::exportCsv(const QUrl &file)
{
    if (m_busy || !m_unlocked)
        return;
    QVector<PlainEntry> plain;
    plain.reserve(m_model.rowCount());
    for (const Entry &e : m_model.entries())
        plain.append(toPlain(e));
    QByteArray bytes = Csv::exportEntries(plain);
    for (PlainEntry &p : plain)
        p.wipe();
    QString error;
    const bool ok = FileIO::write(file, bytes, &error);
    Crypto::wipe(bytes);
    const int count = int(plain.size());
    emit exportFinished(ok, ok ? (count > 1 ? QStringLiteral("%1 identifiants exportés en clair.").arg(count)
                                            : QStringLiteral("%1 identifiant exporté en clair.").arg(count))
                               : error);
}

void Vault::setPending(QVector<Entry> entries)
{
    m_pending = std::move(entries);
    // Duplicates of entries already in the vault, or of entries earlier in the same file.
    m_pendingDuplicates = 0;
    QSet<QString> keys;
    for (const Entry &e : m_model.entries())
        keys.insert(duplicateKey(e.service, e.identifier));
    for (const Entry &e : std::as_const(m_pending)) {
        const QString key = duplicateKey(e.service, e.identifier);
        if (keys.contains(key))
            ++m_pendingDuplicates;
        keys.insert(key);
    }
    emit pendingImportChanged();
}

void Vault::readBackup(const QUrl &file, const QString &backupPassword)
{
    if (m_busy || !m_unlocked)
        return;
    QByteArray bytes;
    QString error;
    if (!FileIO::read(file, &bytes, &error)) {
        emit importReady(false, error);
        return;
    }
    auto password = std::make_shared<SecureBuffer>(Crypto::utf8(backupPassword));
    auto sessionKey = std::make_shared<SecureBuffer>(m_sessionKey.clone());
    auto printKey = std::make_shared<SecureBuffer>(m_printKey.clone());
    runAsync<OpenResult>(
        [bytes, password, sessionKey, printKey] {
            auto r = std::make_shared<OpenResult>();
            SecureBuffer json, key;
            r->error = VaultFile::decrypt(bytes, *password, &r->header, &key, &json);
            if (r->error == VaultFile::Error::None && !decodeEntries(json, *sessionKey, *printKey, &r->entries, nullptr))
                r->error = VaultFile::Error::Corrupted;
            return r;
        },
        [this](std::shared_ptr<OpenResult> r, bool current) {
            if (!current)
                return;
            if (r->error != VaultFile::Error::None) {
                emit importReady(false, errorMessage(r->error, true));
                return;
            }
            if (r->entries.isEmpty()) {
                emit importReady(false, QStringLiteral("La sauvegarde ne contient aucun identifiant."));
                return;
            }
            setPending(std::move(r->entries));
            emit importReady(true, {});
        });
}

void Vault::readCsv(const QUrl &file)
{
    if (m_busy || !m_unlocked)
        return;
    QByteArray bytes;
    QString error;
    if (!FileIO::read(file, &bytes, &error)) {
        emit importReady(false, error);
        return;
    }
    Csv::ImportResult result = Csv::importEntries(bytes);
    Crypto::wipe(bytes);
    if (!result.error.isEmpty()) {
        emit importReady(false, result.error);
        return;
    }
    QVector<Entry> entries;
    entries.reserve(result.entries.size());
    for (PlainEntry &p : result.entries)
        entries.append(seal(p));
    setPending(std::move(entries));
    QString message = QStringLiteral("Format reconnu : %1.").arg(result.format);
    if (result.skipped > 0)
        message += QStringLiteral(" %1 ligne(s) sans identifiant ni mot de passe ignorée(s).").arg(result.skipped);
    if (result.totpImported > 0)
        message += QStringLiteral(" %1 clé(s) de double authentification.").arg(result.totpImported);
    if (result.totpRejected > 0)
        message += QStringLiteral(" %1 clé(s) de double authentification non reconnue(s), recopiée(s) dans les notes.")
                       .arg(result.totpRejected);
    emit importReady(true, message);
}

QVariantMap Vault::applyImport(int mode)
{
    int added = 0, replaced = 0, skipped = 0;
    if (m_unlocked && !m_pending.isEmpty()) {
        const QVector<Entry> before = m_model.entries();
        QVector<Entry> entries = before;
        const QHash<QString, QDateTime> tombstonesBefore = m_tombstones;
        QHash<QString, int> byKey;
        QSet<QString> ids;
        for (int i = 0; i < entries.size(); ++i) {
            byKey.insert(duplicateKey(entries.at(i).service, entries.at(i).identifier), i);
            ids.insert(entries.at(i).id);
        }
        for (Entry e : std::as_const(m_pending)) {
            const QString key = duplicateKey(e.service, e.identifier);
            const auto it = byKey.constFind(key);
            if (it != byKey.cend() && mode == SkipDuplicates) {
                ++skipped;
                continue;
            }
            if (it != byKey.cend() && mode == ReplaceDuplicates) {
                Entry &target = entries[it.value()];
                e.id = target.id;
                e.created = target.created;
                e.modified = QDateTime::currentDateTimeUtc();
                target = e;
                ++replaced;
                continue;
            }
            if (ids.contains(e.id))
                e.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            reviveImported(e);
            ids.insert(e.id);
            byKey.insert(key, int(entries.size()));
            entries.append(e);
            ++added;
        }
        m_model.reset(entries);
        QString error;
        if (!save(&error)) {
            m_model.reset(before);
            m_tombstones = tombstonesBefore;
            emit saveFailed(error);
            added = replaced = 0;
            skipped = int(m_pending.size());
        }
    }
    cancelImport();
    return {{QStringLiteral("added"), added}, {QStringLiteral("replaced"), replaced}, {QStringLiteral("skipped"), skipped}};
}

void Vault::cancelImport()
{
    m_pending.clear();
    m_pendingDuplicates = 0;
    emit pendingImportChanged();
}

// --- Google Authenticator export -------------------------------------------------------------------

QByteArray Vault::keyPrint(const QString &totpText) const
{
    Totp::Params params;
    if (m_printKey.isEmpty() || !Totp::parse(totpText, &params))
        return {};
    QByteArray tagged = QByteArrayLiteral("totp\x1f") + params.secret;
    params.wipe();
    const QByteArray print = Crypto::fingerprint(m_printKey, tagged);
    Crypto::wipe(tagged);
    return print;
}

QHash<QByteArray, QString> Vault::entryKeyPrints() const
{
    QHash<QByteArray, QString> prints;
    for (const Entry &e : m_model.entries()) {
        if (!e.hasTotp())
            continue;
        QString uri = unsealText(m_sessionKey, e.sealedTotp);
        const QByteArray print = keyPrint(uri);
        Crypto::wipe(uri);
        if (!print.isEmpty() && !prints.contains(print))
            prints.insert(print, e.id);
    }
    return prints;
}

Vault::MigrationMatch Vault::matchMigration(const MigrationAccount &account,
                                            const QHash<QByteArray, QString> &keyPrints) const
{
    if (!account.problem.isEmpty())
        return {QStringLiteral("unsupported"), {}, {}};
    // The same key is already in an entry, whatever its name.
    const QString sameId = keyPrints.value(account.secretPrint);
    if (!sameId.isEmpty()) {
        const Entry *e = m_model.find(sameId);
        return {QStringLiteral("same"), sameId, e ? entryLabel(*e) : QString()};
    }
    // The same account: identifier, and service or site named like the issuer. Without issuer,
    // only an identifier found once.
    const QString who = foldForSearch(account.account.trimmed());
    const Entry *found = nullptr;
    int count = 0;
    if (!who.isEmpty()) {
        for (const Entry &e : m_model.entries()) {
            if (foldForSearch(e.identifier.trimmed()) != who)
                continue;
            if (!account.issuer.isEmpty() && !serviceMatches(e, account.issuer))
                continue;
            ++count;
            if (!found || (found->hasTotp() && !e.hasTotp()))
                found = &e;
        }
    }
    if (found && (!account.issuer.isEmpty() || count == 1))
        return {found->hasTotp() ? QStringLiteral("replace") : QStringLiteral("attach"), found->id, entryLabel(*found)};
    return {QStringLiteral("new"), {}, {}};
}

bool Vault::migrationSelected(const MigrationAccount &account, const MigrationMatch &match)
{
    if (match.status == QLatin1String("unsupported") || match.status == QLatin1String("same"))
        return false;
    if (account.choice >= 0)
        return account.choice == 1;
    // Replacing another key is never done unless asked.
    return match.status != QLatin1String("replace");
}

void Vault::refreshMigration()
{
    const QHash<QByteArray, QString> prints = entryKeyPrints();
    QVariantList view;
    int selected = 0;
    for (int i = 0; i < m_migration.size(); ++i) {
        const MigrationAccount &a = m_migration.at(i);
        const MigrationMatch match = matchMigration(a, prints);
        const bool isSelected = migrationSelected(a, match);
        if (isSelected)
            ++selected;
        view.append(QVariantMap{
            {QStringLiteral("index"), i},
            {QStringLiteral("issuer"), a.issuer},
            {QStringLiteral("account"), a.account},
            {QStringLiteral("status"), match.status},
            {QStringLiteral("target"), match.target},
            {QStringLiteral("problem"), a.problem},
            {QStringLiteral("selected"), isSelected},
            {QStringLiteral("selectable"), match.status != QLatin1String("unsupported")
                                               && match.status != QLatin1String("same")},
        });
    }
    m_migrationView = view;
    m_migrationSelectedCount = selected;
    emit migrationChanged();
}

QVariantList Vault::migrationAccounts() const
{
    return m_migrationView;
}

int Vault::migrationSelectedCount() const
{
    return m_migrationSelectedCount;
}

QVariantMap Vault::migrationProgress() const
{
    if (m_migrationSize <= 0)
        return {{QStringLiteral("size"), 0}, {QStringLiteral("read"), 0}, {QStringLiteral("missing"), QString()}};
    QStringList missing;
    for (int i = 0; i < m_migrationSize; ++i) {
        if (!m_migrationRead.contains(i))
            missing.append(QString::number(i + 1));
    }
    return {
        {QStringLiteral("size"), m_migrationSize},
        {QStringLiteral("read"), int(m_migrationRead.size())},
        {QStringLiteral("missing"), missing.join(QStringLiteral(", "))},
    };
}

QVariantMap Vault::addMigration(const QString &text)
{
    auto fail = [](const QString &message) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), message}};
    };
    if (!m_unlocked)
        return fail(QStringLiteral("Le coffre est verrouillé."));
    GoogleMigration::Batch batch;
    QString error;
    if (!GoogleMigration::parse(text, &batch, &error))
        return fail(error);

    int added = 0, already = 0;
    for (GoogleMigration::Account &a : batch.accounts) {
        MigrationAccount m;
        m.issuer = a.params.issuer;
        m.account = a.params.account;
        m.problem = a.problem;
        if (a.usable()) {
            QString uri = Totp::toUri(a.params);
            const SecureBuffer bytes = Crypto::utf8(uri);
            m.print = Crypto::fingerprint(m_printKey, rawView(bytes));
            m.secretPrint = keyPrint(uri);
            m.sealedUri = Crypto::seal(m_sessionKey, bytes.data(), bytes.size());
            Crypto::wipe(uri);
        } else {
            m.print = Crypto::fingerprint(m_printKey, (m.issuer + QLatin1Char('\x1f') + m.account
                                                       + QLatin1Char('\x1f') + m.problem).toUtf8());
        }
        const bool known = std::any_of(m_migration.cbegin(), m_migration.cend(),
                                       [&m](const MigrationAccount &other) { return other.print == m.print; });
        if (known) {
            ++already;
            continue;
        }
        m_migration.append(m);
        ++added;
    }

    if (batch.id != m_migrationId || m_migrationSize == 0) {
        m_migrationId = batch.id;
        m_migrationRead.clear();
    }
    m_migrationSize = qMax(batch.size, m_migrationSize);
    if (!m_migrationRead.contains(batch.index))
        m_migrationRead.append(batch.index);
    const int index = batch.index + 1, size = batch.size;
    batch.wipe();
    refreshMigration();
    return {
        {QStringLiteral("ok"), true},
        {QStringLiteral("added"), added},
        {QStringLiteral("already"), already},
        {QStringLiteral("index"), index},
        {QStringLiteral("size"), size},
    };
}

void Vault::selectMigrationAccount(int index, bool selected)
{
    if (index < 0 || index >= m_migration.size())
        return;
    m_migration[index].choice = selected ? 1 : 0;
    refreshMigration();
}

void Vault::clearMigration()
{
    const bool had = !m_migration.isEmpty() || m_migrationSize > 0;
    m_migration.clear();
    m_migrationId = -1;
    m_migrationSize = 0;
    m_migrationRead.clear();
    m_migrationView.clear();
    m_migrationSelectedCount = 0;
    if (had)
        emit migrationChanged();
}

QVariantMap Vault::applyMigration()
{
    auto fail = [](const QString &message) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), message}};
    };
    if (!m_unlocked)
        return fail(QStringLiteral("Le coffre est verrouillé."));

    const QVector<Entry> before = m_model.entries();
    const QHash<QByteArray, QString> prints = entryKeyPrints();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QSet<QString> changedIds;
    int attached = 0, replaced = 0, created = 0;
    for (const MigrationAccount &a : std::as_const(m_migration)) {
        const MigrationMatch match = matchMigration(a, prints);
        if (!migrationSelected(a, match))
            continue;
        QString uri = unsealText(m_sessionKey, a.sealedUri);
        if (uri.isEmpty())
            continue;
        if (match.status == QLatin1String("new")) {
            PlainEntry p;
            p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            p.service = !a.issuer.isEmpty() ? a.issuer : a.account;
            p.identifier = !a.account.isEmpty() ? a.account : a.issuer;
            if (p.service.isEmpty())
                p.service = QStringLiteral("Google Authenticator");
            if (p.identifier.isEmpty())
                p.identifier = QStringLiteral("compte");
            p.identifierType = guessIdentifierType(p.identifier);
            p.totp = uri;
            p.created = now;
            p.modified = now;
            m_model.add(seal(p));
            ++created;
        } else {
            // attach or replace; one key per entry, even if two accounts point to it.
            const int row = m_model.indexOf(match.entryId);
            if (row >= 0 && !changedIds.contains(match.entryId)) {
                changedIds.insert(match.entryId);
                PlainEntry p = toPlain(m_model.entries().at(row));
                Crypto::wipe(p.totp);
                p.totp = uri;
                p.modified = now;
                m_model.replace(row, seal(p));
                ++(match.status == QLatin1String("replace") ? replaced : attached);
            }
        }
        Crypto::wipe(uri);
    }

    if (attached + replaced + created > 0) {
        QString error;
        if (!save(&error)) {
            m_model.reset(before);
            emit saveFailed(error);
            return fail(error);
        }
    }
    clearMigration();
    return {
        {QStringLiteral("ok"), true},
        {QStringLiteral("attached"), attached},
        {QStringLiteral("replaced"), replaced},
        {QStringLiteral("created"), created},
    };
}

QVariantMap Vault::keyFromMigration(const QString &text) const
{
    GoogleMigration::Batch batch;
    QString error;
    if (!GoogleMigration::parse(text, &batch, &error))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    QVariantMap result;
    int usable = 0;
    QString problem;
    for (const GoogleMigration::Account &a : std::as_const(batch.accounts)) {
        if (!a.usable()) {
            problem = a.problem;
            continue;
        }
        if (++usable == 1)
            result = {{QStringLiteral("ok"), true}, {QStringLiteral("text"), Totp::toUri(a.params)}};
    }
    const int total = int(batch.accounts.size());
    batch.wipe();
    if (usable == 1 && total == 1)
        return result;
    if (usable == 0 && total == 1)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), problem}};
    return {{QStringLiteral("ok"), false},
            {QStringLiteral("error"), QStringLiteral("Cet export de Google Authenticator contient %1 comptes : "
                                                     "importez-les depuis les paramètres, « Importer depuis "
                                                     "Google Authenticator ».").arg(total)}};
}

// --- Local network sync ----------------------------------------------------------------------------

bool Vault::setSyncGroup(const Crypto::SecureBuffer &key, QString *error)
{
    if (!m_unlocked || key.size() != std::size_t(Crypto::KeySize)) {
        *error = QStringLiteral("Le coffre est verrouillé.");
        return false;
    }
    const bool sameGroup = m_syncKey.size() == key.size()
                           && std::memcmp(m_syncKey.data(), key.data(), key.size()) == 0;
    SecureBuffer previousKey = m_syncKey.clone();
    const QVector<SyncPeer> previousPeers = m_syncPeers;
    m_syncKey = key.clone();
    if (!sameGroup)
        m_syncPeers.clear();
    if (!save(error, false)) {
        m_syncKey = std::move(previousKey);
        m_syncPeers = previousPeers;
        return false;
    }
    emit syncConfigChanged();
    return true;
}

bool Vault::leaveSyncGroup(QString *error)
{
    if (!m_unlocked) {
        *error = QStringLiteral("Le coffre est verrouillé.");
        return false;
    }
    SecureBuffer previousKey = std::move(m_syncKey);
    const QVector<SyncPeer> previousPeers = m_syncPeers;
    m_syncKey.clear();
    m_syncPeers.clear();
    if (!save(error, false)) {
        m_syncKey = std::move(previousKey);
        m_syncPeers = previousPeers;
        return false;
    }
    emit syncConfigChanged();
    return true;
}

bool Vault::setSyncAuto(bool on, QString *error)
{
    if (m_syncAuto == on)
        return true;
    m_syncAuto = on;
    if (!save(error, false)) {
        m_syncAuto = !on;
        return false;
    }
    emit syncConfigChanged();
    return true;
}

bool Vault::rememberSyncPeer(const SyncPeer &peer, QString *error)
{
    if (!m_unlocked || m_syncKey.isEmpty() || peer.device.isEmpty()) {
        *error = QStringLiteral("Le coffre est verrouillé.");
        return false;
    }
    const QVector<SyncPeer> previous = m_syncPeers;
    auto it = std::find_if(m_syncPeers.begin(), m_syncPeers.end(),
                           [&peer](const SyncPeer &p) { return p.device == peer.device; });
    if (it == m_syncPeers.end()) {
        m_syncPeers.append(peer);
    } else {
        SyncPeer merged = peer;
        if (merged.name.isEmpty())
            merged.name = it->name;
        if (!merged.lastSync.isValid())
            merged.lastSync = it->lastSync;
        if (merged.address.isEmpty()) {
            merged.address = it->address;
            merged.port = it->port;
        }
        *it = merged;
    }
    if (!save(error, false)) {
        m_syncPeers = previous;
        return false;
    }
    emit syncConfigChanged();
    return true;
}

bool Vault::forgetSyncPeer(const QString &device, QString *error)
{
    const QVector<SyncPeer> previous = m_syncPeers;
    m_syncPeers.erase(std::remove_if(m_syncPeers.begin(), m_syncPeers.end(),
                                     [&device](const SyncPeer &p) { return p.device == device; }),
                      m_syncPeers.end());
    if (m_syncPeers.size() == previous.size())
        return true;
    if (!save(error, false)) {
        m_syncPeers = previous;
        return false;
    }
    emit syncConfigChanged();
    return true;
}

QVector<SyncMerge::Record> Vault::syncRecords(const Crypto::SecureBuffer &digestKey) const
{
    QVector<SyncMerge::Record> records;
    records.reserve(m_model.rowCount() + m_tombstones.size());
    for (const Entry &e : m_model.entries()) {
        PlainEntry p = toPlain(e);
        records.append({e.id, msOf(p.modified), false, entryDigest(p, digestKey)});
        p.wipe();
    }
    for (auto it = m_tombstones.cbegin(); it != m_tombstones.cend(); ++it)
        records.append({it.key(), msOf(it.value()), true, tombstoneDigest(it.key(), digestKey)});
    return records;
}

QByteArray Vault::syncExport(const QStringList &ids) const
{
    QJsonArray entries, tombstones;
    for (const QString &id : ids) {
        if (const Entry *e = m_model.find(id)) {
            PlainEntry p = toPlain(*e);
            entries.append(p.toJson());
            p.wipe();
        } else if (m_tombstones.contains(id)) {
            tombstones.append(QJsonObject{{QStringLiteral("id"), id},
                                          {QStringLiteral("deleted"), m_tombstones.value(id).toUTC().toString(Qt::ISODateWithMs)}});
        }
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("entries"), entries}, {QStringLiteral("tombstones"), tombstones}})
        .toJson(QJsonDocument::Compact);
}

int Vault::syncApply(const QByteArray &json, const Crypto::SecureBuffer &digestKey, QString *error)
{
    if (!m_unlocked) {
        *error = QStringLiteral("Le coffre est verrouillé.");
        return -1;
    }
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    // The local record of an id, to compare with what the peer sent.
    auto localRecord = [&](const QString &id, SyncMerge::Record *record) {
        if (const Entry *e = m_model.find(id)) {
            PlainEntry p = toPlain(*e);
            *record = {id, msOf(p.modified), false, entryDigest(p, digestKey)};
            p.wipe();
            return true;
        }
        if (m_tombstones.contains(id)) {
            *record = {id, msOf(m_tombstones.value(id)), true, tombstoneDigest(id, digestKey)};
            return true;
        }
        return false;
    };

    const QVector<Entry> before = m_model.entries();
    const QHash<QString, QDateTime> tombstonesBefore = m_tombstones;
    int changed = 0;
    for (const QJsonValue &value : root.value(QStringLiteral("entries")).toArray()) {
        PlainEntry p = PlainEntry::fromJson(value.toObject());
        if (p.id != value.toObject().value(QStringLiteral("id")).toString()) {
            p.wipe();     // an id this version cannot read: never invent one for a synced entry
            continue;
        }
        const SyncMerge::Record remote{p.id, msOf(p.modified), false, entryDigest(p, digestKey)};
        SyncMerge::Record local;
        if (localRecord(p.id, &local) && SyncMerge::compare(remote, local) <= 0) {
            p.wipe();
            continue;
        }
        m_tombstones.remove(p.id);
        const int row = m_model.indexOf(p.id);
        Entry sealed = seal(p);
        if (row >= 0)
            m_model.replace(row, sealed);
        else
            m_model.add(sealed);
        ++changed;
    }
    for (const QJsonValue &value : root.value(QStringLiteral("tombstones")).toArray()) {
        const QJsonObject o = value.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        const QDateTime deleted = QDateTime::fromString(o.value(QStringLiteral("deleted")).toString(), Qt::ISODateWithMs);
        if (id.isEmpty() || !deleted.isValid())
            continue;
        const SyncMerge::Record remote{id, msOf(deleted), true, tombstoneDigest(id, digestKey)};
        SyncMerge::Record local;
        const bool known = localRecord(id, &local);
        if (known && SyncMerge::compare(remote, local) <= 0)
            continue;
        const int row = m_model.indexOf(id);
        if (row >= 0) {
            m_model.remove(row);
            ++changed;
        }
        m_tombstones.insert(id, deleted.toUTC());
    }
    if (m_tombstones == tombstonesBefore && changed == 0)
        return 0;
    if (!save(error)) {
        m_model.reset(before);
        m_tombstones = tombstonesBefore;
        emit saveFailed(*error);
        return -1;
    }
    return changed;
}
