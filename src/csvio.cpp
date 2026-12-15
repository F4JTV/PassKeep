#include "csvio.h"

#include "crypto.h"
#include "totp.h"

#include <QDateTime>
#include <QHash>
#include <QStringDecoder>
#include <QUrl>
#include <QUuid>

namespace Csv {

QVector<QStringList> parse(const QString &text, QChar delimiter)
{
    QVector<QStringList> rows;
    QStringList row;
    QString field;
    bool quoted = false;      // inside a quoted field
    bool fieldStarted = false;
    const int n = int(text.size());

    auto endField = [&] {
        row.append(field);
        field.clear();
        fieldStarted = false;
    };
    auto endRow = [&] {
        endField();
        // A line with a single empty field is an empty line.
        if (!(row.size() == 1 && row.first().isEmpty()))
            rows.append(row);
        row.clear();
    };

    for (int i = 0; i < n; ++i) {
        const QChar c = text.at(i);
        if (quoted) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < n && text.at(i + 1) == QLatin1Char('"')) {
                    field.append(QLatin1Char('"'));
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                field.append(c);
            }
            continue;
        }
        if (c == QLatin1Char('"') && !fieldStarted) {
            quoted = true;
            fieldStarted = true;
        } else if (c == delimiter) {
            endField();
        } else if (c == QLatin1Char('\r')) {
            if (i + 1 < n && text.at(i + 1) == QLatin1Char('\n'))
                ++i;
            endRow();
        } else if (c == QLatin1Char('\n')) {
            endRow();
        } else {
            field.append(c);
            fieldStarted = true;
        }
    }
    if (fieldStarted || !field.isEmpty() || !row.isEmpty())
        endRow();
    return rows;
}

QChar detectDelimiter(const QString &text)
{
    // Counts the candidates on the first line, outside quotes.
    int commas = 0, semicolons = 0, tabs = 0;
    bool quoted = false;
    for (const QChar c : text) {
        if (c == QLatin1Char('"'))
            quoted = !quoted;
        else if (!quoted && (c == QLatin1Char('\n') || c == QLatin1Char('\r')))
            break;
        else if (!quoted && c == QLatin1Char(','))
            ++commas;
        else if (!quoted && c == QLatin1Char(';'))
            ++semicolons;
        else if (!quoted && c == QLatin1Char('\t'))
            ++tabs;
    }
    if (tabs > commas && tabs > semicolons)
        return QLatin1Char('\t');
    if (semicolons > commas)
        return QLatin1Char(';');
    return QLatin1Char(',');
}

QString escape(const QString &field, QChar delimiter)
{
    const bool needsQuotes = field.contains(delimiter) || field.contains(QLatin1Char('"'))
                             || field.contains(QLatin1Char('\n')) || field.contains(QLatin1Char('\r'))
                             || (!field.isEmpty() && (field.at(0).isSpace() || field.at(field.size() - 1).isSpace()));
    if (!needsQuotes)
        return field;
    QString out = field;
    out.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + out + QLatin1Char('"');
}

