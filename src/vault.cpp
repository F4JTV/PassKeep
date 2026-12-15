#include "vault.h"

#include "csvio.h"
#include "fileio.h"
#include "passwordtools.h"
#include "secureclipboard.h"

#include <QDate>
#include <QFile>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <QtConcurrent>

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
        if (!password.isEmpty())
            e.passwordPrint = Crypto::fingerprint(printKey, rawView(password));
    }
    if (!p.notes.isEmpty()) {
        const SecureBuffer notes = Crypto::utf8(p.notes);
        e.sealedNotes = Crypto::seal(sessionKey, notes.data(), notes.size());
    }
    e.strength = PasswordTools::evaluate(p.password).score;
    e.updateSearchKey();
    p.wipe();
    return e;
}

// JSON payload -> entries sealed with the session key.
bool decodeEntries(const SecureBuffer &json, const SecureBuffer &sessionKey, const SecureBuffer &printKey,
                   QVector<Entry> *entries, QDateTime *created)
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
    return true;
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
            if (!decodeEntries(json, r->sessionKey, r->printKey, &r->entries, &r->created))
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
            if (!decodeEntries(json, r->sessionKey, r->printKey, &r->entries, &r->created))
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
    ++m_generation;
    m_pending.clear();
    m_pendingDuplicates = 0;
    emit pendingImportChanged();
    if (!m_unlocked && m_dataKey.isEmpty())
        return;
    m_dataKey.clear();
    m_sessionKey.clear();
    m_printKey.clear();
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
    p.created = e.created;
    p.modified = e.modified;
    return p;
}

Entry Vault::seal(PlainEntry &plain) const
{
    return sealEntry(plain, m_sessionKey, m_printKey);
}

QByteArray Vault::serialize(const QVector<Entry> &entries) const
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
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool Vault::save(QString *error)
{
    if (m_dataKey.isEmpty()) {
        *error = QStringLiteral("Le coffre est verrouillé.");
        return false;
    }
    QByteArray json = serialize(m_model.entries());
    const QByteArray file = VaultFile::encode(m_header, m_dataKey, json);
    Crypto::wipe(json);
    return FileIO::writeLocalAtomic(m_path, file, error);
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

    QString problem;
    if (p.service.isEmpty())
        problem = QStringLiteral("Indiquez le nom du service ou du site.");
    else if (p.identifier.isEmpty())
        problem = p.identifierType == IdentifierType::Email ? QStringLiteral("Indiquez l'adresse mail.")
                                                             : QStringLiteral("Indiquez le pseudo.");
    else if (p.identifierType == IdentifierType::Email && !looksLikeEmail(p.identifier))
        problem = QStringLiteral("L'adresse mail n'est pas valide.");
    else if (p.password.isEmpty())
        problem = QStringLiteral("Indiquez le mot de passe.");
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
    m_model.remove(row);
    QString error;
    if (!save(&error)) {
        m_model.reset(before);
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
    QByteArray plainJson = serialize(m_model.entries());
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
    emit importReady(true, message);
}

QVariantMap Vault::applyImport(int mode)
{
    int added = 0, replaced = 0, skipped = 0;
    if (m_unlocked && !m_pending.isEmpty()) {
        const QVector<Entry> before = m_model.entries();
        QVector<Entry> entries = before;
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
            ids.insert(e.id);
            byKey.insert(key, int(entries.size()));
            entries.append(e);
            ++added;
        }
        m_model.reset(entries);
        QString error;
        if (!save(&error)) {
            m_model.reset(before);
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
