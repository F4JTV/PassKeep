#include "appsettings.h"
#include "autolock.h"
#include "generatorservice.h"
#include "platform.h"
#include "qrimageprovider.h"
#include "qrreader.h"
#include "sync/syncservice.h"
#include "quickunlock.h"
#include "secureclipboard.h"
#include "vault.h"

#ifdef PASSKEEP_QR_CAMERA
#include "qrcamera.h"
#endif

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTranslator>
#include <QtQml>

#include <cstdio>
#include <cstring>

namespace {

// Data folder: PASSKEEP_DATA_DIR, else "data" next to the program when a portable.txt file is
// there (USB key), else the application data folder of the system.
QString dataDirectory(bool *portable)
{
    *portable = false;
    const QString forced = qEnvironmentVariable("PASSKEEP_DATA_DIR");
    if (!forced.isEmpty())
        return QDir(forced).absolutePath();
#ifndef Q_OS_ANDROID
    const QDir appDir(QCoreApplication::applicationDirPath());
    if (QFileInfo::exists(appDir.filePath(QStringLiteral("portable.txt")))) {
        *portable = true;
        return appDir.filePath(QStringLiteral("data"));
    }
#endif
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

template<typename T>
void registerSingleton(const char *name, T *instance)
{
    qmlRegisterSingletonInstance("Passkeep.Core", 1, 0, name, instance);
}

} // namespace

int main(int argc, char *argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--version") == 0) {
            std::printf("Passkeep %s\n", PASSKEEP_VERSION);
            return 0;
        }
    }

    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Passkeep"));
    QCoreApplication::setApplicationName(QStringLiteral("Passkeep"));
    QCoreApplication::setApplicationVersion(QStringLiteral(PASSKEEP_VERSION));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Passkeep"));
    QGuiApplication::setDesktopFileName(QStringLiteral("passkeep"));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/Passkeep/icons/passkeep.png")));
    QQuickStyle::setStyle(QStringLiteral("Material"));

    // The interface is in French: Qt's own texts too (file dialogs, standard buttons), when the
    // translations are installed (system Qt) or deployed next to the program (Windows).
    QLocale::setDefault(QLocale(QLocale::French, QLocale::France));
    QTranslator qtTranslator;
    const QStringList translationDirs = {
        QLibraryInfo::path(QLibraryInfo::TranslationsPath),
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("translations")),
    };
    for (const QString &dir : translationDirs) {
        if (qtTranslator.load(QLocale(QLocale::French), QStringLiteral("qt"), QStringLiteral("_"), dir)) {
            QCoreApplication::installTranslator(&qtTranslator);
            break;
        }
    }

    bool portable = false;
    const QString dataDir = dataDirectory(&portable);
    QDir().mkpath(dataDir);
#ifndef Q_OS_WIN
    // The vault is encrypted, but nobody else needs to list this folder.
    QFile::setPermissions(dataDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#endif

    // Two windows on the same vault would overwrite each other's changes. Android runs a single
    // instance anyway (and recycles process ids, which could make an old lock look alive).
#ifdef Q_OS_ANDROID
    const bool alreadyRunning = false;
#else
    QLockFile instanceLock(QDir(dataDir).filePath(QStringLiteral("passkeep.lock")));
    instanceLock.setStaleLockTime(0);
    const bool alreadyRunning = !instanceLock.tryLock(200);
#endif

    AppSettings settings(QDir(dataDir).filePath(QStringLiteral("settings.ini")));
    SecureClipboard clipboard(&settings);
    Vault vault(QDir(dataDir).filePath(QStringLiteral("vault.pkv")), &clipboard);
    GeneratorService generator(&settings);
    Platform platform(dataDir, portable, alreadyRunning);
    AutoLock autoLock(&vault, &settings);
    QuickUnlock quickUnlock(&vault, &settings, &autoLock, dataDir, Biometrics::createPlatformBackend());
    QrReader qrReader;
    SyncService syncService(&vault, &settings);
#ifdef PASSKEEP_QR_CAMERA
    QrCamera qrCamera;
    registerSingleton("QrCamera", &qrCamera);
#endif

    registerSingleton("Vault", &vault);
    registerSingleton("Prefs", &settings);
    registerSingleton("Generator", &generator);
    registerSingleton("Clipboard", &clipboard);
    registerSingleton("App", &platform);
    registerSingleton("AutoLock", &autoLock);
    registerSingleton("Biometrics", &quickUnlock);
    registerSingleton("QrCode", &qrReader);
    registerSingleton("Sync", &syncService);

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("qr"), new QrImageProvider);
    engine.addImportPath(QStringLiteral("qrc:/qt/qml"));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.load(QUrl(QStringLiteral("qrc:/qt/qml/Passkeep/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
        platform.attachWindow(window);
        autoLock.attachWindow(window);
    }

    // On exit the vault wipes its keys and the clipboard forgets a copied password (destructors).
    return app.exec();
}
