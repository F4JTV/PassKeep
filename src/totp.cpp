#include "totp.h"

#include "crypto.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QUrl>
#include <QUrlQuery>

namespace Totp {

namespace {

constexpr char Base32Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
constexpr char SteamAlphabet[] = "23456789BCDFGHJKMNPQRTVWXY";
constexpr int MinimumKeyBytes = 5;          // 8 Base32 characters: shorter is a typing mistake
constexpr int MaximumPeriod = 3600;

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QCryptographicHash::Algorithm hashOf(Algorithm algorithm)
{
    switch (algorithm) {
    case Algorithm::Sha256:
        return QCryptographicHash::Sha256;
    case Algorithm::Sha512:
        return QCryptographicHash::Sha512;
    case Algorithm::Sha1:
        break;
    }
    return QCryptographicHash::Sha1;
}

QString algorithmName(Algorithm algorithm)
{
    switch (algorithm) {
    case Algorithm::Sha256:
        return QStringLiteral("SHA256");
    case Algorithm::Sha512:
        return QStringLiteral("SHA512");
    case Algorithm::Sha1:
        break;
    }
    return QStringLiteral("SHA1");
}

bool parseAlgorithm(const QString &name, Algorithm *algorithm)
{
    const QString n = name.trimmed().toUpper().remove(QLatin1Char('-'));
    if (n.isEmpty() || n == QLatin1String("SHA1"))
        *algorithm = Algorithm::Sha1;
    else if (n == QLatin1String("SHA256"))
        *algorithm = Algorithm::Sha256;
    else if (n == QLatin1String("SHA512"))
        *algorithm = Algorithm::Sha512;
    else
        return false;
    return true;
}

bool decodeKey(const QString &text, QByteArray *key, QString *error)
{
    if (!base32Decode(text, key)) {
        setError(error, QStringLiteral("La clé contient des caractères non valides : seules les lettres A à Z "
                                       "et les chiffres 2 à 7 sont permis."));
        return false;
    }
    if (key->size() < MinimumKeyBytes) {
        Crypto::wipe(*key);
        key->clear();
        setError(error, QStringLiteral("La clé est trop courte : vérifiez qu'elle a été copiée en entier."));
        return false;
    }
    return true;
}

// "Issuer:account", "Issuer: account" or "account".
void splitLabel(const QString &label, QString *issuer, QString *account)
{
    const int colon = int(label.indexOf(QLatin1Char(':')));
    if (colon < 0) {
        *account = label.trimmed();
        return;
    }
    *issuer = label.left(colon).trimmed();
    *account = label.mid(colon + 1).trimmed();
}

bool parseUri(const QString &text, Params *p, QString *error)
{
    const QUrl url(text, QUrl::TolerantMode);
    if (!url.isValid()) {
        setError(error, QStringLiteral("L'adresse otpauth:// n'est pas valide."));
        return false;
    }
    const QString type = url.host().toLower();
    if (type == QLatin1String("hotp")) {
        setError(error, QStringLiteral("Les codes HOTP (fondés sur un compteur) ne sont pas pris en charge, "
                                       "seulement les codes TOTP (fondés sur l'heure)."));
        return false;
    }
    if (type != QLatin1String("totp")) {
        setError(error, QStringLiteral("L'adresse otpauth:// n'est pas valide."));
        return false;
    }

    QString label = url.path(QUrl::FullyDecoded);
    if (label.startsWith(QLatin1Char('/')))
        label.remove(0, 1);
    splitLabel(label, &p->issuer, &p->account);

    const QUrlQuery query(url);
    const auto value = [&query](const char *name) {
        // Parameter names are case-insensitive in practice (some generators write "Secret").
        for (const auto &item : query.queryItems(QUrl::FullyDecoded)) {
            if (item.first.compare(QLatin1String(name), Qt::CaseInsensitive) == 0)
                return item.second;
        }
        return QString();
    };

    const QString secret = value("secret");
    if (secret.trimmed().isEmpty()) {
        setError(error, QStringLiteral("L'adresse otpauth:// ne contient pas de clé (paramètre secret)."));
        return false;
    }
    const QString issuer = value("issuer").trimmed();
    if (!issuer.isEmpty())
        p->issuer = issuer;

    const QString encoder = value("encoder");
    p->steam = encoder.compare(QLatin1String("steam"), Qt::CaseInsensitive) == 0;

    if (!parseAlgorithm(value("algorithm"), &p->algorithm)) {
        setError(error, QStringLiteral("Algorithme non pris en charge : %1 (SHA1, SHA256 ou SHA512 attendu).")
                            .arg(value("algorithm")));
        return false;
    }
    const QString digits = value("digits");
    if (p->steam) {
        p->digits = 5;
    } else if (!digits.isEmpty()) {
        bool ok = false;
        p->digits = digits.toInt(&ok);
        if (!ok || p->digits < 6 || p->digits > 8) {
            setError(error, QStringLiteral("Nombre de chiffres non pris en charge : %1 (6 à 8 attendu).").arg(digits));
            return false;
        }
    }
    const QString period = value("period");
    if (!period.isEmpty()) {
        bool ok = false;
        p->period = period.toInt(&ok);
        if (!ok || p->period < 1 || p->period > MaximumPeriod) {
            setError(error, QStringLiteral("Période non valide : %1 secondes.").arg(period));
            return false;
        }
    }
    return decodeKey(secret, &p->secret, error);
}

} // namespace

bool Params::isDefault() const
{
    return algorithm == Algorithm::Sha1 && digits == 6 && period == 30 && !steam;
}

void Params::wipe()
{
    Crypto::wipe(secret);
    secret.clear();
}

bool base32Decode(const QString &text, QByteArray *out)
{
    out->clear();
    out->reserve(text.size() * 5 / 8 + 1);
    quint32 buffer = 0;
    int bits = 0;
    for (const QChar c : text) {
        if (c.isSpace() || c == QLatin1Char('-') || c == QLatin1Char('='))
            continue;
        const char16_t u = c.toUpper().unicode();
        int value;
        if (u >= u'A' && u <= u'Z')
            value = u - u'A';
        else if (u >= u'2' && u <= u'7')
            value = u - u'2' + 26;
        else {
            Crypto::wipe(*out);
            out->clear();
            buffer = 0;
            return false;
        }
        buffer = (buffer << 5) | quint32(value);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out->append(char((buffer >> bits) & 0xFF));
        }
    }
    buffer = 0;
    return true;
}

