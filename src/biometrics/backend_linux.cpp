#include "backend_linux.h"

#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>

#include <linux/keyctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace Biometrics {

// --- Kernel keyring --------------------------------------------------------------------------------

namespace KernelKeyring {

namespace {

// Permission bits (keyutils.h is not needed for these system calls).
constexpr unsigned long PossessorAll = 0x3f000000;
constexpr unsigned long UserView = 0x00010000;
constexpr unsigned long UserRead = 0x00020000;
constexpr unsigned long UserSearch = 0x00080000;

long findKey(const QString &description)
{
    const QByteArray d = description.toUtf8();
    return syscall(SYS_keyctl, KEYCTL_SEARCH, KEY_SPEC_USER_KEYRING, "user", d.constData(), 0);
}

} // namespace

bool usable()
{
    return syscall(SYS_keyctl, KEYCTL_GET_KEYRING_ID, KEY_SPEC_USER_KEYRING, 1) >= 0;
}

bool store(const QString &description, const Crypto::SecureBuffer &data)
{
    const QByteArray d = description.toUtf8();
    // Replaces the payload of an existing key with the same description.
    const long id = syscall(SYS_add_key, "user", d.constData(), data.data(), data.size(), KEY_SPEC_USER_KEYRING);
    if (id < 0)
        return false;
    // Readable by the processes of the user (the next start of Passkeep), not only by processes
    // that "possess" the keyring.
    syscall(SYS_keyctl, KEYCTL_SETPERM, id, PossessorAll | UserView | UserRead | UserSearch);
    return true;
}

Crypto::SecureBuffer read(const QString &description)
{
    const long id = findKey(description);
    if (id < 0)
        return {};
    Crypto::SecureBuffer buffer(64);
    const long size = syscall(SYS_keyctl, KEYCTL_READ, id, buffer.data(), buffer.size());
    if (size != Crypto::KeySize)
        return {};
    return Crypto::SecureBuffer(buffer.data(), std::size_t(size));
}

bool contains(const QString &description)
{
    return findKey(description) >= 0;
}

void remove(const QString &description)
{
    const long id = findKey(description);
    if (id >= 0)
        syscall(SYS_keyctl, KEYCTL_INVALIDATE, id);
}

} // namespace KernelKeyring

// --- fprintd -----------------------------------------------------------------------------------------

namespace {

const QString Service = QStringLiteral("net.reactivated.Fprint");
const QString ManagerPath = QStringLiteral("/net/reactivated/Fprint/Manager");
const QString ManagerInterface = QStringLiteral("net.reactivated.Fprint.Manager");
const QString DeviceInterface = QStringLiteral("net.reactivated.Fprint.Device");
constexpr int MaxAttempts = 3;
constexpr int VerifyTimeoutMs = 60000;

bool isError(const QDBusMessage &reply, const char *name)
{
    return reply.type() == QDBusMessage::ErrorMessage && reply.errorName() == QLatin1String(name);
}

// Asynchronous call of fprintd; onReply runs on the GUI thread with the reply or the error.
template<typename OnReply>
void callFprintd(QDBusConnection bus, const QString &path, const QString &interface, const QString &method,
                 const QVariantList &arguments, QObject *context, OnReply onReply)
{
    QDBusMessage message = QDBusMessage::createMethodCall(Service, path, interface, method);
    message.setArguments(arguments);
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), context);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, context, [watcher, onReply] {
        const QDBusMessage reply = watcher->reply();
        watcher->deleteLater();
        onReply(reply);
    });
}

// Errors of the D-Bus daemon when fprintd is neither running nor installed.
bool serviceMissing(const QDBusMessage &reply)
{
    const QString name = reply.errorName();
    return name == QLatin1String("org.freedesktop.DBus.Error.ServiceUnknown")
           || name == QLatin1String("org.freedesktop.DBus.Error.NameHasNoOwner")
           || name.startsWith(QLatin1String("org.freedesktop.DBus.Error.Spawn"));
}

} // namespace

