// Preferences (no secrets), in settings.ini next to the vault.
#pragma once

#include "passwordtools.h"

#include <QObject>
#include <QSettings>

class AppSettings : public QObject
{
    Q_OBJECT
    // Minutes without activity before the vault locks itself; 0 = never.
    Q_PROPERTY(int autoLockMinutes READ autoLockMinutes WRITE setAutoLockMinutes NOTIFY changed)
    // Seconds before a copied password or identifier is removed from the clipboard; 0 = never.
    Q_PROPERTY(int clipboardSeconds READ clipboardSeconds WRITE setClipboardSeconds NOTIFY changed)
    // Lock as soon as the application goes to the background (Android) or is minimised.
    Q_PROPERTY(bool lockOnHide READ lockOnHide WRITE setLockOnHide NOTIFY changed)
    // 0: system, 1: light, 2: dark
    Q_PROPERTY(int theme READ theme WRITE setTheme NOTIFY changed)
    // 0: master password, 1: biometrics (Android, Windows Hello). Changed through QuickUnlock,
    // which protects the vault key first.
    Q_PROPERTY(int unlockMethod READ unlockMethod NOTIFY changed)

    // Password generator
    Q_PROPERTY(int genLength READ genLength WRITE setGenLength NOTIFY changed)
    Q_PROPERTY(bool genLower READ genLower WRITE setGenLower NOTIFY changed)
    Q_PROPERTY(bool genUpper READ genUpper WRITE setGenUpper NOTIFY changed)
    Q_PROPERTY(bool genDigits READ genDigits WRITE setGenDigits NOTIFY changed)
    Q_PROPERTY(bool genSymbols READ genSymbols WRITE setGenSymbols NOTIFY changed)
    Q_PROPERTY(int genMinDigits READ genMinDigits WRITE setGenMinDigits NOTIFY changed)
    Q_PROPERTY(int genMinSymbols READ genMinSymbols WRITE setGenMinSymbols NOTIFY changed)
    Q_PROPERTY(bool genExcludeAmbiguous READ genExcludeAmbiguous WRITE setGenExcludeAmbiguous NOTIFY changed)
    Q_PROPERTY(QString genSymbolSet READ genSymbolSet WRITE setGenSymbolSet NOTIFY changed)
    Q_PROPERTY(QString genExcluded READ genExcluded WRITE setGenExcluded NOTIFY changed)

public:
    explicit AppSettings(const QString &file, QObject *parent = nullptr);

    int autoLockMinutes() const;
    void setAutoLockMinutes(int minutes);
    int clipboardSeconds() const;
    void setClipboardSeconds(int seconds);
    bool lockOnHide() const;
    void setLockOnHide(bool on);
    int theme() const;
    void setTheme(int theme);
    int unlockMethod() const;
    void setUnlockMethod(int method);

    // Local network sync: random id of this installation (created on first use) and its name.
    QString syncDeviceId();
    QString syncDeviceName() const;
    void setSyncDeviceName(const QString &name);

    int genLength() const;
    void setGenLength(int v);
    bool genLower() const;
    void setGenLower(bool v);
    bool genUpper() const;
    void setGenUpper(bool v);
    bool genDigits() const;
    void setGenDigits(bool v);
    bool genSymbols() const;
    void setGenSymbols(bool v);
    int genMinDigits() const;
    void setGenMinDigits(int v);
    int genMinSymbols() const;
    void setGenMinSymbols(int v);
    bool genExcludeAmbiguous() const;
    void setGenExcludeAmbiguous(bool v);
    QString genSymbolSet() const;
    void setGenSymbolSet(const QString &v);
    QString genExcluded() const;
    void setGenExcluded(const QString &v);

    GeneratorOptions generatorOptions() const;
    Q_INVOKABLE void resetGenerator();

signals:
    void changed();

private:
    QVariant get(const char *key, const QVariant &fallback) const;
    void set(const char *key, const QVariant &value);

    mutable QSettings m_settings;
};
