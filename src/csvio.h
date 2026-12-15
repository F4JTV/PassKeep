// CSV import and export of entries (RFC 4180), compatible with the files of other password
// managers and browsers.
#pragma once

#include "entry.h"

#include <QByteArray>
#include <QChar>
#include <QString>
#include <QStringList>
#include <QVector>

namespace Csv {

// Splits CSV text into rows of fields: quoted fields, doubled quotes, line breaks inside quotes,
// CRLF or LF line ends. Empty lines are skipped.
QVector<QStringList> parse(const QString &text, QChar delimiter = QLatin1Char(','));
// Comma, semicolon (spreadsheets set to French) or tab, from the header line.
QChar detectDelimiter(const QString &text);
QString escape(const QString &field, QChar delimiter = QLatin1Char(','));

struct ImportResult
{
    QVector<PlainEntry> entries;
    int skipped = 0;          // rows without identifier and password (notes, cards...)
    int totpImported = 0;     // two-factor keys read
    int totpRejected = 0;     // two-factor values that are not usable keys: kept in the notes
    QString format;           // recognised application, for the user
    QString error;            // set when nothing could be read
};

// Recognised headers (case and accents ignored): Passkeep, Bitwarden, KeePass/KeePassXC, Chrome,
// Edge, Brave, Firefox, LastPass, Dashlane, 1Password, Proton Pass, and generic files with columns
// such as name/title, url, username/login/email, password, notes, totp/otpauth. Two-factor keys
// are stored as canonical otpauth:// URIs.
ImportResult importEntries(const QByteArray &data);

// Columns: name, url, username, password, notes (the "Chrome" layout, read by most managers),
// then totp (otpauth:// URI), the column Proton Pass, LastPass and KeePassXC use.
QByteArray exportEntries(const QVector<PlainEntry> &entries);

} // namespace Csv