LinuxBackend::LinuxBackend(QObject *parent)
    : Backend(parent)
    , m_bus(QDBusConnection::systemBus())
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(VerifyTimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        finishVerify(Result::Failed, QStringLiteral("délai dépassé"), true);
    });
    refresh();
}

LinuxBackend::~LinuxBackend()
{
    if (m_verifying) {
        m_verified = nullptr;
        finishVerify(Result::Cancelled, QString(), true);
    }
}

QString LinuxBackend::methodName() const
{
    return QStringLiteral("l'empreinte digitale");
}

QString LinuxBackend::keyDescription(const QString &keyName)
{
    return QStringLiteral("passkeep:") + keyName;
}

bool LinuxBackend::hasSessionKey(const QString &keyName) const
{
    return KernelKeyring::contains(keyDescription(keyName));
}

void LinuxBackend::setAvailability(Availability availability, const QString &reason)
{
    if (availability == m_availability && reason == m_reason)
        return;
    m_availability = availability;
    m_reason = reason;
    emit availabilityChanged();
}

void LinuxBackend::refresh()
{
    if (m_verifying)
        return;
    if (!KernelKeyring::usable()) {
        setAvailability(Availability::NotReady, QStringLiteral("Le trousseau du noyau Linux n'est pas accessible."));
        return;
    }
    if (!m_bus.isConnected()) {
        setAvailability(Availability::NotReady, QStringLiteral("Le bus système D-Bus n'est pas accessible."));
        return;
    }
    callFprintd(m_bus, ManagerPath, ManagerInterface, QStringLiteral("GetDefaultDevice"), {}, this,
                [this](const QDBusMessage &reply) {
        if (reply.type() == QDBusMessage::ErrorMessage) {
            if (isError(reply, "net.reactivated.Fprint.Error.NoSuchDevice"))
                setAvailability(Availability::NoHardware, QStringLiteral("Aucun lecteur d'empreintes n'a été trouvé."));
            else if (serviceMissing(reply))
                setAvailability(Availability::NotReady,
                                QStringLiteral("Le service d'empreintes fprintd n'est pas installé (paquet fprintd)."));
            else
                setAvailability(Availability::NotReady, QStringLiteral("fprintd : %1").arg(reply.errorMessage()));
            return;
        }
        m_device = reply.arguments().value(0).value<QDBusObjectPath>().path();
        if (m_device.isEmpty()) {
            setAvailability(Availability::NoHardware, QStringLiteral("Aucun lecteur d'empreintes n'a été trouvé."));
            return;
        }
        // "press" (touch sensor) or "swipe", for the instruction.
        callFprintd(m_bus, m_device, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"),
                    {DeviceInterface, QStringLiteral("scan-type")}, this, [this](const QDBusMessage &r) {
            if (r.type() == QDBusMessage::ReplyMessage)
                m_scanType = r.arguments().value(0).value<QDBusVariant>().variant().toString();
        });
        // An empty user name means the user who calls.
        callFprintd(m_bus, m_device, DeviceInterface, QStringLiteral("ListEnrolledFingers"), {QString()}, this,
                    [this](const QDBusMessage &r) {
            const QString enroll = QStringLiteral("Aucune empreinte n'est enregistrée : ajoutez-en une dans les paramètres "
                                                  "du système (Utilisateurs > Connexion par empreinte digitale) ou avec "
                                                  "la commande fprintd-enroll.");
            if (r.type() == QDBusMessage::ErrorMessage) {
                if (isError(r, "net.reactivated.Fprint.Error.NoEnrolledPrints"))
                    setAvailability(Availability::NoneEnrolled, enroll);
                else if (isError(r, "net.reactivated.Fprint.Error.PermissionDenied"))
                    setAvailability(Availability::NotReady, QStringLiteral("fprintd refuse l'accès au lecteur (polkit)."));
                else
                    setAvailability(Availability::NotReady, QStringLiteral("fprintd : %1").arg(r.errorMessage()));
                return;
            }
            if (r.arguments().value(0).toStringList().isEmpty())
                setAvailability(Availability::NoneEnrolled, enroll);
            else
                setAvailability(Availability::Available, QString());
        });
    });
}

