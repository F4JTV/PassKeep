// Biometric protection of a secret: the Android Keystore with a biometric prompt, Windows Hello,
// or on Linux a fingerprint checked by fprintd with a key kept in the kernel keyring for the
// session. The secret is the vault data key; the protected blob is stored by QuickUnlock.
#pragma once

#include "crypto.h"

#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>

namespace Biometrics {

// Same values as BiometricHelper.java.
enum class Availability { Available = 0, NoHardware = 1, NoneEnrolled = 2, NotReady = 3, Unsupported = 4 };

struct Result
{
    // Same values as BiometricHelper.java.
    enum Status { Ok = 0, Cancelled = 1, Failed = 2, Invalidated = 3, Unavailable = 4 };
    Status status = Failed;
    QString message;              // system message, for the user (may be empty)
    QByteArray blob;              // protect(): what to store
    Crypto::SecureBuffer secret;  // unprotect(): the secret
};
using Callback = std::function<void(std::shared_ptr<Result>)>;

// Texts of the system prompt (Android; Windows Hello uses its own).
struct Prompt
{
    QString title;
    QString subtitle;
    QString cancel;
    // Linux: false when the vault has just been opened with the master password (no fingerprint
    // needed to store a new session key). Android and Windows always check: their key needs it.
    bool verify = true;
};

class Backend : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    virtual Availability availability() const = 0;
    // Asks the system again (enrolment may have changed); emits availabilityChanged.
    virtual void refresh() = 0;
    // "l'empreinte digitale", "Windows Hello"... as shown in sentences of the interface.
    virtual QString methodName() const = 0;
    // Protects secret under the key named keyName (created if needed). One request at a time;
    // callback runs on the GUI thread.
    virtual void protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Prompt &prompt,
                         Callback callback) = 0;
    virtual void unprotect(const QString &keyName, const QByteArray &blob, const Prompt &prompt,
                           Callback callback) = 0;
    // Deletes the key: blobs made with it can no longer be opened.
    virtual void forget(const QString &keyName) = 0;

    // Why availability() is not Available, when the back end knows better than the generic text.
    virtual QString unavailableReason() const { return {}; }
    // Linux: the key lives in the kernel keyring until the end of the session; after a restart
    // of the computer, the master password is needed once to store a new one.
    virtual bool sessionBound() const { return false; }
    virtual bool hasSessionKey(const QString &keyName) const
    {
        Q_UNUSED(keyName)
        return true;
    }
    // Linux: the application shows the prompt itself (promptChanged) and can cancel it.
    virtual void cancel() {}

signals:
    void availabilityChanged();
    // Prompt drawn by the application (Linux): shown while active, with the current instruction.
    void promptChanged(bool active, const QString &message);
};

// Backend of this platform, or nullptr (macOS).
std::unique_ptr<Backend> createPlatformBackend();

} // namespace Biometrics
