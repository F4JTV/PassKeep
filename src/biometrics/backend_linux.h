// Linux back end: fingerprint checked by fprintd (system D-Bus, net.reactivated.Fprint), key kept
// in the kernel keyring of the user for the session.
//
// Linux has no service that releases a key only after a fingerprint match (like the Android
// Keystore or Windows Hello). So a random session key seals the vault data key; it is stored in
// the user keyring of the kernel, never on disk, and disappears at the end of the session or at
// the next restart. After that, the master password opens the vault once and a new session key
// is stored without a fingerprint check. fprintd's answer gates the use of the session key.
#pragma once

#include "backend.h"

#include <QDBusConnection>
#include <QTimer>

#include <functional>

namespace Biometrics {

// Kernel keyring (add_key/keyctl system calls), user keyring "@u".
namespace KernelKeyring {
bool usable();
bool store(const QString &description, const Crypto::SecureBuffer &data);
Crypto::SecureBuffer read(const QString &description);
bool contains(const QString &description);
void remove(const QString &description);
} // namespace KernelKeyring

class LinuxBackend : public Backend
{
    Q_OBJECT

public:
    explicit LinuxBackend(QObject *parent = nullptr);
    ~LinuxBackend() override;

    Availability availability() const override { return m_availability; }
    void refresh() override;
    QString methodName() const override;
    void protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Prompt &prompt,
                 Callback callback) override;
    void unprotect(const QString &keyName, const QByteArray &blob, const Prompt &prompt,
                   Callback callback) override;
    void forget(const QString &keyName) override;
    QString unavailableReason() const override { return m_reason; }
    bool sessionBound() const override { return true; }
    bool hasSessionKey(const QString &keyName) const override;
    void cancel() override;

private slots:
    void onVerifyStatus(const QString &result, bool done);

private:
    using Verified = std::function<void(Result::Status status, const QString &message)>;

    static QString keyDescription(const QString &keyName);
    void setAvailability(Availability availability, const QString &reason);
    void verify(Verified done);
    void startVerify();
    void finishVerify(Result::Status status, const QString &message, bool stopVerify);
    QString scanVerb() const;

    QDBusConnection m_bus;
    Availability m_availability = Availability::NotReady;
    QString m_reason;
    QString m_device;          // object path of the default reader
    QString m_scanType;        // "press" or "swipe"
    bool m_verifying = false;
    bool m_claimed = false;
    bool m_started = false;    // VerifyStart accepted, VerifyStop due
    int m_attempts = 0;
    Verified m_verified;
    QTimer m_timeout;
};

} // namespace Biometrics