QString LinuxBackend::scanVerb() const
{
    return m_scanType == QLatin1String("swipe") ? QStringLiteral("Passez") : QStringLiteral("Posez");
}

// --- Verification -----------------------------------------------------------------------------------

void LinuxBackend::verify(Verified done)
{
    if (m_verifying) {
        done(Result::Failed, QStringLiteral("une vérification est déjà en cours"));
        return;
    }
    if (m_availability != Availability::Available || m_device.isEmpty()) {
        done(Result::Unavailable, m_reason);
        return;
    }
    m_verifying = true;
    m_claimed = false;
    m_started = false;
    m_attempts = 0;
    m_verified = std::move(done);
    m_timeout.start();
    emit promptChanged(true, QStringLiteral("Connexion au lecteur d'empreintes…"));

    callFprintd(m_bus, m_device, DeviceInterface, QStringLiteral("Claim"), {QString()}, this,
                [this](const QDBusMessage &reply) {
        if (!m_verifying)
            return;
        if (reply.type() == QDBusMessage::ErrorMessage) {
            if (isError(reply, "net.reactivated.Fprint.Error.AlreadyInUse"))
                finishVerify(Result::Failed, QStringLiteral("le lecteur d'empreintes est utilisé par une autre application"), false);
            else if (isError(reply, "net.reactivated.Fprint.Error.PermissionDenied"))
                finishVerify(Result::Failed, QStringLiteral("fprintd refuse l'accès au lecteur (polkit)"), false);
            else
                finishVerify(Result::Failed, reply.errorMessage(), false);
            return;
        }
        m_claimed = true;
        m_bus.connect(Service, m_device, DeviceInterface, QStringLiteral("VerifyStatus"), this,
                      SLOT(onVerifyStatus(QString,bool)));
        startVerify();
    });
}

void LinuxBackend::startVerify()
{
    // "any": any enrolled finger of the user.
    callFprintd(m_bus, m_device, DeviceInterface, QStringLiteral("VerifyStart"), {QStringLiteral("any")}, this,
                [this](const QDBusMessage &reply) {
        if (!m_verifying)
            return;
        if (reply.type() == QDBusMessage::ErrorMessage) {
            if (isError(reply, "net.reactivated.Fprint.Error.NoEnrolledPrints"))
                finishVerify(Result::Unavailable, QStringLiteral("aucune empreinte n'est enregistrée"), false);
            else
                finishVerify(Result::Failed, reply.errorMessage(), false);
            return;
        }
        m_started = true;
        const QString instruction = QStringLiteral("%1 votre doigt sur le lecteur d'empreintes.").arg(scanVerb());
        emit promptChanged(true, m_attempts == 0
                                     ? instruction
                                     : QStringLiteral("Empreinte non reconnue (essai %1 sur %2). %3")
                                           .arg(m_attempts + 1).arg(MaxAttempts).arg(instruction));
    });
}

void LinuxBackend::onVerifyStatus(const QString &result, bool done)
{
    if (!m_verifying)
        return;
    if (result == QLatin1String("verify-match")) {
        finishVerify(Result::Ok, QString(), true);
    } else if (result == QLatin1String("verify-no-match")) {
        if (++m_attempts >= MaxAttempts) {
            finishVerify(Result::Failed, QStringLiteral("empreinte non reconnue"), true);
            return;
        }
        // The verification has ended: stop it, then start a new one.
        m_started = false;
        callFprintd(m_bus, m_device, DeviceInterface, QStringLiteral("VerifyStop"), {}, this,
                    [this](const QDBusMessage &) {
            if (m_verifying)
                startVerify();
        });
    } else if (result == QLatin1String("verify-retry-scan")) {
        emit promptChanged(true, QStringLiteral("Lecture incomplète : %1 de nouveau votre doigt.").arg(scanVerb().toLower()));
    } else if (result == QLatin1String("verify-swipe-too-short")) {
        emit promptChanged(true, QStringLiteral("Passage trop rapide : recommencez plus lentement."));
    } else if (result == QLatin1String("verify-finger-not-centered")) {
        emit promptChanged(true, QStringLiteral("Doigt mal centré : recommencez."));
    } else if (result == QLatin1String("verify-remove-and-retry")) {
        emit promptChanged(true, QStringLiteral("Retirez votre doigt, puis recommencez."));
    } else if (result == QLatin1String("verify-disconnected")) {
        finishVerify(Result::Failed, QStringLiteral("le lecteur d'empreintes a été déconnecté"), false);
    } else if (done) {
        finishVerify(Result::Failed, QStringLiteral("erreur du lecteur d'empreintes (%1)").arg(result), true);
    }
}

