import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// First launch: choice of the master password and creation of the vault.
BrandPage {
    id: page

    readonly property bool longEnough: passwordField.text.length >= 8
    readonly property bool strongEnough: strength.score >= 2
    readonly property bool matching: passwordField.text === confirmField.text
    readonly property bool canCreate: longEnough && strongEnough && matching && understood.checked && !Vault.busy

    function create() {
        if (!canCreate)
            return
        errorLabel.text = ""
        Vault.create(passwordField.text)
    }

    heading: qsTr("Bienvenue dans Passkeep")
    subheading: qsTr("Vos identifiants et mots de passe, chiffrés sur cet appareil.")
    footerText: qsTr("Version %1").arg(App.version)

    Component.onCompleted: passwordField.forceActiveFocus()

    Connections {
        target: Vault
        function onCreateFinished(ok, message) {
            if (!ok)
                errorLabel.text = message
        }
    }

    Label {
        Layout.fillWidth: true
        text: qsTr("Choisissez un mot de passe maître. Il protège tout le coffre et lui seul permet de l'ouvrir.")
        wrapMode: Text.WordWrap
    }

    PasswordField {
        id: passwordField
        Layout.fillWidth: true
        placeholderText: qsTr("Mot de passe maître")
        onAccepted: confirmField.forceActiveFocus()
    }
    StrengthBar {
        id: strength
        Layout.fillWidth: true
        password: passwordField.text
    }
    Label {
        Layout.fillWidth: true
        visible: passwordField.text.length > 0 && (!page.longEnough || !page.strongEnough)
        text: !page.longEnough ? qsTr("Au moins 8 caractères.")
                               : qsTr("Trop facile à deviner : allongez-le, ou mélangez lettres, chiffres et symboles. Une phrase de plusieurs mots convient très bien.")
        color: Theme.warning
        font.pixelSize: 12
        wrapMode: Text.WordWrap
    }

    PasswordField {
        id: confirmField
        Layout.fillWidth: true
        placeholderText: qsTr("Confirmez le mot de passe maître")
        onAccepted: page.create()
    }
    Label {
        Layout.fillWidth: true
        visible: confirmField.text.length > 0 && !page.matching
        text: qsTr("Les deux mots de passe sont différents.")
        color: Theme.danger
        font.pixelSize: 12
    }

    CheckBox {
        id: understood
        Layout.fillWidth: true
        text: qsTr("J'ai compris : si j'oublie ce mot de passe, personne ne pourra ouvrir le coffre.")
        contentItem: Label {
            leftPadding: understood.indicator.width + understood.spacing
            text: understood.text
            wrapMode: Text.WordWrap
            verticalAlignment: Text.AlignVCenter
        }
    }

    Label {
        id: errorLabel
        Layout.fillWidth: true
        visible: text.length > 0
        color: Theme.danger
        wrapMode: Text.WordWrap
    }

    Button {
        Layout.fillWidth: true
        text: Vault.busy ? qsTr("Création du coffre…") : qsTr("Créer le coffre")
        highlighted: true
        enabled: page.canCreate
        onClicked: page.create()
    }

    Label {
        Layout.fillWidth: true
        text: qsTr("Vous pourrez ensuite importer vos identifiants (sauvegarde Passkeep ou fichier CSV d'un autre gestionnaire) depuis les paramètres.")
        color: Material.secondaryTextColor
        font.pixelSize: 12
        wrapMode: Text.WordWrap
    }
}
