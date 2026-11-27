// Password generation under constraints, and strength estimation.
#pragma once

#include <QString>

struct GeneratorOptions
{
    int length = 20;
    bool lower = true;
    bool upper = true;
    bool digits = true;
    bool symbols = true;
    int minDigits = 1;        // used when digits is set
    int minSymbols = 1;       // used when symbols is set
    bool excludeAmbiguous = false;
    QString symbolSet = defaultSymbols();
    QString excluded;         // characters never used

    static constexpr int MinLength = 4;
    static constexpr int MaxLength = 128;
    static QString defaultSymbols();
    static QString ambiguousCharacters();
};

namespace PasswordTools {

// Generates a password with the OS random generator, or returns an empty string and sets *error
// if the options cannot be satisfied.
QString generate(const GeneratorOptions &options, QString *error = nullptr);

// Entropy of a password drawn with these options, in bits (0 if impossible).
double generatedEntropy(const GeneratorOptions &options);

// Uniform integer in [0, bound), without modulo bias.
quint32 uniform(quint32 bound);

struct Strength
{
    int score = 0;    // 0 very weak .. 4 very strong
    double bits = 0;  // estimated entropy
    bool common = false;
};

// Heuristic estimate: character pool and length, minus repetitions, sequences, keyboard rows and
// common passwords (English and French lists).
Strength evaluate(const QString &password);
int scoreForBits(double bits);
QString scoreLabel(int score);   // French labels shown in the interface

} // namespace PasswordTools
