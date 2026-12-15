#include "appsettings.h"

#include "crypto.h"

AppSettings::AppSettings(const QString &file, QObject *parent)
    : QObject(parent)
    , m_settings(file, QSettings::IniFormat)
{
}

QVariant AppSettings::get(const char *key, const QVariant &fallback) const
{
    return m_settings.value(QLatin1String(key), fallback);
}

void AppSettings::set(const char *key, const QVariant &value)
{
    if (m_settings.value(QLatin1String(key)) == value)
        return;
    m_settings.setValue(QLatin1String(key), value);
    m_settings.sync();
    emit changed();
}

int AppSettings::autoLockMinutes() const { return qBound(0, get("security/autoLockMinutes", 5).toInt(), 240); }
void AppSettings::setAutoLockMinutes(int minutes) { set("security/autoLockMinutes", qBound(0, minutes, 240)); }
int AppSettings::clipboardSeconds() const { return qBound(0, get("security/clipboardSeconds", 30).toInt(), 600); }
void AppSettings::setClipboardSeconds(int seconds) { set("security/clipboardSeconds", qBound(0, seconds, 600)); }
bool AppSettings::lockOnHide() const { return get("security/lockOnHide", false).toBool(); }
void AppSettings::setLockOnHide(bool on) { set("security/lockOnHide", on); }
int AppSettings::theme() const { return qBound(0, get("appearance/theme", 0).toInt(), 2); }
void AppSettings::setTheme(int theme) { set("appearance/theme", qBound(0, theme, 2)); }
int AppSettings::unlockMethod() const { return qBound(0, get("security/unlockMethod", 0).toInt(), 1); }
void AppSettings::setUnlockMethod(int method) { set("security/unlockMethod", qBound(0, method, 1)); }

QString AppSettings::syncDeviceId()
{
    QString id = get("sync/deviceId", QString()).toString();
    if (QByteArray::fromHex(id.toLatin1()).size() != 16) {
        id = QString::fromLatin1(Crypto::randomBytes(16).toHex());
        set("sync/deviceId", id);
    }
    return id;
}
QString AppSettings::syncDeviceName() const { return get("sync/deviceName", QString()).toString(); }
void AppSettings::setSyncDeviceName(const QString &name) { set("sync/deviceName", name.trimmed().left(40)); }

int AppSettings::genLength() const
{
    return qBound(GeneratorOptions::MinLength, get("generator/length", 20).toInt(), GeneratorOptions::MaxLength);
}
void AppSettings::setGenLength(int v)
{
    set("generator/length", qBound(GeneratorOptions::MinLength, v, GeneratorOptions::MaxLength));
}
bool AppSettings::genLower() const { return get("generator/lower", true).toBool(); }
void AppSettings::setGenLower(bool v) { set("generator/lower", v); }
bool AppSettings::genUpper() const { return get("generator/upper", true).toBool(); }
void AppSettings::setGenUpper(bool v) { set("generator/upper", v); }
bool AppSettings::genDigits() const { return get("generator/digits", true).toBool(); }
void AppSettings::setGenDigits(bool v) { set("generator/digits", v); }
bool AppSettings::genSymbols() const { return get("generator/symbols", true).toBool(); }
void AppSettings::setGenSymbols(bool v) { set("generator/symbols", v); }
int AppSettings::genMinDigits() const { return qBound(1, get("generator/minDigits", 1).toInt(), 32); }
void AppSettings::setGenMinDigits(int v) { set("generator/minDigits", qBound(1, v, 32)); }
int AppSettings::genMinSymbols() const { return qBound(1, get("generator/minSymbols", 1).toInt(), 32); }
void AppSettings::setGenMinSymbols(int v) { set("generator/minSymbols", qBound(1, v, 32)); }
bool AppSettings::genExcludeAmbiguous() const { return get("generator/excludeAmbiguous", false).toBool(); }
void AppSettings::setGenExcludeAmbiguous(bool v) { set("generator/excludeAmbiguous", v); }
QString AppSettings::genSymbolSet() const
{
    const QString s = get("generator/symbolSet", GeneratorOptions::defaultSymbols()).toString();
    return s.isEmpty() ? GeneratorOptions::defaultSymbols() : s;
}
void AppSettings::setGenSymbolSet(const QString &v) { set("generator/symbolSet", v); }
QString AppSettings::genExcluded() const { return get("generator/excluded", QString()).toString(); }
void AppSettings::setGenExcluded(const QString &v) { set("generator/excluded", v); }

GeneratorOptions AppSettings::generatorOptions() const
{
    GeneratorOptions o;
    o.length = genLength();
    o.lower = genLower();
    o.upper = genUpper();
    o.digits = genDigits();
    o.symbols = genSymbols();
    o.minDigits = genMinDigits();
    o.minSymbols = genMinSymbols();
    o.excludeAmbiguous = genExcludeAmbiguous();
    o.symbolSet = genSymbolSet();
    o.excluded = genExcluded();
    return o;
}

void AppSettings::resetGenerator()
{
    m_settings.remove(QStringLiteral("generator"));
    m_settings.sync();
    emit changed();
}
