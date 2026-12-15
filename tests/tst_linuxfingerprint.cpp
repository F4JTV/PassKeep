// Linux fingerprint back end against mock_fprintd.py (tests/linux/run_fprintd_mock_tests.sh).
// Skipped when run on its own: it needs the private bus set up by that script.
#include "biometrics/backend_linux.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QSignalSpy>
#include <QTest>

using namespace Biometrics;

namespace {

const QString Service = QStringLiteral("net.reactivated.Fprint");
const QString Manager = QStringLiteral("/net/reactivated/Fprint/Manager");
const QString MockInterface = QStringLiteral("net.reactivated.Fprint.Mock");

QDBusMessage mock(const QString &method, const QVariantList &arguments = {})
{
    QDBusMessage message = QDBusMessage::createMethodCall(Service, Manager, MockInterface, method);
    message.setArguments(arguments);
    return QDBusConnection::systemBus().call(message);
}

// Device methods called since the last call; waits for the asynchronous ones (VerifyStop,
// Release) sent after the result.
QStringList calls()
{
    QTest::qWait(150);
    return mock(QStringLiteral("GetCalls")).arguments().value(0).toStringList();
}

Crypto::SecureBuffer secret()
{
    return Crypto::SecureBuffer("0123456789abcdef0123456789abcdef", 32);
}

std::shared_ptr<Result> waitFor(std::shared_ptr<Result> *slot)
{
    for (int i = 0; i < 300 && !*slot; ++i)
        QTest::qWait(20);
    return *slot;
}

} // namespace

class TestLinuxFingerprint : public QObject
{
    Q_OBJECT

    const QString m_key = QStringLiteral("test-%1").arg(QCoreApplication::applicationPid());

    static void waitAvailable(LinuxBackend &backend, Availability expected)
    {
        QTRY_COMPARE_WITH_TIMEOUT(int(backend.availability()), int(expected), 5000);
        calls();   // forget the calls of the availability check
    }

    std::shared_ptr<Result> protect(LinuxBackend &backend, bool verify)
    {
        std::shared_ptr<Result> result;
        Prompt prompt;
        prompt.verify = verify;
        backend.protect(m_key, secret(), prompt, [&result](std::shared_ptr<Result> r) { result = r; });
        return waitFor(&result);
    }

    std::shared_ptr<Result> unprotect(LinuxBackend &backend, const QByteArray &blob)
    {
        std::shared_ptr<Result> result;
        backend.unprotect(m_key, blob, Prompt(), [&result](std::shared_ptr<Result> r) { result = r; });
        return waitFor(&result);
    }

private slots:
    void init()
    {
        const QByteArray mode = qgetenv("PASSKEEP_FPRINTD_MOCK");
        const bool absentTest = QByteArray(QTest::currentTestFunction()) == "absentService";
        if (absentTest ? mode != "absent" : mode != "1")
            QSKIP("needs tests/linux/run_fprintd_mock_tests.sh");
        if (!absentTest) {
            mock(QStringLiteral("SetEnrolled"), {true});
            mock(QStringLiteral("SetScript"), {QStringList{QStringLiteral("verify-match")}});
            calls();
        }
    }

    void cleanup()
    {
        KernelKeyring::remove(QStringLiteral("passkeep:") + m_key);
    }

    void absentService()
    {
        LinuxBackend backend;
        // NotReady is also the state before the first answer: wait for the reason.
        QTRY_VERIFY_WITH_TIMEOUT(!backend.unavailableReason().isEmpty(), 5000);
        QCOMPARE(int(backend.availability()), int(Availability::NotReady));
        QVERIFY2(backend.unavailableReason().contains(QStringLiteral("fprintd")), qPrintable(backend.unavailableReason()));
    }

    void available()
    {
        LinuxBackend backend;
        waitAvailable(backend, Availability::Available);
        QVERIFY(backend.sessionBound());
        QVERIFY(!backend.hasSessionKey(m_key));
    }

    void noEnrolledFinger()
    {
        mock(QStringLiteral("SetEnrolled"), {false});
        LinuxBackend backend;
        waitAvailable(backend, Availability::NoneEnrolled);
        QVERIFY(backend.unavailableReason().contains(QStringLiteral("fprintd-enroll")));
    }

