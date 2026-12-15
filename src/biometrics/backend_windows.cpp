// Windows back end: Windows Hello (face, fingerprint or Windows Hello PIN).
//
// KeyCredentialManager keeps an RSA key pair in the TPM (or the secure storage of Windows),
// usable only after a Windows Hello check. Its signatures are deterministic (PKCS #1 v1.5), so
// the signature of a random challenge, hashed, gives the same 256-bit key each time: it seals the
// secret with XChaCha20-Poly1305. Stored blob: challenge (32 bytes) | sealed secret.
// Same scheme as the Windows Hello quick unlock of KeePassXC.
#include "backend_windows.h"

#include "monocypher.h"

#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>
#include <QtConcurrent>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Security.Credentials.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.Streams.h>

using namespace winrt;
using namespace winrt::Windows::Security::Credentials;
using namespace winrt::Windows::Security::Cryptography;
using namespace winrt::Windows::Storage::Streams;

namespace Biometrics {

namespace {

constexpr int ChallengeSize = 32;

// The Windows Hello dialog of a desktop application can open behind its window: bring it to the
// front once it exists (it may take a moment to appear).
void focusSecurityPrompt(int attempt = 0)
{
    QTimer::singleShot(attempt == 0 ? 300 : 500, [attempt] {
        HWND hwnd = ::FindWindowW(L"Credential Dialog Xaml Host", nullptr);
        if (hwnd)
            ::SetForegroundWindow(hwnd);
        else if (attempt < 6)
            focusSecurityPrompt(attempt + 1);
    });
}

QString message(const hresult_error &error)
{
    const hstring text = error.message();
    return QString::fromWCharArray(text.c_str(), int(text.size()));
}

// Opens the Windows Hello key (created at the first use), signs the challenge and hashes the
// signature into a key. Runs in a worker thread: .get() must not block the GUI (STA) thread.
Result::Status deriveKey(const std::wstring &name, const QByteArray &challenge, bool create,
                         Crypto::SecureBuffer *key, QString *error)
{
    try {
        KeyCredentialRetrievalResult retrieval{nullptr};
        if (create) {
            retrieval = KeyCredentialManager::RequestCreateAsync(name, KeyCredentialCreationOption::FailIfExists).get();
            if (retrieval.Status() == KeyCredentialStatus::CredentialAlreadyExists)
                retrieval = KeyCredentialManager::OpenAsync(name).get();
        } else {
            retrieval = KeyCredentialManager::OpenAsync(name).get();
        }
        switch (retrieval.Status()) {
        case KeyCredentialStatus::Success:
            break;
        case KeyCredentialStatus::UserCanceled:
            return Result::Cancelled;
        case KeyCredentialStatus::NotFound:
            // Key deleted (another Windows account, reinstallation of Windows Hello...).
            return create ? Result::Failed : Result::Invalidated;
        default:
            *error = QStringLiteral("Windows Hello n'a pas pu ouvrir la clé (état %1).").arg(int(retrieval.Status()));
            return Result::Failed;
        }

        const IBuffer data = CryptographicBuffer::CreateFromByteArray(
            array_view<uint8_t const>(reinterpret_cast<const uint8_t *>(challenge.constData()),
                                      uint32_t(challenge.size())));
        const KeyCredentialOperationResult signature = retrieval.Credential().RequestSignAsync(data).get();
        switch (signature.Status()) {
        case KeyCredentialStatus::Success:
            break;
        case KeyCredentialStatus::UserCanceled:
            return Result::Cancelled;
        default:
            *error = QStringLiteral("Windows Hello n'a pas pu signer (état %1).").arg(int(signature.Status()));
            return Result::Failed;
        }
        com_array<uint8_t> bytes;
        CryptographicBuffer::CopyToByteArray(signature.Result(), bytes);
        Crypto::SecureBuffer out(Crypto::KeySize);
        crypto_blake2b(out.data(), out.size(), bytes.data(), bytes.size());
        Crypto::wipe(bytes.data(), bytes.size());
        *key = std::move(out);
        return Result::Ok;
    } catch (const hresult_error &e) {
        *error = message(e);
        return Result::Failed;
    } catch (...) {
        *error = QStringLiteral("Erreur Windows Hello inconnue.");
        return Result::Failed;
    }
}

template<typename Work>
void runInWorker(QObject *context, Work work, Callback callback)
{
    auto *watcher = new QFutureWatcher<std::shared_ptr<Result>>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, callback] {
        const std::shared_ptr<Result> result = watcher->result();
        watcher->deleteLater();
        callback(result);
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

} // namespace

WindowsBackend::WindowsBackend(QObject *parent)
    : Backend(parent)
{
    refresh();
}

Availability WindowsBackend::availability() const
{
    return m_availability;
}

void WindowsBackend::refresh()
{
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const Availability next = watcher->result() ? Availability::Available : Availability::NoneEnrolled;
        watcher->deleteLater();
        if (next != m_availability) {
            m_availability = next;
            emit availabilityChanged();
        }
    });
    watcher->setFuture(QtConcurrent::run([] {
        try {
            // False when Windows Hello is not set up (no PIN, face or fingerprint).
            return KeyCredentialManager::IsSupportedAsync().get();
        } catch (...) {
            return false;
        }
    }));
}

QString WindowsBackend::methodName() const
{
    return QStringLiteral("Windows Hello");
}

void WindowsBackend::protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Prompt &,
                             Callback callback)
{
    focusSecurityPrompt();
    auto plain = std::make_shared<Crypto::SecureBuffer>(secret.clone());
    const std::wstring name = keyName.toStdWString();
    runInWorker(this, [plain, name] {
        auto r = std::make_shared<Result>();
        const QByteArray challenge = Crypto::randomBytes(ChallengeSize);
        Crypto::SecureBuffer key;
        r->status = deriveKey(name, challenge, true, &key, &r->message);
        if (r->status == Result::Ok)
            r->blob = challenge + Crypto::seal(key, plain->data(), plain->size());
        return r;
    }, std::move(callback));
}

void WindowsBackend::unprotect(const QString &keyName, const QByteArray &blob, const Prompt &, Callback callback)
{
    if (blob.size() <= ChallengeSize + Crypto::SealOverhead) {
        auto r = std::make_shared<Result>();
        r->status = Result::Invalidated;
        callback(r);
        return;
    }
    focusSecurityPrompt();
    const std::wstring name = keyName.toStdWString();
    runInWorker(this, [blob, name] {
        auto r = std::make_shared<Result>();
        Crypto::SecureBuffer key;
        r->status = deriveKey(name, blob.left(ChallengeSize), false, &key, &r->message);
        if (r->status == Result::Ok && !Crypto::open(key, blob.mid(ChallengeSize), {}, &r->secret)) {
            // Another key with the same name (Windows Hello was reset): the blob is lost.
            r->status = Result::Invalidated;
        }
        return r;
    }, std::move(callback));
}

void WindowsBackend::forget(const QString &keyName)
{
    const std::wstring name = keyName.toStdWString();
    (void)QtConcurrent::run([name] {
        try {
            KeyCredentialManager::DeleteAsync(name).get();
        } catch (...) {
            // Already gone.
        }
    });
}

} // namespace Biometrics
