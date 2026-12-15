// Android back end: fr.passkeep.app.BiometricHelper (packaging/android/src) does the Keystore and
// BiometricPrompt work; its results come back through a native method.
#include "backend_android.h"

#include <QCoreApplication>
#include <QHash>
#include <QJniEnvironment>
#include <QJniObject>
#include <QPointer>
#include <QtCore/qcoreapplication_platform.h>

namespace Biometrics {

namespace {

constexpr char HelperClass[] = "fr/passkeep/app/BiometricHelper";

QPointer<AndroidBackend> g_backend;

QByteArray toByteArray(JNIEnv *env, jbyteArray array)
{
    if (!array)
        return {};
    const jsize size = env->GetArrayLength(array);
    QByteArray out(size, Qt::Uninitialized);
    env->GetByteArrayRegion(array, 0, size, reinterpret_cast<jbyte *>(out.data()));
    return out;
}

// Called by BiometricHelper on the Android main thread.
void JNICALL onResult(JNIEnv *env, jclass, jlong request, jint status, jbyteArray data, jstring message)
{
    QByteArray bytes = toByteArray(env, data);
    QString text;
    if (message) {
        const char *chars = env->GetStringUTFChars(message, nullptr);
        text = QString::fromUtf8(chars);
        env->ReleaseStringUTFChars(message, chars);
    }
    QPointer<AndroidBackend> backend = g_backend;
    if (!backend) {
        Crypto::wipe(bytes);
        return;
    }
    QMetaObject::invokeMethod(backend, [backend, request, status, bytes, text]() mutable {
        if (backend)
            backend->deliver(qint64(request), int(status), bytes, text);
        Crypto::wipe(bytes);
    }, Qt::QueuedConnection);
}

jbyteArray newByteArray(JNIEnv *env, const uint8_t *data, std::size_t size)
{
    jbyteArray array = env->NewByteArray(jsize(size));
    if (array && size)
        env->SetByteArrayRegion(array, 0, jsize(size), reinterpret_cast<const jbyte *>(data));
    return array;
}

} // namespace

AndroidBackend::AndroidBackend(QObject *parent)
    : Backend(parent)
{
    g_backend = this;
    static bool registered = false;
    if (!registered) {
        const JNINativeMethod methods[] = {
            {const_cast<char *>("onResult"), const_cast<char *>("(JI[BLjava/lang/String;)V"),
             reinterpret_cast<void *>(onResult)},
        };
        // The helper must be in the package with both entry points, or no request could ever
        // complete: then the feature is reported as unsupported.
        QJniEnvironment env;
        jclass helper = env.findClass(HelperClass);
        const char *signature =
            "(Landroid/content/Context;JLjava/lang/String;[BLjava/lang/String;Ljava/lang/String;Ljava/lang/String;)V";
        registered = helper && env.findStaticMethod(helper, "encrypt", signature)
                     && env.findStaticMethod(helper, "decrypt", signature)
                     && env.registerNativeMethods(HelperClass, methods, 1);
        if (!registered)
            qWarning("Passkeep: BiometricHelper not found, biometric unlock disabled");
    }
    m_registered = registered;
    refresh();
}

AndroidBackend::~AndroidBackend()
{
    if (g_backend == this)
        g_backend = nullptr;
}

Availability AndroidBackend::availability() const
{
    return m_availability;
}

void AndroidBackend::refresh()
{
    Availability next = Availability::Unsupported;
    if (m_registered) {
        const QJniObject context = QNativeInterface::QAndroidApplication::context();
        const jint code = QJniObject::callStaticMethod<jint>(
            HelperClass, "availability", "(Landroid/content/Context;)I", context.object());
        next = (code >= 0 && code <= 3) ? Availability(code) : Availability::NotReady;
    }
    if (next != m_availability) {
        m_availability = next;
        emit availabilityChanged();
    }
}

QString AndroidBackend::methodName() const
{
    return QStringLiteral("l'empreinte digitale");
}

void AndroidBackend::start(const char *method, bool protecting, const QString &keyName, const uint8_t *data,
                           std::size_t size, const Prompt &prompt, Callback callback)
{
    if (!m_registered) {
        auto r = std::make_shared<Result>();
        r->status = Result::Unavailable;
        callback(r);
        return;
    }
    const qint64 request = ++m_lastRequest;
    m_pending.insert(request, std::move(callback));
    if (protecting)
        m_protecting.insert(request);

    QJniEnvironment env;
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const QJniObject alias = QJniObject::fromString(keyName);
    const QJniObject title = QJniObject::fromString(prompt.title);
    const QJniObject subtitle = QJniObject::fromString(prompt.subtitle);
    const QJniObject cancel = QJniObject::fromString(prompt.cancel);
    jbyteArray bytes = newByteArray(env.jniEnv(), data, size);
    QJniObject::callStaticMethod<void>(
        HelperClass, method,
        "(Landroid/content/Context;JLjava/lang/String;[BLjava/lang/String;Ljava/lang/String;Ljava/lang/String;)V",
        context.object(), jlong(request), alias.object<jstring>(), bytes,
        title.object<jstring>(), subtitle.object<jstring>(), cancel.object<jstring>());
    if (bytes)
        env->DeleteLocalRef(bytes);
}

void AndroidBackend::protect(const QString &keyName, const Crypto::SecureBuffer &secret, const Prompt &prompt,
                             Callback callback)
{
    start("encrypt", true, keyName, secret.data(), secret.size(), prompt, std::move(callback));
}

void AndroidBackend::unprotect(const QString &keyName, const QByteArray &blob, const Prompt &prompt,
                               Callback callback)
{
    start("decrypt", false, keyName, reinterpret_cast<const uint8_t *>(blob.constData()), std::size_t(blob.size()),
          prompt, std::move(callback));
}

void AndroidBackend::forget(const QString &keyName)
{
    if (!m_registered)
        return;
    const QJniObject alias = QJniObject::fromString(keyName);
    QJniObject::callStaticMethod<void>(HelperClass, "deleteKey", "(Ljava/lang/String;)V", alias.object<jstring>());
}

void AndroidBackend::deliver(qint64 request, int status, const QByteArray &data, const QString &message)
{
    Callback callback = m_pending.take(request);
    if (!callback)
        return;
    auto r = std::make_shared<Result>();
    r->status = (status >= Result::Ok && status <= Result::Unavailable) ? Result::Status(status) : Result::Failed;
    r->message = message;
    if (r->status == Result::Ok) {
        // encrypt returns the blob to store, decrypt the secret.
        if (m_protecting.remove(request))
            r->blob = data;
        else
            r->secret = Crypto::SecureBuffer(data.constData(), std::size_t(data.size()));
    }
    m_protecting.remove(request);
    callback(r);
}

} // namespace Biometrics