namespace {

enum Column { Service, Url, Username, Password, Notes, TotpKey, Type, Created, Modified };

QString normaliseHeader(const QString &name)
{
    QString h = foldForSearch(name.trimmed());
    h.remove(QLatin1Char('"'));
    h.replace(QLatin1Char('-'), QLatin1Char('_'));
    h.replace(QLatin1Char(' '), QLatin1Char('_'));
    return h;
}

// Header name -> column, for the formats listed in csvio.h.
const QHash<QString, Column> &knownHeaders()
{
    static const QHash<QString, Column> map = {
        {QStringLiteral("name"), Service},
        {QStringLiteral("title"), Service},
        {QStringLiteral("service"), Service},
        {QStringLiteral("account"), Service},
        {QStringLiteral("nom"), Service},
        {QStringLiteral("titre"), Service},
        {QStringLiteral("site"), Service},
        {QStringLiteral("url"), Url},
        {QStringLiteral("uri"), Url},
        {QStringLiteral("urls"), Url},
        {QStringLiteral("login_uri"), Url},
        {QStringLiteral("website"), Url},
        {QStringLiteral("web_site"), Url},
        {QStringLiteral("site_web"), Url},
        {QStringLiteral("adresse"), Url},
        {QStringLiteral("adresse_web"), Url},
        {QStringLiteral("username"), Username},
        {QStringLiteral("user_name"), Username},
        {QStringLiteral("login_username"), Username},
        {QStringLiteral("login"), Username},
        {QStringLiteral("user"), Username},
        {QStringLiteral("email"), Username},
        {QStringLiteral("e_mail"), Username},
        {QStringLiteral("identifier"), Username},
        {QStringLiteral("identifiant"), Username},
        {QStringLiteral("utilisateur"), Username},
        {QStringLiteral("nom_d'utilisateur"), Username},
        {QStringLiteral("pseudo"), Username},
        {QStringLiteral("password"), Password},
        {QStringLiteral("login_password"), Password},
        {QStringLiteral("pass"), Password},
        {QStringLiteral("mot_de_passe"), Password},
        {QStringLiteral("motdepasse"), Password},
        {QStringLiteral("mdp"), Password},
        {QStringLiteral("notes"), Notes},
        {QStringLiteral("note"), Notes},
        {QStringLiteral("extra"), Notes},
        {QStringLiteral("comment"), Notes},
        {QStringLiteral("comments"), Notes},
        {QStringLiteral("remarques"), Notes},
        {QStringLiteral("totp"), TotpKey},
        {QStringLiteral("login_totp"), TotpKey},
        {QStringLiteral("otp"), TotpKey},
        {QStringLiteral("otpauth"), TotpKey},
        {QStringLiteral("otp_auth"), TotpKey},
        {QStringLiteral("otpsecret"), TotpKey},
        {QStringLiteral("otp_secret"), TotpKey},
        {QStringLiteral("otpurl"), TotpKey},
        {QStringLiteral("otp_url"), TotpKey},
        {QStringLiteral("one_time_password"), TotpKey},
        {QStringLiteral("2fa"), TotpKey},
        {QStringLiteral("double_authentification"), TotpKey},
        {QStringLiteral("type"), Type},
        {QStringLiteral("created"), Created},
        {QStringLiteral("modified"), Modified},
    };
    return map;
}

QString guessFormat(const QStringList &headers)
{
    const QString joined = headers.join(QLatin1Char(','));
    if (joined.contains(QLatin1String("login_uri")) && joined.contains(QLatin1String("login_password")))
        return QStringLiteral("Bitwarden");
    if (joined.contains(QLatin1String("httprealm")) || joined.contains(QLatin1String("formactionorigin")))
        return QStringLiteral("Firefox");
    if (headers.contains(QLatin1String("group")) && headers.contains(QLatin1String("title")))
        return QStringLiteral("KeePass / KeePassXC");
    if (headers.contains(QLatin1String("grouping")) && headers.contains(QLatin1String("extra")))
        return QStringLiteral("LastPass");
    if (headers.contains(QLatin1String("identifiertype")))
        return QStringLiteral("Passkeep");
    if (headers == QStringList{QStringLiteral("name"), QStringLiteral("url"), QStringLiteral("username"),
                               QStringLiteral("password")}
        || headers == QStringList{QStringLiteral("name"), QStringLiteral("url"), QStringLiteral("username"),
                                  QStringLiteral("password"), QStringLiteral("note")})
        return QStringLiteral("Chrome / Edge / Brave");
    return QStringLiteral("CSV");
}

QString serviceFromUrl(const QString &url)
{
    const QUrl u = QUrl::fromUserInput(url.trimmed());
    QString host = u.host();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    return host.isEmpty() ? url.trimmed() : host;
}

QString decode(const QByteArray &data)
{
    QByteArray bytes = data;
    if (bytes.startsWith("\xEF\xBB\xBF"))
        bytes.remove(0, 3);
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString text = utf8.decode(bytes);
    if (utf8.hasError()) {
        // Spreadsheets on Windows often save in Windows-1252.
        QStringDecoder latin(QStringDecoder::Latin1);
        text = latin.decode(bytes);
    }
    return text;
}

} // namespace

