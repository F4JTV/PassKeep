// Time-based one-time passwords for two-factor authentication (RFC 6238, on top of the HOTP
// values of RFC 4226): Base32 keys, otpauth:// URIs (the "key URI format" of Google
// Authenticator, read by every authenticator app), SHA-1, SHA-256 or SHA-512, 6 to 8 digits,
// any period, and the 5-character codes of Steam Guard.
#pragma once

#include <QByteArray>
#include <QString>

namespace Totp {

enum class Algorithm { Sha1, Sha256, Sha512 };

struct Params
{
    QByteArray secret;                      // raw key: call wipe() when done
    Algorithm algorithm = Algorithm::Sha1;
    int digits = 6;                         // 6 to 8 (5 for Steam)
    int period = 30;                        // seconds
    bool steam = false;                     // Steam Guard alphabet
    QString issuer;                         // service that issued the key, may be empty
    QString account;                        // account name in the label, may be empty

    // SHA-1, 6 digits, 30 seconds: what a bare Base32 key means.
    bool isDefault() const;
    void wipe();
};

// RFC 4648 Base32. Decoding ignores case, spaces, dashes and the '=' padding; it fails on any
// other character outside A-Z and 2-7. Encoding writes no padding.
bool base32Decode(const QString &text, QByteArray *out);
QString base32Encode(const QByteArray &data);

// Reads what an authenticator setup page gives: an otpauth://totp/ URI, a bare Base32 key, or a
// steam:// key. On failure returns false and, if error is set, a message in French.
bool parse(const QString &text, Params *params, QString *error = nullptr);

// Canonical otpauth://totp/ URI, the form kept in the vault and written to exports: label
// "issuer:account", secret, issuer, then algorithm, digits and period when they are not the
// defaults, and encoder=steam for Steam.
QString toUri(const Params &params);
// What the entry editor shows: the bare Base32 key with the default settings, the URI otherwise.
QString editableForm(const Params &params);
// Parses text and returns its canonical URI. A key that names no issuer or account is labelled
// with defaultIssuer and defaultAccount (the service and identifier of the entry). Returns an
// empty string, with *error set, when text is not a usable key.
QString canonical(const QString &text, const QString &defaultIssuer, const QString &defaultAccount,
                  QString *error = nullptr);

// HOTP value (RFC 4226) for a counter: decimal digits, or the Steam alphabet.
QString hotp(const QByteArray &key, quint64 counter, Algorithm algorithm, int digits, bool steam = false);
// Code valid at unixTime (seconds since 1970).
QString code(const Params &params, qint64 unixTime);
// Number of the time step at unixTime, and seconds left before the next one.
quint64 counter(const Params &params, qint64 unixTime);
int remaining(const Params &params, qint64 unixTime);
// Code split in two groups for reading: "123 456", "1234 5678", "123 4567". Steam codes stay whole.
QString grouped(const QString &code);

} // namespace Totp
