// Facts about the platform for the interface: version, phone or computer, data folder, safe area
// of the window (Android draws applications under the system bars), and a few helpers.
#pragma once

#include <QDateTime>
#include <QMargins>
#include <QObject>
#include <QPointer>
#include <QUrl>

class QWindow;

class Platform : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString dataDir READ dataDir CONSTANT)
    Q_PROPERTY(bool portable READ portable CONSTANT)
    // Phone or tablet. PASSKEEP_MOBILE=1 gives the same interface on a computer (layout checks).
    Q_PROPERTY(bool mobile READ mobile CONSTANT)
    Q_PROPERTY(bool android READ android CONSTANT)
    // Another Passkeep is already running with the same vault.
    Q_PROPERTY(bool alreadyRunning READ alreadyRunning CONSTANT)
    // Fixed-width font of the system, to show passwords without ambiguity.
    Q_PROPERTY(QString monoFont READ monoFont CONSTANT)
    // Parts of the window under the status bar, the navigation bar or a camera cutout, in
    // device-independent pixels (Qt 6.9 and later; 0 before).
    Q_PROPERTY(int safeTop READ safeTop NOTIFY safeAreaChanged)
    Q_PROPERTY(int safeBottom READ safeBottom NOTIFY safeAreaChanged)
    Q_PROPERTY(int safeLeft READ safeLeft NOTIFY safeAreaChanged)
    Q_PROPERTY(int safeRight READ safeRight NOTIFY safeAreaChanged)

public:
    Platform(const QString &dataDir, bool portable, bool alreadyRunning, QObject *parent = nullptr);

    QString version() const;
    QString qtVersion() const;
    QString dataDir() const { return m_dataDir; }
    bool portable() const { return m_portable; }
    bool mobile() const { return m_mobile; }
    bool android() const;
    bool alreadyRunning() const { return m_alreadyRunning; }
    QString monoFont() const;
    int safeTop() const { return m_safe.top(); }
    int safeBottom() const { return m_safe.bottom(); }
    int safeLeft() const { return m_safe.left(); }
    int safeRight() const { return m_safe.right(); }

    // Follows the safe area of the main window; on Android, forbids screenshots and the preview
    // of the application in the list of recent applications (FLAG_SECURE), and keeps the status
    // bar icons light on the dark tool bar.
    void attachWindow(QWindow *window);

    // Opens a web address in the browser (http/https only; "example.com" becomes https://...).
    Q_INVOKABLE bool openUrl(const QString &url) const;
    Q_INVOKABLE bool isValidEmail(const QString &text) const;
    Q_INVOKABLE QString formatDate(const QDateTime &date) const;
    // Folder proposed by the file dialogs (Documents), as a URL.
    Q_INVOKABLE QUrl documentsFolder() const;
    Q_INVOKABLE QUrl documentsFile(const QString &name) const;
    // Name shown for a file chosen in a dialog.
    Q_INVOKABLE QString fileDisplayName(const QUrl &url) const;

signals:
    void safeAreaChanged();

private:
    void setSafeArea(const QMargins &margins);
    void applyAndroidWindowFlags() const;

    QString m_dataDir;
    bool m_portable;
    bool m_alreadyRunning;
    bool m_mobile;
    QMargins m_safe;
    bool m_safeForced = false;
    QPointer<QWindow> m_window;
};
