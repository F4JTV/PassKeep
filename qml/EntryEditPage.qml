import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// New identifier, or changes to an existing one.
Page {
    id: page

    property StackView stack
    property string entryId: ""
    readonly property bool isNew: entryId.length === 0
    // "email" or "username"; follows what is typed until the user picks one.
    property string identifierType: "email"
    property bool typeChosen: false
    property var initial: ({})
    property string errorText: ""
    // Why the last QR code could not be used.
    property string qrError: ""

    readonly property string duplicateId: serviceField.text.trim().length > 0 && identifierField.text.trim().length > 0
                                          ? Vault.findDuplicate(serviceField.text, identifierField.text, entryId) : ""
    readonly property bool emailInvalid: identifierType === "email" && identifierField.text.trim().length > 0
                                         && !App.isValidEmail(identifierField.text)
    readonly property bool dirty: serviceField.text !== initial.service || identifierField.text !== initial.identifier
                                  || passwordField.text !== initial.password || urlField.text !== initial.url
                                  || notesField.text !== initial.notes || identifierType !== initial.identifierType
                                  || totpField.text !== initial.totp
    // What the key field holds: {empty, ok, error, issuer, account...}.
    readonly property var totpCheck: Vault.checkTotp(totpField.text)

    signal saved(string id)

    function toast(message) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(message)
    }

    function load() {
        var values = { "service": "", "identifier": "", "identifierType": "email", "password": "", "url": "", "notes": "",
                       "totp": "" }
        if (!isNew) {
            var e = Vault.entry(entryId)
            values.service = e.service
            values.identifier = e.identifier
            values.identifierType = e.identifierType
            values.url = e.url
            values.password = Vault.password(entryId)
            values.notes = e.hasNotes ? Vault.notes(entryId) : ""
            values.totp = e.hasTotp ? Vault.totpKey(entryId) : ""
            typeChosen = true
        }
        serviceField.text = values.service
        identifierField.text = values.identifier
        identifierType = values.identifierType
        passwordField.text = values.password
        urlField.text = values.url
        notesField.text = values.notes
        totpField.text = values.totp
        initial = values
    }

    function save() {
        var result = Vault.saveEntry({
            "id": entryId,
            "service": serviceField.text,
            "identifier": identifierField.text,
            "identifierType": identifierType,
            "password": passwordField.text,
            "url": urlField.text,
            "notes": notesField.text,
            "totp": totpField.text
        })
        if (!result.ok) {
            errorText = result.error
            return
        }
        errorText = ""
        initial = {}
        toast(isNew ? qsTr("Identifiant ajouté.") : qsTr("Modifications enregistrées."))
        saved(result.id)
        stack.pop()
    }

    function leave() {
        if (dirty)
            discardDialog.open()
        else
            stack.pop()
    }

    function openGenerator() {
        var generator = stack.push(generatorComponent, { "picking": true })
        generator.picked.connect(function(password) {
            passwordField.text = password
            passwordField.revealed = true
        })
    }

    Component.onCompleted: {
        load()
        if (isNew)
            serviceField.forceActiveFocus()
    }
    // A pasted otpauth:// address names the site and the account: they fill empty fields.
    function fillFromKey() {
        if (!isNew)
            return
        var check = Vault.checkTotp(totpField.text)
        if (check.ok !== true)
            return
        if (serviceField.text.trim().length === 0 && check.issuer.length > 0)
            serviceField.text = check.issuer
        if (identifierField.text.trim().length === 0 && check.account.length > 0)
            identifierField.text = check.account
    }

    // --- QR codes ------------------------------------------------------------------------------

    function useScannedKey(text) {
        qrError = ""
        totpField.text = text
        toast(qsTr("QR code lu : la clé de double authentification est remplie."))
    }

    function onScanned(result) {
        if (!result.ok) {
            qrError = result.error
            return
        }
        if (result.kind === "pairing") {
            qrError = qsTr("Ce QR code sert à associer un appareil pour la synchronisation : ouvrez Paramètres, Synchronisation.")
            return
        }
        if (result.kind === "migration") {
            // An export of Google Authenticator with this account alone.
            var single = Vault.keyFromMigration(result.text)
            if (!single.ok) {
                qrError = single.error
                return
            }
            useScannedKey(single.text)
            return
        }
        useScannedKey(result.text)
    }

    QrScanner {
        id: qrScanner
        stack: page.stack
        onFinished: function(result) { page.onScanned(result) }
    }

    Component.onDestruction: {
        passwordField.text = ""
        notesField.text = ""
        totpField.text = ""
        initial = {}
    }

    header: AppToolBar {
        title: page.isNew ? qsTr("Nouvel identifiant") : qsTr("Modifier")
        showBack: true
        onBackClicked: page.leave()

        ToolButton {
            icon.source: Theme.icon("check")
            Accessible.name: qsTr("Enregistrer")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: page.save()
        }
    }

    Component {
        id: generatorComponent
        GeneratorPage {
            stack: page.stack
        }
    }

    ScrollPage {
        anchors.fill: parent
        extraBottom: ApplicationWindow.window ? ApplicationWindow.window.bottomOverlay : 0

        SectionCard {
            Label {
                text: qsTr("Service ou site *")
                font.weight: Font.Medium
            }
            TextField {
                id: serviceField
                Layout.fillWidth: true
                placeholderText: qsTr("ex. Messagerie, Banque, Forum…")
                onAccepted: identifierField.forceActiveFocus()
            }

            Label {
                Layout.topMargin: 6
                text: qsTr("Identifiant *")
                font.weight: Font.Medium
            }
            RowLayout {
                spacing: 4
                RadioButton {
                    text: qsTr("Adresse mail")
                    checked: page.identifierType === "email"
                    onClicked: {
                        page.identifierType = "email"
                        page.typeChosen = true
                    }
                }
                RadioButton {
                    text: qsTr("Pseudo")
                    checked: page.identifierType === "username"
                    onClicked: {
                        page.identifierType = "username"
                        page.typeChosen = true
                    }
                }
            }
            TextField {
                id: identifierField
                Layout.fillWidth: true
                placeholderText: page.identifierType === "email" ? qsTr("nom@exemple.fr") : qsTr("Votre pseudo")
                inputMethodHints: page.identifierType === "email"
                                  ? (Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText)
                                  : (Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText)
                onTextChanged: {
                    if (!page.typeChosen && text.length > 0)
                        page.identifierType = text.indexOf("@") >= 0 ? "email" : "username"
                }
                onAccepted: passwordField.forceActiveFocus()
            }
            Label {
                Layout.fillWidth: true
                visible: page.emailInvalid
                text: qsTr("Cette adresse mail n'est pas valide. S'il s'agit d'un pseudo, choisissez « Pseudo ».")
                color: Theme.danger
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: page.duplicateId.length > 0
                text: qsTr("Un identifiant existe déjà pour ce service avec cet identifiant.")
                color: Theme.warning
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            Label {
                Layout.topMargin: 6
                // Optional when the entry has a two-factor key (account imported from an authenticator).
                text: totpField.text.trim().length > 0 ? qsTr("Mot de passe") : qsTr("Mot de passe *")
                font.weight: Font.Medium
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                PasswordField {
                    id: passwordField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Mot de passe")
                    revealed: page.isNew
                }
                ToolButton {
                    icon.source: Theme.icon("dice")
                    Accessible.name: qsTr("Générer un mot de passe")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: page.openGenerator()
                }
            }
            StrengthBar {
                Layout.fillWidth: true
                password: passwordField.text
            }

            Label {
                Layout.topMargin: 6
                text: qsTr("Adresse du site")
                font.weight: Font.Medium
            }
            TextField {
                id: urlField
                Layout.fillWidth: true
                placeholderText: qsTr("https://…")
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
            }

            Label {
                Layout.topMargin: 6
                text: qsTr("Double authentification (TOTP)")
                font.weight: Font.Medium
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                PasswordField {
                    id: totpField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Clé ou adresse otpauth://")
                    revealed: page.isNew
                    showText: qsTr("Afficher la clé")
                    hideText: qsTr("Masquer la clé")
                    onTextChanged: {
                        page.qrError = ""
                        page.fillFromKey()
                    }
                }
                ToolButton {
                    id: qrButton
                    enabled: !qrScanner.busy
                    icon.source: Theme.icon("qr_code")
                    Accessible.name: qsTr("Lire un QR code")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: {
                        page.qrError = ""
                        qrScanner.open(qrButton)
                    }

                    BusyIndicator {
                        anchors.centerIn: parent
                        width: 32
                        height: 32
                        running: qrScanner.busy
                        visible: running
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                visible: page.qrError.length > 0
                text: page.qrError
                color: Theme.danger
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: page.totpCheck.empty === true
                text: QrCode.cameraAvailable
                      ? qsTr("Facultatif. Quand vous activez la double authentification sur le site, scannez son QR code avec le bouton à droite du champ, ou choisissez « saisir la clé manuellement » et collez ici la clé affichée.")
                      : qsTr("Facultatif. Quand vous activez la double authentification sur le site, lisez son QR code avec le bouton à droite du champ (écran, capture ou image), ou choisissez « saisir la clé manuellement » et collez ici la clé affichée.")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: page.totpCheck.empty === false && page.totpCheck.ok !== true
                text: page.totpCheck.error !== undefined ? page.totpCheck.error : ""
                color: Theme.danger
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: page.totpCheck.ok === true
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: totpField.text === page.initial.totp ? qsTr("Code actuel :")
                                                               : qsTr("Code actuel, à saisir sur le site pour confirmer l'activation :")
                    color: Material.secondaryTextColor
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                }
                TotpCode {
                    Layout.fillWidth: true
                    keyText: page.totpCheck.ok === true ? totpField.text : ""
                    codeSize: 22
                    active: parent.visible && page.StackView.status === StackView.Active
                    onActivated: Clipboard.copyText(current.code, true)
                }
            }

            Label {
                Layout.topMargin: 6
                text: qsTr("Notes")
                font.weight: Font.Medium
            }
            TextArea {
                id: notesField
                Layout.fillWidth: true
                Layout.minimumHeight: 96
                placeholderText: qsTr("Questions de sécurité, codes de secours…")
                wrapMode: TextEdit.Wrap
                inputMethodHints: Qt.ImhSensitiveData
            }
        }

        Label {
            Layout.fillWidth: true
            visible: page.errorText.length > 0
            text: page.errorText
            color: Theme.danger
            wrapMode: Text.WordWrap
        }

        Button {
            Layout.fillWidth: true
            text: qsTr("Enregistrer")
            highlighted: true
            onClicked: page.save()
        }
    }

    ConfirmDialog {
        id: discardDialog
        title: qsTr("Abandonner les modifications ?")
        text: qsTr("Les changements ne seront pas enregistrés.")
        acceptText: qsTr("Abandonner")
        rejectText: qsTr("Continuer")
        destructive: true
        onAccepted: {
            page.initial = {}
            page.stack.pop()
        }
    }

    Shortcut {
        sequences: [StandardKey.Save]
        onActivated: page.save()
    }
}
