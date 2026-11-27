#include "passwordtools.h"

#include <QRandomGenerator>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <cmath>
#include <limits>

QString GeneratorOptions::defaultSymbols()
{
    return QStringLiteral("!#$%&()*+,-./:;<=>?@[]^_{}~");
}

QString GeneratorOptions::ambiguousCharacters()
{
    // Characters easily confused when read or typed by hand.
    return QStringLiteral("Il1|O0o`'\"");
}

namespace PasswordTools {

namespace {

const QString kLower = QStringLiteral("abcdefghijklmnopqrstuvwxyz");
const QString kUpper = QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
const QString kDigits = QStringLiteral("0123456789");

// Keeps each character once, in order, without excluded ones.
QString cleanSet(const QString &chars, const QString &excluded)
{
    QString out;
    for (const QChar c : chars) {
        if (c.isSpace() || excluded.contains(c) || out.contains(c))
            continue;
        out.append(c);
    }
    return out;
}

struct CharClass
{
    QString chars;
    int minimum = 0;
};

QVector<CharClass> classesFor(const GeneratorOptions &o)
{
    QString excluded = o.excluded;
    if (o.excludeAmbiguous)
        excluded += GeneratorOptions::ambiguousCharacters();
    QVector<CharClass> classes;
    if (o.lower)
        classes.append({cleanSet(kLower, excluded), 1});
    if (o.upper)
        classes.append({cleanSet(kUpper, excluded), 1});
    if (o.digits)
        classes.append({cleanSet(kDigits, excluded), qMax(1, o.minDigits)});
    if (o.symbols) {
        // Letters and digits typed in the symbol field stay in their own classes.
        QString symbols;
        for (const QChar c : cleanSet(o.symbolSet, excluded)) {
            if (!c.isLetterOrNumber())
                symbols.append(c);
        }
        classes.append({symbols, qMax(1, o.minSymbols)});
    }
    return classes;
}

bool validate(const GeneratorOptions &o, const QVector<CharClass> &classes, QString *error)
{
    auto fail = [error](const QString &message) {
        if (error)
            *error = message;
        return false;
    };
    if (o.length < GeneratorOptions::MinLength || o.length > GeneratorOptions::MaxLength)
        return fail(QStringLiteral("La longueur doit être comprise entre %1 et %2 caractères.")
                        .arg(GeneratorOptions::MinLength).arg(GeneratorOptions::MaxLength));
    if (classes.isEmpty())
        return fail(QStringLiteral("Choisissez au moins un type de caractères."));
    int required = 0;
    for (const CharClass &c : classes) {
        if (c.chars.isEmpty())
            return fail(QStringLiteral("Un des types de caractères choisis n'a plus aucun caractère disponible."));
        required += c.minimum;
    }
    if (required > o.length)
        return fail(QStringLiteral("Trop de caractères imposés (%1) pour une longueur de %2.").arg(required).arg(o.length));
    return true;
}

} // namespace

quint32 uniform(quint32 bound)
{
    Q_ASSERT(bound > 0);
    // Rejects the top values that would make some results more likely than others.
    const quint32 limit = std::numeric_limits<quint32>::max() - (std::numeric_limits<quint32>::max() % bound);
    QRandomGenerator *rng = QRandomGenerator::system();
    quint32 value;
    do {
        value = rng->generate();
    } while (value >= limit);
    return value % bound;
}

QString generate(const GeneratorOptions &options, QString *error)
{
    const QVector<CharClass> classes = classesFor(options);
    if (!validate(options, classes, error))
        return {};
    QString all;
    for (const CharClass &c : classes)
        all += c.chars;

    QString out;
    out.reserve(options.length);
    for (const CharClass &c : classes) {
        for (int i = 0; i < c.minimum; ++i)
            out.append(c.chars.at(int(uniform(quint32(c.chars.size())))));
    }
    while (out.size() < options.length)
        out.append(all.at(int(uniform(quint32(all.size())))));
    // Fisher-Yates shuffle, so the imposed characters are not at the start.
    for (int i = int(out.size()) - 1; i > 0; --i) {
        const int j = int(uniform(quint32(i + 1)));
        const QChar t = out.at(i);
        out[i] = out.at(j);
        out[j] = t;
    }
    if (error)
        error->clear();
    return out;
}

double generatedEntropy(const GeneratorOptions &options)
{
    const QVector<CharClass> classes = classesFor(options);
    if (!validate(options, classes, nullptr))
        return 0;
    int pool = 0;
    for (const CharClass &c : classes)
        pool += int(c.chars.size());
    // Slight over-estimate: the imposed characters reduce the count a little.
    return options.length * std::log2(double(pool));
}

// --- Strength -----------------------------------------------------------------------------------

namespace {

// Most common passwords (public breach statistics), English and French, in lower case.
const QSet<QString> &commonPasswords()
{
    static const QSet<QString> set = [] {
        const QStringList list = QStringLiteral(
            "123456 123456789 12345678 12345 1234567 1234567890 1234 111111 000000 123123 654321 666666 "
            "121212 112233 123321 159753 147258 789456 987654321 7777777 1q2w3e4r 1q2w3e 1qaz2wsx zaq12wsx "
            "qwerty qwertyuiop qwerty123 asdfgh asdfghjkl zxcvbnm azerty azertyuiop azerty123 qsdfgh qsdfghjklm "
            "wxcvbn aqwzsx password password1 password123 passw0rd p@ssw0rd pass motdepasse motdepasse1 mdp "
            "secret admin administrator administrateur root toor login welcome bienvenue letmein changeme test "
            "test123 guest demo default iloveyou jetaime jesus loveme love amour monamour chouchou doudou loulou "
            "bebe cheri cherie maman papa famille soleil soleil1 bonjour coucou salut chocolat princess princesse "
            "dragon monkey master shadow superman batman football baseball soccer sunshine starwars trustno1 "
            "freedom whatever michael thomas nicolas julien camille marine alexandre olivier pierre "
            "marseille paris france toulouse lyon lille bordeaux nantes nice montpellier strasbourg "
            "olympique psg om arsenal liverpool chelsea pokemon minecraft fortnite naruto azerty1 qwerty1 "
            "abc123 abcdef abcd1234 a1b2c3 aaaaaa azertyui").split(QLatin1Char(' '), Qt::SkipEmptyParts);
        return QSet<QString>(list.cbegin(), list.cend());
    }();
    return set;
}

QString deLeet(const QString &text)
{
    QString out = text;
    for (QChar &c : out) {
        switch (c.unicode()) {
        case '0': c = QLatin1Char('o'); break;
        case '1': case '!': c = QLatin1Char('i'); break;
        case '3': c = QLatin1Char('e'); break;
        case '4': case '@': c = QLatin1Char('a'); break;
        case '5': case '$': c = QLatin1Char('s'); break;
        case '7': c = QLatin1Char('t'); break;
        default: break;
        }
    }
    return out;
}

bool isCommon(const QString &password)
{
    const QSet<QString> &set = commonPasswords();
    const QString lower = password.toLower();
    if (set.contains(lower))
        return true;
    // "Soleil2024!", "P@ssw0rd" or "azerty123" are still common passwords.
    QString core = lower;
    while (!core.isEmpty() && !core.at(core.size() - 1).isLetter())
        core.chop(1);
    while (!core.isEmpty() && !core.at(0).isLetter())
        core.remove(0, 1);
    if (core.size() >= 3 && (set.contains(core) || set.contains(deLeet(core))))
        return true;
    return set.contains(deLeet(lower));
}

const QStringList &keyboardRows()
{
    static const QStringList rows = {
        QStringLiteral("azertyuiop"), QStringLiteral("qsdfghjklm"), QStringLiteral("wxcvbn"),
        QStringLiteral("qwertyuiop"), QStringLiteral("asdfghjkl"), QStringLiteral("zxcvbnm"),
        QStringLiteral("1234567890"), QStringLiteral("azertyuiopqsdfghjklmwxcvbn")};
    return rows;
}

// True if a and b are neighbours on a keyboard row (either direction).
bool keyboardNeighbours(QChar a, QChar b)
{
    const QChar la = a.toLower(), lb = b.toLower();
    for (const QString &row : keyboardRows()) {
        const int i = int(row.indexOf(la));
        if (i < 0)
            continue;
        if ((i + 1 < row.size() && row.at(i + 1) == lb) || (i > 0 && row.at(i - 1) == lb))
            return true;
    }
    return false;
}

} // namespace

int scoreForBits(double bits)
{
    if (bits < 28)
        return 0;
    if (bits < 40)
        return 1;
    if (bits < 60)
        return 2;
    if (bits < 80)
        return 3;
    return 4;
}

QString scoreLabel(int score)
{
    switch (score) {
    case 0: return QStringLiteral("Très faible");
    case 1: return QStringLiteral("Faible");
    case 2: return QStringLiteral("Moyen");
    case 3: return QStringLiteral("Fort");
    default: return QStringLiteral("Très fort");
    }
}

Strength evaluate(const QString &password)
{
    Strength s;
    if (password.isEmpty())
        return s;
    bool lower = false, upper = false, digit = false, symbol = false, other = false;
    for (const QChar c : password) {
        if (c.unicode() < 128) {
            if (c.isLower())
                lower = true;
            else if (c.isUpper())
                upper = true;
            else if (c.isDigit())
                digit = true;
            else
                symbol = true;
        } else {
            other = true;
        }
    }
    int pool = 0;
    if (lower)
        pool += 26;
    if (upper)
        pool += 26;
    if (digit)
        pool += 10;
    if (symbol)
        pool += 33;
    if (other)
        pool += 100;

    // Effective length: a character that repeats, continues a sequence (abc, 321) or a keyboard
    // row (azer, qwer) adds little.
    double effective = 1;
    for (int i = 1; i < password.size(); ++i) {
        const QChar prev = password.at(i - 1), cur = password.at(i);
        const int delta = int(cur.toLower().unicode()) - int(prev.toLower().unicode());
        if (delta == 0)
            effective += 0.2;
        else if ((delta == 1 || delta == -1) && cur.isLetterOrNumber() && prev.isLetterOrNumber())
            effective += 0.35;
        else if (keyboardNeighbours(prev, cur))
            effective += 0.5;
        else
            effective += 1;
    }
    // Few distinct characters ("abababab"): cap the length at a multiple of them.
    QSet<QChar> distinct;
    for (const QChar c : password)
        distinct.insert(c);
    effective = qMin(effective, double(distinct.size()) * 2.5);

    s.bits = effective * std::log2(double(qMax(pool, 2)));
    s.common = isCommon(password);
    if (s.common)
        s.bits = qMin(s.bits, 10.0);
    s.score = scoreForBits(s.bits);
    if (password.size() < 8)
        s.score = qMin(s.score, 1);
    return s;
}

} // namespace PasswordTools
