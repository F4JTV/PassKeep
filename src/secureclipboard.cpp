#include "secureclipboard.h"

#include "appsettings.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QtCore/qcoreapplication_platform.h>
#endif

namespace {

#ifdef Q_OS_ANDROID
// ClipboardManager.setPrimaryClip with ClipDescription.EXTRA_IS_SENSITIVE. Returns false if
// anything is missing, so the caller falls back to QClipboard.
bool setAndroidClip(const QString &text, bool sensitive)
{
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid())
        return false;
    const QJniObject serviceName = QJniObject::getStaticObjectField(
        "android/content/Context", "CLIPBOARD_SERVICE", "Ljava/lang/String;");
    const QJniObject manager = context.callObjectMethod(
        "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", serviceName.object<jstring>());
    if (!manager.isValid())
        return false;
    const QJniObject label = QJniObject::fromString(QStringLiteral("Passkeep"));
    const QJniObject value = QJniObject::fromString(text);
    const QJniObject clip = QJniObject::callStaticObjectMethod(
        "android/content/ClipData", "newPlainText",
        "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;",
        label.object<jstring>(), value.object<jstring>());
    if (!clip.isValid())
        return false;
    if (sensitive) {
        const QJniObject description = clip.callObjectMethod("getDescription", "()Landroid/content/ClipDescription;");
        const QJniObject extras("android/os/PersistableBundle");
        if (description.isValid() && extras.isValid()) {
            const QJniObject key = QJniObject::fromString(QStringLiteral("android.content.extra.IS_SENSITIVE"));
            extras.callMethod<void>("putBoolean", "(Ljava/lang/String;Z)V", key.object<jstring>(), jboolean(true));
            description.callMethod<void>("setExtras", "(Landroid/os/PersistableBundle;)V", extras.object());
        }
    }
    manager.callMethod<void>("setPrimaryClip", "(Landroid/content/ClipData;)V", clip.object());
    return true;
}
#endif

} // namespace

SecureClipboard::SecureClipboard(AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_printKey(Crypto::randomKey())
{
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &SecureClipboard::tick);
}

SecureClipboard::~SecureClipboard()
{
    clearNow();
}

void SecureClipboard::copy(const QString &text, bool sensitive)
{
    bool done = false;
#ifdef Q_OS_ANDROID
    done = setAndroidClip(text, sensitive);
#endif
    if (!done) {
        auto *mime = new QMimeData;
        mime->setText(text);
#if defined(Q_OS_WIN)
        // Keeps the password out of the Windows clipboard history and cloud clipboard.
        if (sensitive) {
            const QByteArray zero(4, '\0'); // DWORD 0
            mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"ExcludeClipboardContentFromMonitorProcessing\""), zero);
            mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"CanIncludeInClipboardHistory\""), zero);
            mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"CanUploadToCloudClipboard\""), zero);
        }
#elif defined(Q_OS_LINUX)
        // Clipboard managers of KDE and others skip entries marked as secrets.
        if (sensitive)
            mime->setData(QStringLiteral("x-kde-passwordManagerHint"), QByteArrayLiteral("secret"));
#endif
        QGuiApplication::clipboard()->setMimeData(mime);
    }

    const QByteArray utf8 = text.toUtf8();
    m_print = Crypto::fingerprint(m_printKey, utf8);
    QByteArray copy = utf8;
    Crypto::wipe(copy);

    const int delay = m_settings->clipboardSeconds();
    m_pending = sensitive;
    if (sensitive && delay > 0) {
        m_remaining = delay;
        m_timer.start();
    } else {
        m_remaining = 0;
        m_timer.stop();
    }
    emit remainingChanged();
    emit copied(sensitive);
}

void SecureClipboard::copyText(const QString &text, bool sensitive)
{
    copy(text, sensitive);
}

bool SecureClipboard::clipboardHoldsOurText() const
{
    if (m_print.isEmpty())
        return false;
    const QString current = QGuiApplication::clipboard()->text();
#ifdef Q_OS_ANDROID
    // Android 10 and later hide the clipboard from applications in the background: clear anyway.
    if (current.isEmpty())
        return true;
#endif
    QByteArray utf8 = current.toUtf8();
    const bool ours = Crypto::fingerprint(m_printKey, utf8) == m_print;
    Crypto::wipe(utf8);
    return ours;
}

void SecureClipboard::clearNow()
{
    m_timer.stop();
    if (m_pending && clipboardHoldsOurText()) {
        QGuiApplication::clipboard()->clear();
        emit cleared();
    }
    m_pending = false;
    m_print.clear();
    if (m_remaining != 0) {
        m_remaining = 0;
        emit remainingChanged();
    }
}

void SecureClipboard::tick()
{
    if (--m_remaining <= 0) {
        clearNow();
        return;
    }
    emit remainingChanged();
}
