import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Locked vault: master password.
BrandPage {
    id: page

    function unlock() {
        if (passwordField.text.length === 0 || Vault.busy || Vault.retryDelay > 0)
            return
        errorLabel.text = ""
        Vault.unlock(passwordField.text)
    }

    heading: qsTr("Coffre verrouillé")
    subheading: qsTr("Saisissez votre mot de passe maître.")
    footerText: qsTr("Passkeep %1").arg(App.version)

    Component.onCompleted: passwordField.forceActiveFocus()

    Connections {
        target: Vault
        function onUnlockFinished(ok, message) {
            if (ok)
                return
            errorLabel.text = message
            passwordField.selectAll()
            passwordField.forceActiveFocus()
        }
    }

    PasswordField {
        id: passwordField
        Layout.fillWidth: true
        placeholderText: qsTr("Mot de passe maître")
        enabled: !Vault.busy
        onAccepted: page.unlock()
    }

    Label {
        id: errorLabel
        Layout.fillWidth: true
        visible: text.length > 0
        color: Theme.danger
        wrapMode: Text.WordWrap
    }
    Label {
        Layout.fillWidth: true
        visible: Vault.retryDelay > 0
        text: qsTr("Trop d'essais : patientez %1 s.").arg(Vault.retryDelay)
        color: Theme.warning
    }

    Button {
        Layout.fillWidth: true
        text: Vault.busy ? qsTr("Déverrouillage…") : qsTr("Déverrouiller")
        highlighted: true
        enabled: passwordField.text.length > 0 && !Vault.busy && Vault.retryDelay === 0
        onClicked: page.unlock()
    }
    BusyIndicator {
        Layout.alignment: Qt.AlignHCenter
        visible: Vault.busy
        running: visible
    }

    Button {
        Layout.alignment: Qt.AlignHCenter
        text: qsTr("Mot de passe oublié ?")
        flat: true
        onClicked: forgotDialog.open()
    }

    ConfirmDialog {
        id: forgotDialog
        title: qsTr("Mot de passe oublié")
        text: qsTr("Le mot de passe maître ne peut pas être récupéré : sans lui, personne ne peut déchiffrer le coffre, pas même Passkeep.\n\nVous pouvez seulement supprimer ce coffre et en créer un nouveau, puis y importer une sauvegarde si vous en avez une (avec son propre mot de passe).\n\nPour supprimer définitivement le coffre et tous ses identifiants, tapez SUPPRIMER.")
        confirmWord: "SUPPRIMER"
        acceptText: qsTr("Supprimer le coffre")
        destructive: true
        onAccepted: {
            if (!Vault.destroyVault())
                errorLabel.text = qsTr("Le coffre n'a pas pu être supprimé.")
        }
    }
}
