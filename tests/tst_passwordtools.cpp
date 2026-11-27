#include "passwordtools.h"

#include <QSet>
#include <QTest>

namespace {

int countIf(const QString &s, bool (*pred)(QChar))
{
    int n = 0;
    for (const QChar c : s)
        n += pred(c) ? 1 : 0;
    return n;
}

bool isLowerAscii(QChar c) { return c >= QLatin1Char('a') && c <= QLatin1Char('z'); }
bool isUpperAscii(QChar c) { return c >= QLatin1Char('A') && c <= QLatin1Char('Z'); }
bool isDigitAscii(QChar c) { return c >= QLatin1Char('0') && c <= QLatin1Char('9'); }
bool isSymbol(QChar c) { return !c.isLetterOrNumber(); }

} // namespace

class TestPasswordTools : public QObject
{
    Q_OBJECT

private slots:
    void respectsConstraints()
    {
        for (int length : {4, 8, 20, 64, 128}) {
            GeneratorOptions o;
            o.length = length;
            o.minDigits = length >= 8 ? 3 : 1;
            o.minSymbols = length >= 8 ? 2 : 1;
            for (int i = 0; i < 200; ++i) {
                const QString p = PasswordTools::generate(o);
                QCOMPARE(p.size(), length);
                QVERIFY(countIf(p, isLowerAscii) >= 1);
                QVERIFY(countIf(p, isUpperAscii) >= 1);
                QVERIFY(countIf(p, isDigitAscii) >= o.minDigits);
                QVERIFY(countIf(p, isSymbol) >= o.minSymbols);
                for (const QChar c : p)
                    QVERIFY(isLowerAscii(c) || isUpperAscii(c) || isDigitAscii(c) || o.symbolSet.contains(c));
            }
        }
    }

    void classesCanBeDisabled()
    {
        GeneratorOptions o;
        o.upper = false;
        o.symbols = false;
        o.length = 30;
        for (int i = 0; i < 100; ++i) {
            const QString p = PasswordTools::generate(o);
            QCOMPARE(countIf(p, isUpperAscii), 0);
            QCOMPARE(countIf(p, isSymbol), 0);
        }
        GeneratorOptions digitsOnly;
        digitsOnly.lower = digitsOnly.upper = digitsOnly.symbols = false;
        digitsOnly.length = 6;
        QCOMPARE(countIf(PasswordTools::generate(digitsOnly), isDigitAscii), 6);
    }

    void exclusions()
    {
        GeneratorOptions o;
        o.length = 128;
        o.excludeAmbiguous = true;
        o.excluded = QStringLiteral("abc#");
        const QString banned = GeneratorOptions::ambiguousCharacters() + o.excluded;
        for (int i = 0; i < 50; ++i) {
            const QString p = PasswordTools::generate(o);
            for (const QChar c : banned)
                QVERIFY2(!p.contains(c), qPrintable(p));
        }
    }

    void impossibleOptions()
    {
        QString error;
        GeneratorOptions o;
        o.length = 4;
        o.minDigits = 3;
        o.minSymbols = 3;
        QVERIFY(PasswordTools::generate(o, &error).isEmpty());
        QVERIFY(!error.isEmpty());

        GeneratorOptions none;
        none.lower = none.upper = none.digits = none.symbols = false;
        QVERIFY(PasswordTools::generate(none, &error).isEmpty());

        GeneratorOptions empty;
        empty.lower = empty.upper = empty.symbols = false;
        empty.excluded = QStringLiteral("0123456789");
        QVERIFY(PasswordTools::generate(empty, &error).isEmpty());
        QCOMPARE(PasswordTools::generatedEntropy(empty), 0.0);
    }

    void entropy()
    {
        GeneratorOptions o;   // 26 + 26 + 10 + 27 symbols = 89 characters
        o.length = 20;
        QVERIFY(qAbs(PasswordTools::generatedEntropy(o) - 20 * std::log2(89.0)) < 0.01);
    }

    void uniformIsUnbiased()
    {
        // Chi-square test on 10 values: 27.9 is the 99.9 % threshold for 9 degrees of freedom.
        const int n = 100000;
        int counts[10] = {};
        for (int i = 0; i < n; ++i)
            ++counts[PasswordTools::uniform(10)];
        double chi2 = 0;
        for (int c : counts)
            chi2 += (c - n / 10.0) * (c - n / 10.0) / (n / 10.0);
        QVERIFY2(chi2 < 27.9, qPrintable(QString::number(chi2)));
    }

    void passwordsAreDifferent()
    {
        GeneratorOptions o;
        QSet<QString> seen;
        for (int i = 0; i < 1000; ++i)
            seen.insert(PasswordTools::generate(o));
        QCOMPARE(seen.size(), 1000);
    }

    void strength_data()
    {
        QTest::addColumn<QString>("password");
        QTest::addColumn<int>("maxScore");
        QTest::addColumn<int>("minScore");
        QTest::newRow("empty") << QString() << 0 << 0;
        QTest::newRow("123456") << QStringLiteral("123456") << 0 << 0;
        QTest::newRow("azerty") << QStringLiteral("azerty") << 0 << 0;
        QTest::newRow("motdepasse") << QStringLiteral("motdepasse") << 0 << 0;
        QTest::newRow("Soleil2024!") << QStringLiteral("Soleil2024!") << 0 << 0;
        QTest::newRow("P@ssw0rd") << QStringLiteral("P@ssw0rd") << 0 << 0;
        QTest::newRow("aaaaaaaaaaaa") << QStringLiteral("aaaaaaaaaaaa") << 0 << 0;
        QTest::newRow("abcdefghijkl") << QStringLiteral("abcdefghijkl") << 1 << 0;
        QTest::newRow("short") << QStringLiteral("x7#Lq") << 1 << 0;
        QTest::newRow("random 12") << QStringLiteral("q7#Lm2!vX9pR") << 4 << 3;
        QTest::newRow("random 20") << QStringLiteral("?5B1=^dihg#fJTw%Bd#c") << 4 << 4;
        QTest::newRow("passphrase") << QStringLiteral("radio cheval agrafe 42") << 4 << 3;
    }

    void strength()
    {
        QFETCH(QString, password);
        QFETCH(int, maxScore);
        QFETCH(int, minScore);
        const int score = PasswordTools::evaluate(password).score;
        QVERIFY2(score <= maxScore && score >= minScore, qPrintable(QString::number(score)));
    }
};

QTEST_GUILESS_MAIN(TestPasswordTools)
#include "tst_passwordtools.moc"
