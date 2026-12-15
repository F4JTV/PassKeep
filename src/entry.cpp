#include "entry.h"

#include "crypto.h"

#include <QRegularExpression>
#include <QUuid>

QString identifierTypeName(IdentifierType type)
{
    return type == IdentifierType::Email ? QStringLiteral("email") : QStringLiteral("username");
}

IdentifierType identifierTypeFromName(const QString &name)
{
    return name == QLatin1String("email") ? IdentifierType::Email : IdentifierType::Username;
}

bool looksLikeEmail(const QString &text)
{
    static const QRegularExpression re(
        QStringLiteral("^[^@\\s]+@[^@\\s.]+(\\.[^@\\s.]+)+$"));
    return re.match(text.trimmed()).hasMatch();
}

IdentifierType guessIdentifierType(const QString &identifier)
{
    return looksLikeEmail(identifier) ? IdentifierType::Email : IdentifierType::Username;
}

QString foldForSearch(const QString &text)
{
    const QString decomposed = text.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        out.append(c);
    }
    return out.toCaseFolded();
}

static QString isoDate(const QDateTime &date)
{
    return date.isValid() ? date.toUTC().toString(Qt::ISODateWithMs) : QString();
}

QJsonObject PlainEntry::toJson() const
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("service"), service);
    o.insert(QStringLiteral("identifier"), identifier);
    o.insert(QStringLiteral("identifierType"), identifierTypeName(identifierType));
    o.insert(QStringLiteral("password"), password);
    if (!url.isEmpty())
        o.insert(QStringLiteral("url"), url);
    if (!notes.isEmpty())
        o.insert(QStringLiteral("notes"), notes);
    if (!totp.isEmpty())
        o.insert(QStringLiteral("totp"), totp);
    o.insert(QStringLiteral("created"), isoDate(created));
    o.insert(QStringLiteral("modified"), isoDate(modified));
    return o;
}

PlainEntry PlainEntry::fromJson(const QJsonObject &o)
{
    PlainEntry e;
    e.id = o.value(QStringLiteral("id")).toString();
    if (QUuid::fromString(e.id).isNull())
        e.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    e.service = o.value(QStringLiteral("service")).toString();
    e.identifier = o.value(QStringLiteral("identifier")).toString();
    const QString type = o.value(QStringLiteral("identifierType")).toString();
    e.identifierType = type.isEmpty() ? guessIdentifierType(e.identifier) : identifierTypeFromName(type);
    e.password = o.value(QStringLiteral("password")).toString();
    e.url = o.value(QStringLiteral("url")).toString();
    e.notes = o.value(QStringLiteral("notes")).toString();
    e.totp = o.value(QStringLiteral("totp")).toString();
    e.created = QDateTime::fromString(o.value(QStringLiteral("created")).toString(), Qt::ISODateWithMs);
    e.modified = QDateTime::fromString(o.value(QStringLiteral("modified")).toString(), Qt::ISODateWithMs);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (!e.created.isValid())
        e.created = e.modified.isValid() ? e.modified : now;
    if (!e.modified.isValid())
        e.modified = e.created;
    return e;
}

void PlainEntry::wipe()
{
    Crypto::wipe(password);
    Crypto::wipe(notes);
    Crypto::wipe(totp);
}

void Entry::updateSearchKey()
{
    searchKey = foldForSearch(service + QLatin1Char('\n') + identifier + QLatin1Char('\n') + url);
}

QString duplicateKey(const QString &service, const QString &identifier)
{
    return foldForSearch(service.trimmed()) + QLatin1Char('\x1f') + foldForSearch(identifier.trimmed());
}