void LinuxBackend::finishVerify(Result::Status status, const QString &message, bool stopVerify)
{
    if (!m_verifying)
        return;
    m_verifying = false;
    m_timeout.stop();
    m_bus.disconnect(Service, m_device, DeviceInterface, QStringLiteral("VerifyStatus"), this,
                     SLOT(onVerifyStatus(QString,bool)));
    // Messages on one connection arrive in order: VerifyStop, then Release.
    auto ignore = [](const QDBusMessage &) {};
    if (stopVerify && m_started)
        callFprintd(m_bus, m_device, DeviceInterface, QStringLiteral("VerifyStop"), {}, this, ignore);
    if (m_claimed)
        callFprintd(m_bus, m_device, DeviceInterface, QStringLiteral("Release"), {}, this, ignore);
    m_started = false;
    m_claimed = false;
    emit promptChanged(false, QString());
    Verified done = std::move(m_verified);
    m_verified = nullptr;
    if (done)
        done(status, message);
}

void LinuxBackend::cancel()
{
    finishVerify(Result::Cancelled, QString(), true);
}

// --- Protection -------------------------------------------------------------------------------------

void LinuxBackend::protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Prompt &prompt,
                           Callback callback)
{
    auto plain = std::make_shared<Crypto::SecureBuffer>(secret.clone());
    const QString description = keyDescription(keyName);
    auto store = [plain, description, callback](Result::Status status, const QString &message) {
        auto r = std::make_shared<Result>();
        r->status = status;
        r->message = message;
        if (status == Result::Ok) {
            // New session key: blobs of earlier sessions no longer open.
            const Crypto::SecureBuffer sessionKey = Crypto::randomKey();
            if (KernelKeyring::store(description, sessionKey)) {
                r->blob = Crypto::seal(sessionKey, plain->data(), plain->size());
            } else {
                r->status = Result::Failed;
                r->message = QStringLiteral("la clé n'a pas pu être enregistrée dans le trousseau du noyau");
            }
        }
        callback(r);
    };
    if (prompt.verify) {
        verify(store);
    } else {
        // Vault opened with the master password: no fingerprint needed to store a session key.
        QTimer::singleShot(0, this, [store] { store(Result::Ok, QString()); });
    }
}

void LinuxBackend::unprotect(const QString &keyName, const QByteArray &blob, const Prompt &, Callback callback)
{
    auto sessionKey = std::make_shared<Crypto::SecureBuffer>(KernelKeyring::read(keyDescription(keyName)));
    if (sessionKey->isEmpty()) {
        // New session (restart, logout): not an error of the stored data.
        QTimer::singleShot(0, this, [callback] {
            auto r = std::make_shared<Result>();
            r->status = Result::Unavailable;
            r->message = QStringLiteral("la session a changé depuis la dernière utilisation");
            callback(r);
        });
        return;
    }
    verify([sessionKey, blob, callback](Result::Status status, const QString &message) {
        auto r = std::make_shared<Result>();
        r->status = status;
        r->message = message;
        if (status == Result::Ok && !Crypto::open(*sessionKey, blob, {}, &r->secret))
            r->status = Result::Invalidated;
        callback(r);
    });
}

void LinuxBackend::forget(const QString &keyName)
{
    if (m_verifying)
        cancel();
    KernelKeyring::remove(keyDescription(keyName));
}

} // namespace Biometrics