ImportResult importEntries(const QByteArray &data)
{
    ImportResult result;
    const QString text = decode(data);
    const QVector<QStringList> rows = parse(text, detectDelimiter(text));
    if (rows.isEmpty()) {
        result.error = QStringLiteral("Le fichier est vide.");
        return result;
    }

    QStringList headers;
    // A role may have several columns (Proton Pass: email and username): the first non-empty wins.
    QHash<Column, QVector<int>> columns;
    const auto &known = knownHeaders();
    for (int i = 0; i < rows.first().size(); ++i) {
        const QString h = normaliseHeader(rows.first().at(i));
        headers.append(h);
        const auto it = known.constFind(h);
        if (it != known.cend())
            columns[it.value()].append(i);
    }
    if (!columns.contains(Password) || (!columns.contains(Username) && !columns.contains(Service)
                                        && !columns.contains(Url))) {
        result.error = QStringLiteral("En-tête non reconnu : la première ligne doit nommer les colonnes "
                                      "(par exemple name, url, username, password, notes).");
        return result;
    }
    result.format = guessFormat(headers);

    auto cell = [&](const QStringList &row, Column c) {
        const QVector<int> indexes = columns.value(c);
        for (const int i : indexes) {
            if (i < row.size() && !row.at(i).trimmed().isEmpty())
                return row.at(i);
        }
        return QString();
    };
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (int r = 1; r < rows.size(); ++r) {
        const QStringList &row = rows.at(r);
        const QString type = cell(row, Type).trimmed().toLower();
        PlainEntry e;
        e.identifier = cell(row, Username).trimmed();
        e.password = cell(row, Password);
        // Bitwarden exports notes, cards and identities with the logins.
        if ((!type.isEmpty() && type != QLatin1String("login") && columns.contains(Type) && result.format == QLatin1String("Bitwarden"))
            || (e.identifier.isEmpty() && e.password.isEmpty())) {
            ++result.skipped;
            continue;
        }
        e.url = cell(row, Url).trimmed();
        // Several URLs (1Password, Proton Pass): keep the first one.
        const int comma = int(e.url.indexOf(QLatin1Char(',')));
        if (comma > 0)
            e.url = e.url.left(comma).trimmed();
        e.service = cell(row, Service).trimmed();
        if (e.service.isEmpty())
            e.service = e.url.isEmpty() ? e.identifier : serviceFromUrl(e.url);
        e.notes = cell(row, Notes);
        QString totp = cell(row, TotpKey).trimmed();
        if (!totp.isEmpty()) {
            e.totp = Totp::canonical(totp, e.service, e.identifier);
            // Kept in the notes when it is not a key Passkeep can use, so that nothing is lost.
            if (e.totp.isEmpty()) {
                if (!e.notes.isEmpty())
                    e.notes += QLatin1Char('\n');
                e.notes += QStringLiteral("Clé de double authentification non reconnue : %1").arg(totp);
                ++result.totpRejected;
            } else {
                ++result.totpImported;
            }
            Crypto::wipe(totp);
        }
        e.identifierType = guessIdentifierType(e.identifier);
        e.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        e.created = QDateTime::fromString(cell(row, Created), Qt::ISODateWithMs);
        e.modified = QDateTime::fromString(cell(row, Modified), Qt::ISODateWithMs);
        if (!e.created.isValid())
            e.created = now;
        if (!e.modified.isValid())
            e.modified = e.created;
        result.entries.append(e);
    }
    if (result.entries.isEmpty() && result.error.isEmpty())
        result.error = QStringLiteral("Aucun identifiant trouvé dans le fichier.");
    return result;
}

QByteArray exportEntries(const QVector<PlainEntry> &entries)
{
    QString out = QStringLiteral("name,url,username,password,notes,totp\r\n");
    for (const PlainEntry &e : entries) {
        out += escape(e.service) + QLatin1Char(',') + escape(e.url) + QLatin1Char(',') + escape(e.identifier)
               + QLatin1Char(',') + escape(e.password) + QLatin1Char(',') + escape(e.notes) + QLatin1Char(',')
               + escape(e.totp) + QStringLiteral("\r\n");
    }
    QByteArray bytes = out.toUtf8();
    out.fill(QLatin1Char(' '));
    return bytes;
}

} // namespace Csv
