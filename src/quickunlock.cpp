#include "quickunlock.h"

#include "appsettings.h"
#include "autolock.h"
#include "fileio.h"
#include "vault.h"

#include "monocypher.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

constexpr int BlobFormat = 1;

QString platformName()
{
#if defined(Q_OS_ANDROID)
    return QStringLiteral("android");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#else
    return QStringLiteral("other");
#endif
}

} // namespace

QuickUnlock::QuickUnlock(Vault *vault, AppSettings *settings, AutoLock *autoLock, const QString &dataDir,
                         std::unique_ptr<Biometrics::Backend> backend, QObject *parent)
    : QObject(parent)
    , m_vault(vault)
    , m_settings(settings)
    , m_autoLock(autoLock)
    , m_backend(std::move(backend))
    , m_blobPath(QDir(dataDir).filePath(QStringLiteral("biometric.json")))
{
    // One system key per data folder (a portable copy has its own).
    const QByteArray folder = QDir(dataDir).absolutePath().toUtf8();
    uint8_t hash[8];
    crypto_blake2b(hash, sizeof(hash), reinterpret_cast<const uint8_t *>(folder.constData()), std::size_t(folder.size()));
    m_keyName = QStringLiteral("passkeep-") + QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(hash), 8).toHex());

    if (m_backend) {
        connect(m_backend.get(), &Biometrics::Backend::availabilityChanged, this, &QuickUnlock::stateChanged);
        connect(m_backend.get(), &Biometrics::Backend::promptChanged, this, [this](bool active, const QString &message) {
            m_promptActive = active;
            m_promptMessage = message;
            emit promptChanged();
        });
        // A fingerprint or Windows Hello may have been set up in the meantime.
        connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive && !m_busy)
                m_backend->refresh();
        });
    }
    connect(m_settings, &AppSettings::changed, this, &QuickUnlock::stateChanged);
    connect(m_vault, &Vault::dataKeyChanged, this, [this] {
        if (!enabled())
            return;
        // The stored key opened the previous data key only: renew it with a new check.
        QFile::remove(m_blobPath);
        start(Mode::Renewal);
    });
    connect(m_vault, &Vault::unlockedChanged, this, [this] {
        // Linux, first opening of a session with the master password: new session key.
        if (m_vault->isUnlocked() && sessionBound() && enabled() && !ready())
            start(Mode::Rearm);
    });
    connect(m_vault, &Vault::existsChanged, this, [this] {
        if (!m_vault->exists())
            reset();
    });
}

QuickUnlock::~QuickUnlock() = default;

bool QuickUnlock::available() const
{
    return m_backend && m_backend->availability() == Biometrics::Availability::Available;
}

QString QuickUnlock::unavailableReason() const
{
    if (!m_backend)
        return QStringLiteral("Le déverrouillage biométrique n'existe pas sur ce système.");
    if (m_backend->availability() != Biometrics::Availability::Available && !m_backend->unavailableReason().isEmpty())
        return m_backend->unavailableReason();
    switch (m_backend->availability()) {
    case Biometrics::Availability::Available:
        return {};
    case Biometrics::Availability::NoHardware:
        return QStringLiteral("Cet appareil n'a pas de capteur biométrique compatible.");
    case Biometrics::Availability::NoneEnrolled:
#ifdef Q_OS_WIN
        return QStringLiteral("Windows Hello n'est pas configuré : ajoutez un code PIN, votre visage ou une "
                              "empreinte dans Paramètres > Comptes > Options de connexion.");
#else
        return QStringLiteral("Aucune empreinte n'est enregistrée : ajoutez-en une dans les paramètres de "
                              "sécurité du téléphone.");
#endif
    case Biometrics::Availability::NotReady:
        return QStringLiteral("La biométrie n'est pas disponible pour le moment.");
    case Biometrics::Availability::Unsupported:
        return QStringLiteral("La biométrie n'est pas prise en charge par cette version de l'application.");
    }
    return {};
}

bool QuickUnlock::enabled() const
{
    return m_backend && m_settings->unlockMethod() == 1 && QFile::exists(m_blobPath);
}

bool QuickUnlock::ready() const
{
    return enabled() && m_backend->hasSessionKey(m_keyName);
}

bool QuickUnlock::sessionBound() const
{
    return m_backend && m_backend->sessionBound();
}

