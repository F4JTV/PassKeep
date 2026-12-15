#pragma once

#include "backend.h"

#include <QHash>
#include <QSet>

namespace Biometrics {

class AndroidBackend : public Backend
{
    Q_OBJECT

public:
    explicit AndroidBackend(QObject *parent = nullptr);
    ~AndroidBackend() override;

    Availability availability() const override;
    void refresh() override;
    QString methodName() const override;
    void protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Prompt &prompt,
                 Callback callback) override;
    void unprotect(const QString &keyName, const QByteArray &blob, const Prompt &prompt,
                   Callback callback) override;
    void forget(const QString &keyName) override;

    // Result of BiometricHelper, on the GUI thread.
    void deliver(qint64 request, int status, const QByteArray &data, const QString &message);

private:
    void start(const char *method, bool protecting, const QString &keyName, const uint8_t *data,
               std::size_t size, const Prompt &prompt, Callback callback);

    bool m_registered = false;
    Availability m_availability = Availability::Unsupported;
    qint64 m_lastRequest = 0;
    QHash<qint64, Callback> m_pending;
    QSet<qint64> m_protecting;
};

} // namespace Biometrics
