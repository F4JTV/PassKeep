#include "csvio.h"

#include <QTest>

class TestCsv : public QObject
{
    Q_OBJECT

private slots:
    void parseQuotedFields()
    {
        const QString text = QStringLiteral("a,\"b,c\",\"d \"\"e\"\"\"\r\n\"line\nbreak\",,x\n\n");
        const QVector<QStringList> rows = Csv::parse(text);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0), (QStringList{QStringLiteral("a"), QStringLiteral("b,c"), QStringLiteral("d \"e\"")}));
        QCOMPARE(rows.at(1), (QStringList{QStringLiteral("line\nbreak"), QString(), QStringLiteral("x")}));
    }

    void detectDelimiter()
    {
        QCOMPARE(Csv::detectDelimiter(QStringLiteral("name,url,username,password")), QLatin1Char(','));
        QCOMPARE(Csv::detectDelimiter(QStringLiteral("nom;url;identifiant;mot de passe")), QLatin1Char(';'));
        QCOMPARE(Csv::detectDelimiter(QStringLiteral("\"a;b\",c,d")), QLatin1Char(','));
        QCOMPARE(Csv::detectDelimiter(QStringLiteral("a\tb\tc")), QLatin1Char('\t'));
    }

    void bitwarden()
    {
        const QByteArray data =
            "folder,favorite,type,name,notes,fields,reprompt,login_uri,login_username,login_password,login_totp\n"
            ",,login,Banque,\"Code\nclient\",,0,https://banque.example,jean@exemple.fr,p@ss,\n"
            ",,note,Note,texte,,0,,,,\n"
            ",1,login,Forum,,,0,https://forum.example,pseudo42,pw2,\n";
        const Csv::ImportResult r = Csv::importEntries(data);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(r.format, QStringLiteral("Bitwarden"));
        QCOMPARE(r.entries.size(), 2);
        QCOMPARE(r.skipped, 1);
        QCOMPARE(r.entries.at(0).service, QStringLiteral("Banque"));
        QCOMPARE(r.entries.at(0).identifier, QStringLiteral("jean@exemple.fr"));
        QCOMPARE(r.entries.at(0).identifierType, IdentifierType::Email);
        QCOMPARE(r.entries.at(0).password, QStringLiteral("p@ss"));
        QCOMPARE(r.entries.at(0).notes, QStringLiteral("Code\nclient"));
        QCOMPARE(r.entries.at(1).identifierType, IdentifierType::Username);
    }

    void keepassxc()
    {
        const QByteArray data =
            "\"Group\",\"Title\",\"Username\",\"Password\",\"URL\",\"Notes\",\"TOTP\",\"Icon\",\"Last Modified\",\"Created\"\n"
            "\"Root\",\"Mail\",\"moi@exemple.fr\",\"x,y\",\"https://mail.example\",\"\",\"\",\"0\",\"2024-01-02T10:00:00Z\",\"2023-05-06T07:08:09Z\"\n";
        const Csv::ImportResult r = Csv::importEntries(data);
        QCOMPARE(r.format, QStringLiteral("KeePass / KeePassXC"));
        QCOMPARE(r.entries.size(), 1);
        QCOMPARE(r.entries.at(0).password, QStringLiteral("x,y"));
        QCOMPARE(r.entries.at(0).url, QStringLiteral("https://mail.example"));
        QCOMPARE(r.entries.at(0).created.date(), QDate(2023, 5, 6));
    }

    void chromeAndFirefox()
    {
        const Csv::ImportResult chrome = Csv::importEntries(
            "name,url,username,password,note\nexample.com,https://example.com/login,bob,hunter2,\n");
        QCOMPARE(chrome.format, QStringLiteral("Chrome / Edge / Brave"));
        QCOMPARE(chrome.entries.size(), 1);
        QCOMPARE(chrome.entries.at(0).service, QStringLiteral("example.com"));

        const Csv::ImportResult firefox = Csv::importEntries(
            "\"url\",\"username\",\"password\",\"httpRealm\",\"formActionOrigin\",\"guid\",\"timeCreated\",\"timeLastUsed\",\"timePasswordChanged\"\n"
            "\"https://www.wikipedia.org\",\"alice\",\"pw\",,\"https://www.wikipedia.org\",\"{x}\",\"1\",\"1\",\"1\"\n");
        QCOMPARE(firefox.format, QStringLiteral("Firefox"));
        QCOMPARE(firefox.entries.size(), 1);
        // No name column: the service comes from the address.
        QCOMPARE(firefox.entries.at(0).service, QStringLiteral("wikipedia.org"));
    }

    void protonPassEmailOrUsername()
    {
        const Csv::ImportResult r = Csv::importEntries(
            "type,name,url,email,username,password,note,totp,createTime,modifyTime,vault\n"
            "login,Site A,https://a.example,a@exemple.fr,,pwA,,,,,Perso\n"
            "login,Site B,https://b.example,,pseudoB,pwB,,,,,Perso\n");
        QCOMPARE(r.entries.size(), 2);
        QCOMPARE(r.entries.at(0).identifier, QStringLiteral("a@exemple.fr"));
        QCOMPARE(r.entries.at(1).identifier, QStringLiteral("pseudoB"));
    }

    void frenchSpreadsheet()
    {
        // Semicolons and Windows-1252, as saved by a spreadsheet set to French.
        QByteArray data = "Nom;Identifiant;Mot de passe;Adresse web\nImp\xf4ts;jean@exemple.fr;s\xe9same;impots.gouv.fr\n";
        const Csv::ImportResult r = Csv::importEntries(data);
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.entries.size(), 1);
        QCOMPARE(r.entries.at(0).service, QStringLiteral("Impôts"));
        QCOMPARE(r.entries.at(0).password, QStringLiteral("sésame"));
        QCOMPARE(r.entries.at(0).url, QStringLiteral("impots.gouv.fr"));
    }

    void unknownHeader()
    {
        const Csv::ImportResult r = Csv::importEntries("a,b,c\n1,2,3\n");
        QVERIFY(!r.error.isEmpty());
        QVERIFY(r.entries.isEmpty());
        QVERIFY(!Csv::importEntries(QByteArray()).error.isEmpty());
    }

    void exportImportRoundTrip()
    {
        PlainEntry e;
        e.service = QStringLiteral("Café, \"spécial\"");
        e.identifier = QStringLiteral("moi@exemple.fr");
        e.password = QStringLiteral(" a;b,c\"d\ne ");
        e.url = QStringLiteral("https://exemple.fr");
        e.notes = QStringLiteral("ligne 1\r\nligne 2");
        e.totp = QStringLiteral("otpauth://totp/Caf%C3%A9:moi@exemple.fr?secret=JBSWY3DPEHPK3PXP&issuer=Caf%C3%A9");
        const QByteArray csv = Csv::exportEntries({e});
        QVERIFY(csv.startsWith("name,url,username,password,notes,totp\r\n"));
        const Csv::ImportResult r = Csv::importEntries(csv);
        QCOMPARE(r.entries.size(), 1);
        QCOMPARE(r.entries.at(0).service, e.service);
        QCOMPARE(r.entries.at(0).identifier, e.identifier);
        QCOMPARE(r.entries.at(0).password, e.password);
        QCOMPARE(r.entries.at(0).url, e.url);
        QCOMPARE(r.entries.at(0).notes, e.notes);
        QCOMPARE(r.entries.at(0).totp, e.totp);
        QCOMPARE(r.totpImported, 1);
    }

    void twoFactorKeys()
    {
        // Bitwarden: bare key, otpauth:// URI and steam:// key in login_totp.
        const QByteArray bitwarden =
            "folder,favorite,type,name,notes,fields,reprompt,login_uri,login_username,login_password,login_totp\n"
            ",,login,Banque,,,0,https://banque.example,jean@exemple.fr,p1,jbsw y3dp ehpk 3pxp\n"
            ",,login,Forge,,,0,https://forge.example,dev,p2,\"otpauth://totp/Forge:dev?secret=JBSWY3DPEHPK3PXP&issuer=Forge&digits=8\"\n"
            ",,login,Steam,,,0,,gamer,p3,steam://JBSWY3DPEHPK3PXP\n"
            ",,login,Cassé,note,,0,,x,p4,pas une clé\n";
        const Csv::ImportResult r = Csv::importEntries(bitwarden);
        QCOMPARE(r.entries.size(), 4);
        QCOMPARE(r.totpImported, 3);
        QCOMPARE(r.totpRejected, 1);
        // A bare key is labelled with the service and the identifier.
        QCOMPARE(r.entries.at(0).totp,
                 QStringLiteral("otpauth://totp/Banque:jean@exemple.fr?secret=JBSWY3DPEHPK3PXP&issuer=Banque"));
        QCOMPARE(r.entries.at(1).totp,
                 QStringLiteral("otpauth://totp/Forge:dev?secret=JBSWY3DPEHPK3PXP&issuer=Forge&digits=8"));
        QVERIFY(r.entries.at(2).totp.contains(QLatin1String("encoder=steam")));
        // What is not a key stays in the notes.
        QVERIFY(r.entries.at(3).totp.isEmpty());
        QCOMPARE(r.entries.at(3).notes, QStringLiteral("note\nClé de double authentification non reconnue : pas une clé"));

        // KeePassXC (TOTP), 1Password (OTPAuth), Proton Pass (totp), Dashlane (otpSecret).
        const QByteArray keepass =
            "\"Group\",\"Title\",\"Username\",\"Password\",\"URL\",\"Notes\",\"TOTP\"\n"
            "\"Root\",\"Mail\",\"moi\",\"pw\",\"\",\"\",\"otpauth://totp/Mail:moi?secret=JBSWY3DPEHPK3PXP&period=60\"\n";
        QCOMPARE(Csv::importEntries(keepass).entries.at(0).totp,
                 QStringLiteral("otpauth://totp/Mail:moi?secret=JBSWY3DPEHPK3PXP&issuer=Mail&period=60"));
        const QByteArray onePassword = "Title,Url,Username,Password,OTPAuth,Favorite,Archived,Tags,Notes\n"
                                       "Site,https://site.example,moi,pw,JBSWY3DPEHPK3PXP,false,false,,\n";
        QVERIFY(!Csv::importEntries(onePassword).entries.at(0).totp.isEmpty());
        const QByteArray proton = "type,name,url,email,username,password,note,totp,createTime,modifyTime,vault\n"
                                  "login,Site,https://site.example,moi@exemple.fr,,pw,,JBSWY3DPEHPK3PXP,,,Perso\n";
        QVERIFY(!Csv::importEntries(proton).entries.at(0).totp.isEmpty());
        const QByteArray dashlane = "username,username2,username3,title,password,note,url,category,otpSecret\n"
                                    "moi,,,Site,pw,,https://site.example,,JBSWY3DPEHPK3PXP\n";
        QVERIFY(!Csv::importEntries(dashlane).entries.at(0).totp.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCsv)
#include "tst_csv.moc"