QString QuickUnlock::choiceLabel() const
{
#if defined(Q_OS_ANDROID)
    return QStringLiteral("Biométrie (empreinte digitale)");
#elif defined(Q_OS_WIN)
    return QStringLiteral("Windows Hello (visage, empreinte ou code PIN)");
#else
    return QStringLiteral("Empreinte digitale (lecteur d'empreintes du PC)");
#endif
}

QString QuickUnlock::explanation() const
{
#if defined(Q_OS_ANDROID)
    return QStringLiteral("Avec la biométrie, la clé du coffre est protégée par le téléphone et ne s'ouvre qu'avec une "
                          "empreinte reconnue. Le mot de passe maître reste toujours accepté : il sert si la biométrie "
                          "échoue, et après l'ajout d'une empreinte sur le téléphone, qui désactive la biométrie par sécurité.");
#elif defined(Q_OS_WIN)
    return QStringLiteral("Avec Windows Hello, la clé du coffre est protégée par Windows (puce TPM si le PC en a une) et "
                          "ne s'ouvre qu'après la vérification de Windows Hello, qui accepte aussi le code PIN de la "
                          "session. Le mot de passe maître reste toujours accepté.");
#else
    return QStringLiteral("L'empreinte est vérifiée par le service fprintd. La clé qui ouvre le coffre est gardée en "
                          "mémoire par le noyau Linux jusqu'à la fin de la session, jamais sur le disque : après chaque "
                          "démarrage de l'ordinateur, le mot de passe maître est demandé une fois, puis l'empreinte "
                          "suffit. Les programmes de votre session peuvent lire cette clé ; le mot de passe maître reste "
                          "toujours accepté.");
#endif
}

QString QuickUnlock::methodName() const
{
    return m_backend ? m_backend->methodName() : QStringLiteral("la biométrie");
}

void QuickUnlock::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

Biometrics::Prompt QuickUnlock::prompt(bool unlocking) const
{
    Biometrics::Prompt p;
    p.title = unlocking ? QStringLiteral("Déverrouiller Passkeep") : QStringLiteral("Activer le déverrouillage biométrique");
    p.subtitle = unlocking ? QStringLiteral("Coffre de mots de passe")
                           : QStringLiteral("Confirmez pour protéger la clé du coffre");
    p.cancel = unlocking ? QStringLiteral("Mot de passe maître") : QStringLiteral("Annuler");
    return p;
}

QString QuickUnlock::failureMessage(const Biometrics::Result &result) const
{
    switch (result.status) {
    case Biometrics::Result::Ok:
    case Biometrics::Result::Cancelled:
        return {};
    case Biometrics::Result::Invalidated:
        if (sessionBound())
            return QStringLiteral("La clé de session ne correspond plus au coffre : déverrouillez avec le mot de passe "
                                  "maître, puis réactivez l'empreinte dans les paramètres.");
#ifdef Q_OS_WIN
        return QStringLiteral("La clé Windows Hello de Passkeep n'existe plus : déverrouillez avec le mot de "
                              "passe maître, puis réactivez Windows Hello dans les paramètres.");
#else
        return QStringLiteral("Les empreintes du téléphone ont changé (ou la clé a été supprimée) : déverrouillez "
                              "avec le mot de passe maître, puis réactivez la biométrie dans les paramètres.");
#endif
    case Biometrics::Result::Unavailable:
        return result.message.isEmpty() ? unavailableReason()
                                        : QStringLiteral("Biométrie indisponible : %1").arg(result.message);
    case Biometrics::Result::Failed:
        break;
    }
    return result.message.isEmpty() ? QStringLiteral("La vérification biométrique a échoué.")
                                    : QStringLiteral("La vérification biométrique a échoué : %1").arg(result.message);
}

// --- Blob file -------------------------------------------------------------------------------------

