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

    readonly property string duplicateId: serviceField.text.trim().length > 0 && identifierField.text.trim().length > 0
                                          ? Vault.findDuplicate(serviceField.text, identifierField.text, entryId) : ""
    readonly property bool emailInvalid: identifierType === "email" && identifierField.text.trim().length > 0
                                         && !App.isValidEmail(identifierField.text)
    readonly property bool dirty: serviceField.text !== initial.service || identifierField.text !== initial.identifier
                                  || passwordField.text !== initial.password || urlField.text !== initial.url
                                  || notesField.text !== initial.notes || identifierType !== initial.identifierType

    signal saved(string id)

    function toast(message) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(message)
    }

    function load() {
        var values = { "service": "", "identifier": "", "identifierType": "email", "password": "", "url": "", "notes": "" }
        if (!isNew) {
            var e = Vault.entry(entryId)
            values.service = e.service
            values.identifier = e.identifier
            values.identifierType = e.identifierType
            values.url = e.url
            values.password = Vault.password(entryId)
            values.notes = e.hasNotes ? Vault.notes(entryId) : ""
            typeChosen = true
        }
        serviceField.text = values.service
        identifierField.text = values.identifier
        identifierType = values.identifierType
        passwordField.text = values.password
        urlField.text = values.url
        notesField.text = values.notes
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
            "notes": notesField.text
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
    Component.onDestruction: {
        passwordField.text = ""
        notesField.text = ""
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
                text: qsTr("Mot de passe *")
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
        sequence: StandardKey.Save
        onActivated: page.save()
    }
}
