// Exports of Google Authenticator ("Transfer accounts > Export accounts"): QR codes holding an
// otpauth-migration://offline?data=... address, whose data is a Protocol Buffers message
// (MigrationPayload) in Base64. A large export is split into several QR codes (batches).
//
//   MigrationPayload: 1 otp_parameters (repeated), 2 version, 3 batch_size, 4 batch_index,
//                     5 batch_id
//   OtpParameters:    1 secret (bytes), 2 name, 3 issuer, 4 algorithm (1 SHA1, 2 SHA256,
//                     3 SHA512, 4 MD5), 5 digits (1 six, 2 eight), 6 type (1 HOTP, 2 TOTP),
//                     7 counter
#pragma once

#include "totp.h"

#include <QString>
#include <QVector>

namespace GoogleMigration {

struct Account
{
    Totp::Params params;     // secret, algorithm, digits, issuer, account; wipe() when done
    QString problem;         // why the account cannot be used (HOTP, MD5...), empty otherwise

    bool usable() const { return problem.isEmpty(); }
};

struct Batch
{
    QVector<Account> accounts;
    int size = 1;            // number of QR codes of the export
    int index = 0;           // this one, from 0
    int id = 0;              // same for all the QR codes of one export

    void wipe();
};

bool isMigration(const QString &text);

// Reads an otpauth-migration:// address. On failure returns false and a message in French.
bool parse(const QString &text, Batch *batch, QString *error = nullptr);

} // namespace GoogleMigration