QString base32Encode(const QByteArray &data)
{
    QString out;
    out.reserve((data.size() * 8 + 4) / 5);
    quint32 buffer = 0;
    int bits = 0;
    for (const char byte : data) {
        buffer = (buffer << 8) | quint8(byte);
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out.append(QLatin1Char(Base32Alphabet[(buffer >> bits) & 0x1F]));
        }
    }
    if (bits > 0)
        out.append(QLatin1Char(Base32Alphabet[(buffer << (5 - bits)) & 0x1F]));
    buffer = 0;
    return out;
}

bool parse(const QString &text, Params *params, QString *error)
{
    *params = Params();
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        setError(error, QStringLiteral("Indiquez la clé fournie par le site."));
        return false;
    }
    bool ok;
    if (t.startsWith(QLatin1String("otpauth://"), Qt::CaseInsensitive)) {
        ok = parseUri(t, params, error);
    } else if (t.startsWith(QLatin1String("steam://"), Qt::CaseInsensitive)) {
        params->steam = true;
        params->digits = 5;
        ok = decodeKey(t.mid(8), &params->secret, error);
    } else {
        ok = decodeKey(t, &params->secret, error);
    }
    if (!ok)
        params->wipe();
    return ok;
}

QString toUri(const Params &p)
{
    static const QByteArray labelSafe = ":@";
    QString label = p.account;
    if (!p.issuer.isEmpty())
        label = p.issuer + QLatin1Char(':') + p.account;
    QString uri = QStringLiteral("otpauth://totp/") + QString::fromLatin1(QUrl::toPercentEncoding(label, labelSafe))
                  + QStringLiteral("?secret=") + base32Encode(p.secret);
    if (!p.issuer.isEmpty())
        uri += QStringLiteral("&issuer=") + QString::fromLatin1(QUrl::toPercentEncoding(p.issuer));
    if (p.algorithm != Algorithm::Sha1)
        uri += QStringLiteral("&algorithm=") + algorithmName(p.algorithm);
    if (p.steam)
        uri += QStringLiteral("&digits=5&encoder=steam");
    else if (p.digits != 6)
        uri += QStringLiteral("&digits=%1").arg(p.digits);
    if (p.period != 30)
        uri += QStringLiteral("&period=%1").arg(p.period);
    return uri;
}

