// Reading and writing the files chosen in a file dialog: local paths, and content:// documents of
// the Android storage access framework.
#pragma once

#include <QByteArray>
#include <QString>
#include <QUrl>

namespace FileIO {

QString pathFromUrl(const QUrl &url);
bool read(const QUrl &url, QByteArray *data, QString *error, qint64 maxSize = 64 * 1024 * 1024);
bool write(const QUrl &url, const QByteArray &data, QString *error);
// Atomic replacement of a local file (temporary file, then rename).
bool writeLocalAtomic(const QString &path, const QByteArray &data, QString *error);

} // namespace FileIO
