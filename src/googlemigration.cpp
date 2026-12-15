#include "googlemigration.h"

#include "crypto.h"

#include <QUrl>
#include <QUrlQuery>

namespace GoogleMigration {

namespace {

constexpr int MaxDataLength = 64 * 1024;

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

// Just enough of the Protocol Buffers wire format: varints and length-delimited fields; the
// other wire types are skipped.
class Reader
{
public:
    explicit Reader(const QByteArray &data)
        : m_p(reinterpret_cast<const uchar *>(data.constData()))
        , m_end(m_p + data.size())
    {
    }

    bool ok() const { return m_ok; }
    bool atEnd() const { return !m_ok || m_p >= m_end; }

    quint64 varint()
    {
        quint64 value = 0;
        for (int shift = 0; shift < 64 && m_p < m_end; shift += 7) {
            const uchar c = *m_p++;
            value |= quint64(c & 0x7F) << shift;
            if (!(c & 0x80))
                return value;
        }
        m_ok = false;
        return 0;
    }

    QByteArray bytes()
    {
        const quint64 length = varint();
        if (!m_ok || length > quint64(m_end - m_p)) {
            m_ok = false;
            return {};
        }
        QByteArray out(reinterpret_cast<const char *>(m_p), qsizetype(length));
        m_p += length;
        return out;
    }

    void skip(int wireType)
    {
        switch (wireType) {
        case 0:
            varint();
            break;
        case 1:
            advance(8);
            break;
        case 2: {
            QByteArray ignored = bytes();
            Crypto::wipe(ignored);
            break;
        }
        case 5:
            advance(4);
            break;
        default:
            m_ok = false;
        }
    }

private:
    void advance(qint64 n)
    {
        if (n > m_end - m_p)
            m_ok = false;
        else
            m_p += n;
    }

    const uchar *m_p;
    const uchar *m_end;
    bool m_ok = true;
};

bool readAccount(const QByteArray &message, Account *account)
{
    Reader r(message);
    QString name;
    quint64 algorithm = 1, digits = 1, type = 2;
    while (!r.atEnd()) {
        const quint64 key = r.varint();
        const int field = int(key >> 3), wireType = int(key & 7);
        if (field == 1 && wireType == 2) {
            Crypto::wipe(account->params.secret);
            account->params.secret = r.bytes();
        } else if (field == 2 && wireType == 2) {
            name = QString::fromUtf8(r.bytes());
        } else if (field == 3 && wireType == 2) {
            account->params.issuer = QString::fromUtf8(r.bytes()).trimmed();
        } else if (field == 4 && wireType == 0) {
            algorithm = r.varint();
        } else if (field == 5 && wireType == 0) {
            digits = r.varint();
        } else if (field == 6 && wireType == 0) {
            type = r.varint();
        } else {
            r.skip(wireType);
        }
    }
    if (!r.ok())
        return false;

    // The name may repeat the issuer ("Example:alice@example.com") or carry it alone.
    name = name.trimmed();
    const int colon = int(name.indexOf(QLatin1Char(':')));
    if (colon >= 0) {
        const QString prefix = name.left(colon).trimmed();
        if (account->params.issuer.isEmpty())
            account->params.issuer = prefix;
        if (prefix.compare(account->params.issuer, Qt::CaseInsensitive) == 0)
            name = name.mid(colon + 1).trimmed();
    }
    account->params.account = name;

    Totp::Params &p = account->params;
    p.digits = digits == 2 ? 8 : 6;
    p.period = 30;
    switch (algorithm) {
    case 2:
        p.algorithm = Totp::Algorithm::Sha256;
        break;
    case 3:
        p.algorithm = Totp::Algorithm::Sha512;
        break;
    case 4:
        account->problem = QStringLiteral("Algorithme MD5, non pris en charge.");
        break;
    default:
        p.algorithm = Totp::Algorithm::Sha1;
    }
    if (type == 1)
        account->problem = QStringLiteral("Code HOTP (fondé sur un compteur), non pris en charge.");
    if (p.secret.isEmpty())
        account->problem = QStringLiteral("Clé absente de l'export.");
    return true;
}

} // namespace

void Batch::wipe()
{
    for (Account &a : accounts)
        a.params.wipe();
    accounts.clear();
}

bool isMigration(const QString &text)
{
    return text.trimmed().startsWith(QLatin1String("otpauth-migration://"), Qt::CaseInsensitive);
}

bool parse(const QString &text, Batch *batch, QString *error)
{
    batch->wipe();
    *batch = Batch();
    if (!isMigration(text)) {
        setError(error, QStringLiteral("Ce n'est pas un export de Google Authenticator."));
        return false;
    }
    const QUrl url(text.trimmed(), QUrl::TolerantMode);
    QString data = QUrlQuery(url).queryItemValue(QStringLiteral("data"), QUrl::FullyDecoded);
    if (data.isEmpty()) {
        setError(error, QStringLiteral("L'export de Google Authenticator est incomplet (paramètre data absent)."));
        return false;
    }
    if (data.size() > MaxDataLength) {
        setError(error, QStringLiteral("L'export de Google Authenticator est trop grand."));
        Crypto::wipe(data);
        return false;
    }
    // A '+' decoded as a space by some readers.
    data.replace(QLatin1Char(' '), QLatin1Char('+'));
    QByteArray encoded = data.toLatin1();
    Crypto::wipe(data);
    auto decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) {
        decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::Base64UrlEncoding
                                                              | QByteArray::AbortOnBase64DecodingErrors);
    }
    Crypto::wipe(encoded);
    const QString unreadable = QStringLiteral("L'export de Google Authenticator est illisible : le QR code est peut-être "
                                              "abîmé ou incomplet.");
    if (!decoded) {
        setError(error, unreadable);
        return false;
    }
    QByteArray payload = std::move(decoded.decoded);

    Reader r(payload);
    bool ok = true;
    while (ok && !r.atEnd()) {
        const quint64 key = r.varint();
        const int field = int(key >> 3), wireType = int(key & 7);
        if (field == 1 && wireType == 2) {
            QByteArray message = r.bytes();
            Account account;
            ok = r.ok() && readAccount(message, &account);
            Crypto::wipe(message);
            if (ok)
                batch->accounts.append(account);
            else
                account.params.wipe();
        } else if (field == 3 && wireType == 0) {
            batch->size = int(qBound<quint64>(1, r.varint(), 1000));
        } else if (field == 4 && wireType == 0) {
            batch->index = int(qMin<quint64>(r.varint(), 999));
        } else if (field == 5 && wireType == 0) {
            batch->id = int(r.varint() & 0x7FFFFFFF);
        } else {
            r.skip(wireType);
        }
    }
    Crypto::wipe(payload);
    if (!ok || !r.ok()) {
        batch->wipe();
        setError(error, unreadable);
        return false;
    }
    if (batch->accounts.isEmpty()) {
        setError(error, QStringLiteral("L'export de Google Authenticator ne contient aucun compte."));
        return false;
    }
    if (batch->index >= batch->size)
        batch->size = batch->index + 1;
    return true;
}

} // namespace GoogleMigration