QString editableForm(const Params &p)
{
    if (!p.isDefault())
        return toUri(p);
    // Groups of four, as most sites print the key.
    const QString key = base32Encode(p.secret);
    QString out;
    for (int i = 0; i < key.size(); i += 4) {
        if (i > 0)
            out.append(QLatin1Char(' '));
        out.append(key.mid(i, 4));
    }
    return out;
}

QString canonical(const QString &text, const QString &defaultIssuer, const QString &defaultAccount, QString *error)
{
    Params p;
    if (!parse(text, &p, error))
        return {};
    if (p.issuer.isEmpty())
        p.issuer = defaultIssuer.trimmed();
    if (p.account.isEmpty())
        p.account = defaultAccount.trimmed();
    const QString uri = toUri(p);
    p.wipe();
    return uri;
}

QString hotp(const QByteArray &key, quint64 counter, Algorithm algorithm, int digits, bool steam)
{
    QByteArray message(8, '\0');
    for (int i = 7; i >= 0; --i) {
        message[i] = char(counter & 0xFF);
        counter >>= 8;
    }
    QByteArray mac = QMessageAuthenticationCode::hash(message, key, hashOf(algorithm));
    // Dynamic truncation (RFC 4226, 5.3).
    const int offset = quint8(mac.at(mac.size() - 1)) & 0x0F;
    quint32 value = (quint32(quint8(mac.at(offset)) & 0x7F) << 24) | (quint32(quint8(mac.at(offset + 1))) << 16)
                    | (quint32(quint8(mac.at(offset + 2))) << 8) | quint32(quint8(mac.at(offset + 3)));
    Crypto::wipe(mac);

    QString out;
    if (steam) {
        for (int i = 0; i < 5; ++i) {
            out.append(QLatin1Char(SteamAlphabet[value % 26]));
            value /= 26;
        }
        return out;
    }
    quint32 modulo = 1;
    for (int i = 0; i < digits; ++i)
        modulo *= 10;
    out = QString::number(value % modulo).rightJustified(digits, QLatin1Char('0'));
    return out;
}

quint64 counter(const Params &p, qint64 unixTime)
{
    if (unixTime < 0 || p.period <= 0)
        return 0;
    return quint64(unixTime) / quint64(p.period);
}

int remaining(const Params &p, qint64 unixTime)
{
    if (unixTime < 0 || p.period <= 0)
        return 0;
    return p.period - int(unixTime % p.period);
}

QString code(const Params &p, qint64 unixTime)
{
    if (p.secret.isEmpty())
        return {};
    return hotp(p.secret, counter(p, unixTime), p.algorithm, p.digits, p.steam);
}

QString grouped(const QString &code)
{
    if (code.size() < 6 || !code.at(0).isDigit())
        return code;
    const int head = int(code.size()) / 2;   // 6 -> 3+3, 7 -> 3+4, 8 -> 4+4
    return code.left(head) + QLatin1Char(' ') + code.mid(head);
}

} // namespace Totp
