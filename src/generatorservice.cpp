#include "generatorservice.h"

#include "appsettings.h"
#include "passwordtools.h"

GeneratorService::GeneratorService(AppSettings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
{
    connect(m_settings, &AppSettings::changed, this, &GeneratorService::optionsChanged);
}

double GeneratorService::entropy() const
{
    return PasswordTools::generatedEntropy(m_settings->generatorOptions());
}

QString GeneratorService::error() const
{
    QString message;
    PasswordTools::generate(m_settings->generatorOptions(), &message);
    return message;
}

QString GeneratorService::ambiguousCharacters() const
{
    return GeneratorOptions::ambiguousCharacters();
}

QString GeneratorService::defaultSymbols() const
{
    return GeneratorOptions::defaultSymbols();
}

int GeneratorService::minLength() const
{
    return GeneratorOptions::MinLength;
}

int GeneratorService::maxLength() const
{
    return GeneratorOptions::MaxLength;
}

QString GeneratorService::generate() const
{
    return PasswordTools::generate(m_settings->generatorOptions());
}

QVariantMap GeneratorService::strength(const QString &password) const
{
    const PasswordTools::Strength s = PasswordTools::evaluate(password);
    return {
        {QStringLiteral("score"), s.score},
        {QStringLiteral("bits"), s.bits},
        {QStringLiteral("label"), PasswordTools::scoreLabel(s.score)},
        {QStringLiteral("common"), s.common},
    };
}

QString GeneratorService::scoreLabel(int score) const
{
    return PasswordTools::scoreLabel(score);
}

int GeneratorService::scoreForBits(double bits) const
{
    return PasswordTools::scoreForBits(bits);
}
