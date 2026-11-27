// Clipboard that forgets what it was given: a copied password is removed after the delay set in
// the preferences, and when the application quits. On Android the clip is flagged as sensitive,
// so the system does not show it in its "copied" preview (Android 13 and later).
#pragma once

#include "crypto.h"

#include <QObject>
#include <QTimer>

class AppSettings;

class SecureClipboard : public QObject
{
    Q_OBJECT
    // Seconds left before the clipboard is cleared (0 when nothing is pending).
    Q_PROPERTY(int remaining READ remaining NOTIFY remainingChanged)

public:
    explicit SecureClipboard(AppSettings *settings, QObject *parent = nullptr);
    ~SecureClipboard() override;

    // Copies text; when sensitive, it is cleared after the delay of the preferences.
    void copy(const QString &text, bool sensitive);
    // For the interface: copies text that is not secret (generated password: sensitive).
    Q_INVOKABLE void copyText(const QString &text, bool sensitive = false);
    // Clears the clipboard if it still holds what this application put there.
    Q_INVOKABLE void clearNow();

    int remaining() const { return m_remaining; }

signals:
    void copied(bool sensitive);
    void cleared();
    void remainingChanged();

private:
    void tick();
    bool clipboardHoldsOurText() const;

    AppSettings *m_settings;
    QTimer m_timer;
    int m_remaining = 0;
    bool m_pending = false;         // something sensitive of ours may be on the clipboard
    Crypto::SecureBuffer m_printKey;
    QByteArray m_print;             // fingerprint of the copied text, not the text itself
};
