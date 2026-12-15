#pragma once

#include "backend.h"

namespace Biometrics {

class WindowsBackend : public Backend
{
    Q_OBJECT

public:
    explicit WindowsBackend(QObject *parent = nullptr);

    Availability availability() const override;
    void refresh() override;
    QString methodName() const override;
    void protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Prompt &prompt,
                 Callback callback) override;
    void unprotect(const QString &keyName, const QByteArray &blob, const Prompt &prompt,
                   Callback callback) override;
    void forget(const QString &keyName) override;

private:
    Availability m_availability = Availability::NotReady;
};

} // namespace Biometrics
