#include "fileio.h"

#include <QFile>
#include <QSaveFile>

namespace FileIO {

QString pathFromUrl(const QUrl &url)
{
    if (url.isLocalFile())
        return url.toLocalFile();
    if (url.scheme().isEmpty())
        return url.toString();
    // content://... on Android: QFile opens it through the storage access framework.
    return url.toString();
}

bool read(const QUrl &url, QByteArray *data, QString *error, qint64 maxSize)
{
    QFile file(pathFromUrl(url));
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("Impossible d'ouvrir le fichier : %1").arg(file.errorString());
        return false;
    }
    const qint64 size = file.size();
    if (size > maxSize) {
        *error = QStringLiteral("Le fichier est trop volumineux.");
        return false;
    }
    *data = file.readAll();
    if (data->size() > maxSize) {
        data->clear();
        *error = QStringLiteral("Le fichier est trop volumineux.");
        return false;
    }
    return true;
}

bool write(const QUrl &url, const QByteArray &data, QString *error)
{
    const QString path = pathFromUrl(url);
    if (url.isLocalFile() || url.scheme().isEmpty())
        return writeLocalAtomic(path, data, error);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("Impossible d'écrire le fichier : %1").arg(file.errorString());
        return false;
    }
    if (file.write(data) != data.size()) {
        *error = QStringLiteral("Écriture incomplète : %1").arg(file.errorString());
        return false;
    }
    file.close();
    return true;
}

bool writeLocalAtomic(const QString &path, const QByteArray &data, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("Impossible d'écrire %1 : %2").arg(path, file.errorString());
        return false;
    }
    if (file.write(data) != data.size() || !file.commit()) {
        *error = QStringLiteral("Impossible d'enregistrer %1 : %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

} // namespace FileIO
