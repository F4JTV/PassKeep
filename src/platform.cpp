#include "platform.h"

#include "entry.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QLocale>
#include <QStandardPaths>
#include <QStyleHints>
#include <QWindow>

#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QtCore/qcoreapplication_platform.h>
#endif

Platform::Platform(const QString &dataDir, bool portable, bool alreadyRunning, QObject *parent)
    : QObject(parent)
    , m_dataDir(dataDir)
    , m_portable(portable)
    , m_alreadyRunning(alreadyRunning)
{
#ifdef Q_OS_ANDROID
    m_mobile = true;
#else
    m_mobile = qEnvironmentVariableIntValue("PASSKEEP_MOBILE") != 0;
#endif
    // PASSKEEP_SAFE_AREA=top,right,bottom,left: simulates the bars of a phone on a computer.
    const QStringList forced = qEnvironmentVariable("PASSKEEP_SAFE_AREA").split(QLatin1Char(','));
    if (forced.size() == 4) {
        m_safe = QMargins(forced.at(3).toInt(), forced.at(0).toInt(), forced.at(1).toInt(), forced.at(2).toInt());
        m_safeForced = true;
    }
}

QString Platform::version() const
{
    return QCoreApplication::applicationVersion();
}

QString Platform::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

bool Platform::android() const
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return false;
#endif
}

QString Platform::monoFont() const
{
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

void Platform::attachWindow(QWindow *window)
{
    if (!window || m_window == window)
        return;
    m_window = window;
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (!m_safeForced) {
        setSafeArea(window->safeAreaMargins());
        connect(window, &QWindow::safeAreaMarginsChanged, this, &Platform::setSafeArea);
    }
#endif
#ifdef Q_OS_ANDROID
    applyAndroidWindowFlags();
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // Qt resets the status bar appearance when the system switches between light and dark mode.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] { applyAndroidWindowFlags(); });
#endif
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive)
            applyAndroidWindowFlags();
    });
#endif
}

void Platform::setSafeArea(const QMargins &margins)
{
    if (margins == m_safe)
        return;
    m_safe = margins;
    emit safeAreaChanged();
}

void Platform::applyAndroidWindowFlags() const
{
#ifdef Q_OS_ANDROID
    (void)QNativeInterface::QAndroidApplication::runOnAndroidMainThread([] {
        const QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.isValid())
            return;
        const QJniObject window = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
        if (!window.isValid())
            return;
        // WindowManager.LayoutParams.FLAG_SECURE: no screenshots, no screen recording, blank
        // thumbnail in the recent applications.
        const jint flagSecure = 0x00002000;
        window.callMethod<void>("setFlags", "(II)V", flagSecure, flagSecure);
        if (QNativeInterface::QAndroidApplication::sdkVersion() < 30)
            return;
        const QJniObject controller =
            window.callObjectMethod("getInsetsController", "()Landroid/view/WindowInsetsController;");
        if (!controller.isValid())
            return;
        const jint lightStatusBars = 0x8; // WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
        // Light icons on the dark tool bar drawn behind the status bar.
        controller.callMethod<void>("setSystemBarsAppearance", "(II)V", jint(0), lightStatusBars);
    });
#endif
}

bool Platform::openUrl(const QString &url) const
{
    QString text = url.trimmed();
    if (text.isEmpty())
        return false;
    if (!text.contains(QLatin1String("://")))
        text.prepend(QLatin1String("https://"));
    const QUrl u(text, QUrl::TolerantMode);
    if (!u.isValid() || (u.scheme() != QLatin1String("http") && u.scheme() != QLatin1String("https")))
        return false;
    return QDesktopServices::openUrl(u);
}

bool Platform::isValidEmail(const QString &text) const
{
    return looksLikeEmail(text);
}

QString Platform::formatDate(const QDateTime &date) const
{
    if (!date.isValid())
        return {};
    return QLocale(QLocale::French, QLocale::France).toString(date.toLocalTime(), QStringLiteral("d MMMM yyyy 'à' HH:mm"));
}

static QString documentsPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return !dir.isEmpty() && QDir(dir).exists() ? dir : QDir::homePath();
}

QUrl Platform::documentsFolder() const
{
    return QUrl::fromLocalFile(documentsPath());
}

QUrl Platform::documentsFile(const QString &name) const
{
    return QUrl::fromLocalFile(QDir(documentsPath()).filePath(name));
}

QString Platform::fileDisplayName(const QUrl &url) const
{
    if (url.isLocalFile())
        return QFileInfo(url.toLocalFile()).fileName();
    // content://.../document/primary%3ADownload%2Fpasskeep.passkeep
    const QString decoded = QUrl::fromPercentEncoding(url.toString().toUtf8());
    const int slash = int(decoded.lastIndexOf(QLatin1Char('/')));
    const int colon = int(decoded.lastIndexOf(QLatin1Char(':')));
    return decoded.mid(qMax(slash, colon) + 1);
}