    void protectThenUnprotect()
    {
        LinuxBackend backend;
        waitAvailable(backend, Availability::Available);
        QSignalSpy prompts(&backend, &Backend::promptChanged);

        auto r = protect(backend, true);
        QVERIFY(r);
        QCOMPARE(int(r->status), int(Result::Ok));
        QVERIFY(!r->blob.isEmpty());
        QVERIFY(!r->blob.contains("0123456789abcdef"));
        QVERIFY(backend.hasSessionKey(m_key));
        const QStringList first = calls();
        QVERIFY2(first == (QStringList{QStringLiteral("Claim"), QStringLiteral("VerifyStart"),
                                       QStringLiteral("VerifyStop"), QStringLiteral("Release")}),
                 qPrintable(first.join(QLatin1Char(' '))));
        // Prompt opened with an instruction, then closed.
        QVERIFY(prompts.count() >= 2);
        QVERIFY(prompts.first().at(0).toBool());
        QVERIFY(!prompts.last().at(0).toBool());

        // One wrong finger, then the right one.
        mock(QStringLiteral("SetScript"), {QStringList{QStringLiteral("verify-no-match"), QStringLiteral("verify-match")}});
        prompts.clear();
        auto opened = unprotect(backend, r->blob);
        QVERIFY(opened);
        QCOMPARE(int(opened->status), int(Result::Ok));
        QCOMPARE(QByteArray(reinterpret_cast<const char *>(opened->secret.data()), int(opened->secret.size())),
                 QByteArray("0123456789abcdef0123456789abcdef"));
        bool retryShown = false;
        for (const auto &args : prompts)
            retryShown = retryShown || args.at(1).toString().contains(QStringLiteral("non reconnue"));
        QVERIFY(retryShown);
        const QStringList second = calls();
        QVERIFY2(second == (QStringList{QStringLiteral("Claim"), QStringLiteral("VerifyStart"), QStringLiteral("VerifyStop"),
                                        QStringLiteral("VerifyStart"), QStringLiteral("VerifyStop"), QStringLiteral("Release")}),
                 qPrintable(second.join(QLatin1Char(' '))));
    }

    void threeWrongFingers()
    {
        LinuxBackend backend;
        waitAvailable(backend, Availability::Available);
        auto r = protect(backend, true);
        QCOMPARE(int(r->status), int(Result::Ok));
        mock(QStringLiteral("SetScript"), {QStringList{QStringLiteral("verify-no-match"), QStringLiteral("verify-no-match"),
                                                       QStringLiteral("verify-no-match")}});
        auto opened = unprotect(backend, r->blob);
        QCOMPARE(int(opened->status), int(Result::Failed));
        QVERIFY(opened->secret.isEmpty());
        QVERIFY(calls().endsWith(QStringLiteral("Release")));
    }

    void retryStatusKeepsWaiting()
    {
        LinuxBackend backend;
        waitAvailable(backend, Availability::Available);
        QSignalSpy prompts(&backend, &Backend::promptChanged);
        mock(QStringLiteral("SetScript"), {QStringList{QStringLiteral("verify-retry-scan"), QStringLiteral("verify-match")}});
        auto r = protect(backend, true);
        QCOMPARE(int(r->status), int(Result::Ok));
        bool hint = false;
        for (const auto &args : prompts)
            hint = hint || args.at(1).toString().contains(QStringLiteral("Lecture incomplète"));
        QVERIFY(hint);
    }

    void cancelWhileWaiting()
    {
        LinuxBackend backend;
        waitAvailable(backend, Availability::Available);
        mock(QStringLiteral("SetScript"), {QStringList()});   // the finger never comes
        std::shared_ptr<Result> result;
        backend.protect(m_key, secret(), Prompt(), [&result](std::shared_ptr<Result> r) { result = r; });
        QTest::qWait(300);
        QVERIFY(!result);
        backend.cancel();
        QVERIFY(waitFor(&result));
        QCOMPARE(int(result->status), int(Result::Cancelled));
        QVERIFY(!backend.hasSessionKey(m_key));
        const QStringList log = calls();
        QVERIFY2(log == (QStringList{QStringLiteral("Claim"), QStringLiteral("VerifyStart"),
                                     QStringLiteral("VerifyStop"), QStringLiteral("Release")}),
                 qPrintable(log.join(QLatin1Char(' '))));
    }

    void silentProtectAfterMasterPassword()
    {
        LinuxBackend backend;
        waitAvailable(backend, Availability::Available);
        auto r = protect(backend, false);
        QCOMPARE(int(r->status), int(Result::Ok));
        QVERIFY(backend.hasSessionKey(m_key));
        const QStringList log = calls();
        QVERIFY2(log.isEmpty(), qPrintable(log.join(QLatin1Char(' '))));   // the reader was not used
    }

    void newSessionAndForget()
    {
        LinuxBackend backend;
        waitAvailable(backend, Availability::Available);
        auto r = protect(backend, false);
        QCOMPARE(int(r->status), int(Result::Ok));
        // A new blob replaces the session key: the old blob no longer opens.
        auto newer = protect(backend, false);
        auto stale = unprotect(backend, r->blob);
        QCOMPARE(int(stale->status), int(Result::Invalidated));
        // End of session (or forget): no key, the reader is not even used.
        backend.forget(m_key);
        QVERIFY(!backend.hasSessionKey(m_key));
        calls();
        auto gone = unprotect(backend, newer->blob);
        QCOMPARE(int(gone->status), int(Result::Unavailable));
        QVERIFY(calls().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLinuxFingerprint)
#include "tst_linuxfingerprint.moc"
