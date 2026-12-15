// Test double of a biometric back end: the "system key" lives in memory, and the next result
// can be forced (cancel, invalidated...). Results come back asynchronously, as on a device.
#pragma once

#include "biometrics/backend.h"

#include <QHash>
#include <QTimer>

class FakeBiometrics : public Biometrics::Backend
{
    Q_OBJECT

public:
    Biometrics::Availability availabilityValue = Biometrics::Availability::Available;
    Biometrics::Result::Status nextStatus = Biometrics::Result::Ok;
    int prompts = 0;
    QHash<QString, QByteArray> keys;   // key name -> raw key bytes
    // Linux-like: keys only last for the session; no check needed when prompt.verify is false.
    bool session = false;

    Biometrics::Availability availability() const override { return availabilityValue; }
    void refresh() override { emit availabilityChanged(); }
    QString methodName() const override { return QStringLiteral("l'empreinte digitale"); }

    bool sessionBound() const override { return session; }
    bool hasSessionKey(const QString &keyName) const override { return !session || keys.contains(keyName); }

    void protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Biometrics::Prompt &prompt,
                 Biometrics::Callback callback) override
    {
        const bool check = !session || prompt.verify;
        if (check)
            ++prompts;
        auto r = std::make_shared<Biometrics::Result>();
        r->status = check ? take() : Biometrics::Result::Ok;
        auto plain = std::make_shared<Crypto::SecureBuffer>(secret.clone());
        // The key is stored when the result comes back, as the real back ends do.
        QTimer::singleShot(0, this, [this, r, plain, keyName, callback] {
            if (r->status == Biometrics::Result::Ok) {
                const Crypto::SecureBuffer key = Crypto::randomKey();
                keys.insert(keyName, QByteArray(reinterpret_cast<const char *>(key.data()), int(key.size())));
                r->blob = Crypto::seal(key, plain->data(), plain->size());
            }
            callback(r);
        });
    }

    void unprotect(const QString &keyName, const QByteArray &blob, const Biometrics::Prompt &,
                   Biometrics::Callback callback) override
    {
        auto r = std::make_shared<Biometrics::Result>();
        if (session && !keys.contains(keyName)) {
            r->status = Biometrics::Result::Unavailable;   // new session: no check
            QTimer::singleShot(0, this, [r, callback] { callback(r); });
            return;
        }
        ++prompts;
        r->status = take();
        if (r->status == Biometrics::Result::Ok) {
            if (!keys.contains(keyName)) {
                r->status = Biometrics::Result::Invalidated;
            } else {
                const QByteArray raw = keys.value(keyName);
                const Crypto::SecureBuffer key(raw.constData(), std::size_t(raw.size()));
                if (!Crypto::open(key, blob, {}, &r->secret))
                    r->status = Biometrics::Result::Invalidated;
            }
        }
        QTimer::singleShot(0, this, [r, callback] { callback(r); });
    }

    void forget(const QString &keyName) override { keys.remove(keyName); }

private:
    Biometrics::Result::Status take()
    {
        const Biometrics::Result::Status s = nextStatus;
        nextStatus = Biometrics::Result::Ok;
        return s;
    }
};
