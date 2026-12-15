import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Locked vault: biometrics (when chosen in the settings) or master password.
BrandPage {
    id: page

    // Open the biometric prompt at once (application start).
    property bool promptNow: false
    property bool prompted: false
    property int previousState: -1

    function unlock() {
        if (passwordField.text.length === 0 || Vault.busy || Vault.retryDelay > 0)
            return
        errorLabel.text = ""
        Vault.unlock(passwordField.text)
    }

    function unlockWithBiometrics() {
        if (!Biometrics.ready || Biometrics.busy || Vault.busy)
            return
        prompted = true
        errorLabel.text = ""
        Biometrics.unlock()
    }

    // Once per lock: at start, or when the phone brings the application back.
    function autoPrompt() {
        if (prompted || !Biometrics.ready || Qt.application.state !== Qt.ApplicationActive)
            return
        prompted = true
        Qt.callLater(unlockWithBiometrics)
    }

    heading: qsTr("Coffre verrouillé")
    subheading: Biometrics.ready ? qsTr("Utilisez %1 ou votre mot de passe maître.").arg(Biometrics.methodName)
                                 : qsTr("Saisissez votre mot de passe maître.")
    footerText: qsTr("Passkeep %1").arg(App.version)

    Component.onCompleted: {
        previousState = Qt.application.state
        if (Biometrics.ready && promptNow)
            autoPrompt()
        else if (!Biometrics.ready)
            passwordField.forceActiveFocus()
    }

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

    Connections {
        target: Biometrics
        function onUnlockFailed(message) {
            errorLabel.text = message
        }
    }

    Connections {
        target: Qt.application
        function onStateChanged() {
            // At start, the window may become active only after the page is created. Later,
            // only a return from the background (Android) opens the prompt, not a mere change of
            // focus: the system prompt itself takes the focus.
            var state = Qt.application.state
            var back = page.previousState === Qt.ApplicationSuspended || page.previousState === Qt.ApplicationHidden
            if (state === Qt.ApplicationActive && (page.promptNow || back))
                page.autoPrompt()
            page.previousState = state
        }
    }

    // Biometric unlock.
    Button {
        Layout.fillWidth: true
        visible: Biometrics.ready
        text: Biometrics.busy ? qsTr("Vérification…") : qsTr("Déverrouiller avec %1").arg(Biometrics.methodName)
        icon.source: Theme.icon("fingerprint")
        highlighted: true
        enabled: !Biometrics.busy && !Vault.busy
        onClicked: page.unlockWithBiometrics()
    }
    Label {
        Layout.fillWidth: true
        Layout.topMargin: 4
        visible: Biometrics.ready
        horizontalAlignment: Text.AlignHCenter
        text: qsTr("ou avec le mot de passe maître")
        color: Material.secondaryTextColor
        font.pixelSize: 12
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
        highlighted: !Biometrics.ready
        enabled: passwordField.text.length > 0 && !Vault.busy && Vault.retryDelay === 0
        onClicked: page.unlock()
    }
    BusyIndicator {
        Layout.alignment: Qt.AlignHCenter
        visible: Vault.busy || Biometrics.busy
        running: visible
    }

    // Linux, first opening since the computer started: the session key is not there yet.
    Label {
        Layout.fillWidth: true
        visible: Biometrics.enabled && !Biometrics.ready
        text: qsTr("L'empreinte sera de nouveau utilisable après cette ouverture : le mot de passe maître est demandé une fois par démarrage de l'ordinateur.")
        color: Material.secondaryTextColor
        font.pixelSize: 12
        wrapMode: Text.WordWrap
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
