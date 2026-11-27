// Password generator and strength meter for the interface; the options are the preferences.
#pragma once

#include <QObject>
#include <QVariantMap>

class AppSettings;

class GeneratorService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(double entropy READ entropy NOTIFY optionsChanged)
    Q_PROPERTY(QString error READ error NOTIFY optionsChanged)
    Q_PROPERTY(QString ambiguousCharacters READ ambiguousCharacters CONSTANT)
    Q_PROPERTY(QString defaultSymbols READ defaultSymbols CONSTANT)
    Q_PROPERTY(int minLength READ minLength CONSTANT)
    Q_PROPERTY(int maxLength READ maxLength CONSTANT)

public:
    explicit GeneratorService(AppSettings *settings, QObject *parent = nullptr);

    double entropy() const;
    QString error() const;
    QString ambiguousCharacters() const;
    QString defaultSymbols() const;
    int minLength() const;
    int maxLength() const;

    // New password with the current options, or "" (see error).
    Q_INVOKABLE QString generate() const;
    // {score: 0-4, bits, label, common}
    Q_INVOKABLE QVariantMap strength(const QString &password) const;
    Q_INVOKABLE QString scoreLabel(int score) const;
    Q_INVOKABLE int scoreForBits(double bits) const;

signals:
    void optionsChanged();

private:
    AppSettings *m_settings;
};
