#include "autolock.h"

#include "appsettings.h"
#include "vault.h"

#include <QEvent>
#include <QGuiApplication>
#include <QWindow>

AutoLock::AutoLock(Vault *vault, AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_vault(vault)
    , m_settings(settings)
{
    m_lastActivity.start();
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &AutoLock::check);
    connect(m_vault, &Vault::unlockedChanged, this, [this] {
        m_lastActivity.restart();
        if (m_vault->isUnlocked())
            m_timer.start();
        else
            m_timer.stop();
        check();
    });
    connect(m_settings, &AppSettings::changed, this, &AutoLock::check);
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &AutoLock::onApplicationStateChanged);
    qGuiApp->installEventFilter(this);
}

void AutoLock::attachWindow(QWindow *window)
{
    m_window = window;
    if (!window)
        return;
    connect(window, &QWindow::visibilityChanged, this, [this](QWindow::Visibility visibility) {
        if (visibility == QWindow::Minimized && m_settings->lockOnHide() && m_inhibit == 0)
            m_vault->lock();
    });
}

void AutoLock::inhibit()
{
    ++m_inhibit;
}

void AutoLock::release()
{
    m_inhibit = qMax(0, m_inhibit - 1);
    m_lastActivity.restart();
}

void AutoLock::touch()
{
    m_lastActivity.restart();
}

bool AutoLock::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
        m_lastActivity.restart();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void AutoLock::onApplicationStateChanged(Qt::ApplicationState state)
{
    if (!m_vault->isUnlocked())
        return;
    if (state == Qt::ApplicationActive) {
        // The event loop may have been paused in the background: check the delay at once.
        check();
        return;
    }
    // ApplicationInactive only means another window has the focus: not a reason to lock.
    const bool background = state == Qt::ApplicationSuspended || state == Qt::ApplicationHidden;
    if (background && m_settings->lockOnHide() && m_inhibit == 0)
        m_vault->lock();
}

void AutoLock::check()
{
    int remaining = -1;
    const int minutes = m_settings->autoLockMinutes();
    if (m_vault->isUnlocked() && minutes > 0) {
        const qint64 limit = qint64(minutes) * 60 * 1000;
        const qint64 elapsed = m_lastActivity.elapsed();
        if (m_inhibit > 0 || m_vault->isBusy()) {
            m_lastActivity.restart();
            remaining = minutes * 60;
        } else if (elapsed >= limit) {
            m_vault->lock();
            remaining = -1;
        } else {
            remaining = int((limit - elapsed + 999) / 1000);
        }
    }
    if (remaining != m_remaining) {
        m_remaining = remaining;
        emit remainingChanged();
    }
}