bool QuickUnlock::readBlob(QByteArray *blob) const
{
    QFile file(m_blobPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
    if (o.value(QStringLiteral("format")).toInt() != BlobFormat
        || o.value(QStringLiteral("platform")).toString() != platformName()
        || o.value(QStringLiteral("key")).toString() != m_keyName)
        return false;
    *blob = QByteArray::fromBase64(o.value(QStringLiteral("blob")).toString().toLatin1());
    return !blob->isEmpty();
}

bool QuickUnlock::writeBlob(const QByteArray &blob, QString *error) const
{
    QJsonObject o;
    o.insert(QStringLiteral("format"), BlobFormat);
    o.insert(QStringLiteral("platform"), platformName());
    o.insert(QStringLiteral("key"), m_keyName);
    o.insert(QStringLiteral("blob"), QString::fromLatin1(blob.toBase64()));
    return FileIO::writeLocalAtomic(m_blobPath, QJsonDocument(o).toJson(QJsonDocument::Indented), error);
}

void QuickUnlock::reset()
{
    const bool wasEnabled = enabled();
    QFile::remove(m_blobPath);
    if (m_backend)
        m_backend->forget(m_keyName);
    m_settings->setUnlockMethod(0);
    if (wasEnabled)
        emit stateChanged();
}

// --- Actions ---------------------------------------------------------------------------------------

void QuickUnlock::refresh()
{
    if (m_backend)
        m_backend->refresh();
}

void QuickUnlock::enable()
{
    start(Mode::Enable);
}

void QuickUnlock::cancelPrompt()
{
    if (m_backend)
        m_backend->cancel();
}

void QuickUnlock::start(Mode mode)
{
    auto fail = [this, mode](const QString &message) {
        if (mode == Mode::Rearm) {
            // The choice stays: the master password is simply needed again next time.
            emit notice(QStringLiteral("L'empreinte n'a pas pu être réactivée pour cette session : %1").arg(message));
            return;
        }
        if (mode == Mode::Renewal)
            reset();
        emit enableFinished(false, message);
        if (mode == Mode::Renewal)
            emit notice(QStringLiteral("Déverrouillage biométrique désactivé : réactivez-le dans les paramètres."));
    };
    if (m_busy)
        return;
    // Without a check (Linux after the master password), the reader need not be there right now.
    if (mode != Mode::Rearm && !available() && !(mode == Mode::Renewal && sessionBound())) {
        fail(unavailableReason());
        return;
    }
    const Crypto::SecureBuffer key = m_vault->dataKeyCopy();
    if (key.isEmpty()) {
        fail(QStringLiteral("Le coffre est verrouillé."));
        return;
    }
    setBusy(true);
    if (m_autoLock)
        m_autoLock->inhibit();
    Biometrics::Prompt p = prompt(false);
    // Linux: the master password has just been typed (new session, new master password).
    p.verify = mode == Mode::Enable;
    m_backend->protect(m_keyName, key, p, [this, mode, fail](std::shared_ptr<Biometrics::Result> r) {
        if (m_autoLock)
            m_autoLock->release();
        setBusy(false);
        if (r->status != Biometrics::Result::Ok) {
            fail(failureMessage(*r));
            return;
        }
        QString error;
        if (!writeBlob(r->blob, &error)) {
            fail(error);
            return;
        }
        m_settings->setUnlockMethod(1);
        emit stateChanged();
        if (mode == Mode::Rearm)
            return;
        emit enableFinished(true, QString());
        if (mode == Mode::Renewal)
            emit notice(QStringLiteral("Déverrouillage biométrique mis à jour pour le nouveau mot de passe maître."));
    });
}

void QuickUnlock::disable()
{
    reset();
    emit stateChanged();
}

void QuickUnlock::unlock()
{
    if (m_busy || m_vault->isUnlocked() || m_vault->isBusy())
        return;
    QByteArray blob;
    if (!enabled() || !readBlob(&blob)) {
        reset();
        emit unlockFailed(QStringLiteral("Le déverrouillage biométrique n'est pas configuré : utilisez le mot de passe maître."));
        return;
    }
    if (!ready()) {
        emit unlockFailed(QStringLiteral("Depuis le démarrage de l'ordinateur, saisissez une fois le mot de passe maître : "
                                         "l'empreinte sera ensuite active pour toute la session."));
        return;
    }
    setBusy(true);
    m_backend->unprotect(m_keyName, blob, prompt(true), [this](std::shared_ptr<Biometrics::Result> r) {
        if (r->status != Biometrics::Result::Ok) {
            setBusy(false);
            if (r->status == Biometrics::Result::Invalidated)
                reset();
            emit unlockFailed(failureMessage(*r));
            return;
        }
        m_vault->unlockWithKey(r->secret, [this](bool ok, bool keyMismatch, const QString &message) {
            setBusy(false);
            if (ok)
                return;
            if (!keyMismatch) {
                emit unlockFailed(message);
                return;
            }
            // The key no longer matches this vault (restored or replaced file): start again.
            reset();
            emit unlockFailed(message + QStringLiteral(" Déverrouillez avec le mot de passe maître, puis "
                                                       "réactivez la biométrie dans les paramètres."));
        });
    });
}
