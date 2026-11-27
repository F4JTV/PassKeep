import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// New master password: the vault is re-encrypted with a new key.
Page {
    id: page

    property StackView stack
    property string errorText: ""

    readonly property bool valid: currentField.text.length > 0 && newField.text.length >= 8
                                  && strength.score >= 2 && newField.text === confirmField.text

    function submit() {
        if (!valid || Vault.busy)
            return
        errorText = ""
        Vault.changeMasterPassword(currentField.text, newField.text)
    }

    function leave() {
        stack.pop()
    }

    Component.onCompleted: currentField.forceActiveFocus()
    Component.onDestruction: {
        currentField.text = ""
        newField.text = ""
        confirmField.text = ""
    }

    header: AppToolBar {
        title: qsTr("Mot de passe maître")
        showBack: true
        onBackClicked: page.stack.pop()
    }

    Connections {
        target: Vault
        function onChangePasswordFinished(ok, message) {
            if (!ok) {
                page.errorText = message
                return
            }
            var w = page.ApplicationWindow.window
            if (w)
                w.toast(qsTr("Mot de passe maître changé."))
            page.stack.pop()
        }
    }

    ScrollPage {
        anchors.fill: parent

        SectionCard {
            subtitle: qsTr("Le coffre sera chiffré avec une nouvelle clé. Les sauvegardes déjà exportées gardent leur propre mot de passe.")

            PasswordField {
                id: currentField
                Layout.fillWidth: true
                placeholderText: qsTr("Mot de passe maître actuel")
                onAccepted: newField.forceActiveFocus()
            }
            PasswordField {
                id: newField
                Layout.fillWidth: true
                Layout.topMargin: 8
                placeholderText: qsTr("Nouveau mot de passe maître")
                onAccepted: confirmField.forceActiveFocus()
            }
            StrengthBar {
                id: strength
                Layout.fillWidth: true
                password: newField.text
            }
            PasswordField {
                id: confirmField
                Layout.fillWidth: true
                placeholderText: qsTr("Confirmez le nouveau mot de passe")
                onAccepted: page.submit()
            }
            Label {
                Layout.fillWidth: true
                visible: newField.text.length > 0 && (newField.text.length < 8 || strength.score < 2)
                text: newField.text.length < 8 ? qsTr("Au moins 8 caractères.") : qsTr("Trop facile à deviner.")
                color: Theme.warning
                font.pixelSize: 12
            }
            Label {
                Layout.fillWidth: true
                visible: confirmField.text.length > 0 && newField.text !== confirmField.text
                text: qsTr("Les deux mots de passe sont différents.")
                color: Theme.danger
                font.pixelSize: 12
            }
            Label {
                Layout.fillWidth: true
                visible: page.errorText.length > 0
                text: page.errorText
                color: Theme.danger
                wrapMode: Text.WordWrap
            }
        }

        Button {
            Layout.fillWidth: true
            text: Vault.busy ? qsTr("Chiffrement…") : qsTr("Changer le mot de passe maître")
            highlighted: true
            enabled: page.valid && !Vault.busy
            onClicked: page.submit()
        }
    }
}
