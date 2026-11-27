// Locks the vault after a period without keyboard, mouse or touch activity, and optionally as soon
// as the application goes to the background (Android) or its window is minimised.
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>

class AppSettings;
class QWindow;
class Vault;

class AutoLock : public QObject
{
    Q_OBJECT
    // Seconds before the automatic lock (-1 when disabled or locked).
    Q_PROPERTY(int remaining READ remaining NOTIFY remainingChanged)

public:
    AutoLock(Vault *vault, AppSettings *settings, QObject *parent = nullptr);

    void attachWindow(QWindow *window);
    int remaining() const { return m_remaining; }

    // A system file dialog sends the application to the background on Android: the interface
    // holds the lock off while one is open.
    Q_INVOKABLE void inhibit();
    Q_INVOKABLE void release();
    Q_INVOKABLE void touch();

signals:
    void remainingChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void check();
    void onApplicationStateChanged(Qt::ApplicationState state);

    Vault *m_vault;
    AppSettings *m_settings;
    QPointer<QWindow> m_window;
    QElapsedTimer m_lastActivity;
    QTimer m_timer;
    int m_inhibit = 0;
    int m_remaining = -1;
};
