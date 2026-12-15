// Choice of the unlock method, and biometric unlock (Android and Linux: fingerprint; Windows:
// Windows Hello).
//
// Enabling biometrics protects the vault data key with the system (see biometrics/backend.h) and
// stores the protected blob in biometric.json next to the vault. Unlocking asks the system for
// the data key and opens the vault with it. The master password always remains valid: it is
// needed when biometrics fail or change, and it is the only way in on another device.
//
// The blob becomes useless, and is removed, when the master password changes (new data key: a
// new biometric check renews it at once), when the fingerprints of the phone change (Android
// invalidates the key), or when the vault is deleted. On Linux the key that opens the blob lasts
// for the session only: after a restart, the master password opens the vault once and a new key
// is stored at once, without a fingerprint check (the user has just proved who they are).
#pragma once

#include "biometrics/backend.h"

#include <QObject>
#include <QString>

#include <memory>

class AppSettings;
class AutoLock;
class Vault;

class QuickUnlock : public QObject
{
    Q_OBJECT
    // This platform has a biometric back end (Android, Windows).
    Q_PROPERTY(bool supported READ supported CONSTANT)
    // Biometrics can be used now (sensor present, fingerprint or Windows Hello set up).
    Q_PROPERTY(bool available READ available NOTIFY stateChanged)
    // Why not, for the settings page.
    Q_PROPERTY(QString unavailableReason READ unavailableReason NOTIFY stateChanged)
    // Biometrics are the chosen unlock method (protected key stored).
    Q_PROPERTY(bool enabled READ enabled NOTIFY stateChanged)
    // The vault can be unlocked with biometrics now. Linux: false after a restart of the computer
    // until the master password has opened the vault once.
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged)
    // Linux: the key only lasts for the session.
    Q_PROPERTY(bool sessionBound READ sessionBound CONSTANT)
    // Prompt drawn by the application (Linux): shown while active.
    Q_PROPERTY(bool promptActive READ promptActive NOTIFY promptChanged)
    Q_PROPERTY(QString promptMessage READ promptMessage NOTIFY promptChanged)
    // Texts of the settings page for this platform.
    Q_PROPERTY(QString choiceLabel READ choiceLabel CONSTANT)
    Q_PROPERTY(QString explanation READ explanation CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // "l'empreinte digitale", "Windows Hello"
    Q_PROPERTY(QString methodName READ methodName CONSTANT)

public:
    QuickUnlock(Vault *vault, AppSettings *settings, AutoLock *autoLock, const QString &dataDir,
                std::unique_ptr<Biometrics::Backend> backend, QObject *parent = nullptr);
    ~QuickUnlock() override;

    bool supported() const { return bool(m_backend); }
    bool available() const;
    QString unavailableReason() const;
    bool enabled() const;
    bool ready() const;
    bool sessionBound() const;
    bool promptActive() const { return m_promptActive; }
    QString promptMessage() const { return m_promptMessage; }
    QString choiceLabel() const;
    QString explanation() const;
    bool busy() const { return m_busy; }
    QString methodName() const;
    QString blobPath() const { return m_blobPath; }

    // Unlock method "biometrics": the vault must be unlocked; a biometric check confirms.
    // -> enableFinished
    Q_INVOKABLE void enable();
    // Unlock method "master password": forgets the protected key.
    Q_INVOKABLE void disable();
    // Opens the locked vault after a biometric check. Success: Vault::unlockFinished; otherwise
    // unlockFailed (empty message when the user cancelled).
    Q_INVOKABLE void unlock();
    // Asks the system again whether biometrics can be used (when the application comes back).
    Q_INVOKABLE void refresh();
    // Closes the prompt drawn by the application (Linux).
    Q_INVOKABLE void cancelPrompt();

signals:
    void stateChanged();
    void busyChanged();
    void promptChanged();
    void enableFinished(bool ok, const QString &message);
    void unlockFailed(const QString &message);
    // Something changed on its own (renewal after a master password change, key invalidated).
    void notice(const QString &message);

private:
    enum class Mode { Enable, Renewal, Rearm };

    void setBusy(bool busy);
    void start(Mode mode);
    void reset();                     // removes the blob and the key, back to the master password
    bool readBlob(QByteArray *blob) const;
    bool writeBlob(const QByteArray &blob, QString *error) const;
    Biometrics::Prompt prompt(bool unlocking) const;
    QString failureMessage(const Biometrics::Result &result) const;

    Vault *m_vault;
    AppSettings *m_settings;
    AutoLock *m_autoLock;
    std::unique_ptr<Biometrics::Backend> m_backend;
    QString m_blobPath;
    QString m_keyName;
    bool m_busy = false;
    bool m_promptActive = false;
    QString m_promptMessage;
};
