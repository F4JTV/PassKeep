// Vault entries: the plain form (only while it is read, written or edited) and the form kept in
// memory while the vault is unlocked, in which the password, the notes and the TOTP key stay
// encrypted.
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QVector>

enum class IdentifierType { Email, Username };

QString identifierTypeName(IdentifierType type);             // "email" or "username"
IdentifierType identifierTypeFromName(const QString &name);  // anything else: Username
// Email address syntax check (local@domain.tld), deliberately tolerant.
bool looksLikeEmail(const QString &text);
IdentifierType guessIdentifierType(const QString &identifier);

// Lower case, without accents: "Éléphant" and "elephant" match in a search.
QString foldForSearch(const QString &text);

struct PlainEntry
{
    QString id;
    QString service;
    QString identifier;
    IdentifierType identifierType = IdentifierType::Username;
    QString password;
    QString url;
    QString notes;
    QString totp;            // two-factor key: canonical otpauth://totp/ URI, empty if none
    QDateTime created;
    QDateTime modified;

    QJsonObject toJson() const;
    static PlainEntry fromJson(const QJsonObject &object);
    // Best-effort erasure of the secrets (QString copies made elsewhere are not reached).
    void wipe();
};

struct Entry
{
    QString id;
    QString service;
    QString identifier;
    IdentifierType identifierType = IdentifierType::Username;
    QString url;
    QByteArray sealedPassword;   // sealed with the session key
    QByteArray sealedNotes;      // empty when there are no notes
    QByteArray sealedTotp;       // empty when there is no two-factor key
    QByteArray passwordPrint;    // keyed fingerprint of the password, to find reused ones
    bool hasPassword = false;    // false: two-factor key only (imported from an authenticator)
    int strength = 0;            // 0 (very weak) to 4 (very strong); only meaningful with a password
    QDateTime created;
    QDateTime modified;
    QString searchKey;           // folded service, identifier and URL

    bool hasNotes() const { return !sealedNotes.isEmpty(); }
    bool hasTotp() const { return !sealedTotp.isEmpty(); }
    void updateSearchKey();
};

// Key that identifies the same account in two lists: service and identifier, folded.
QString duplicateKey(const QString &service, const QString &identifier);
