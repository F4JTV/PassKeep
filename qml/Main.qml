import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

ApplicationWindow {
    id: window

    // Height of the clipboard banner, so pages keep their buttons above it.
    readonly property int bottomOverlay: clipboardBanner.visible ? clipboardBanner.height : 0
    property string currentScreen: ""
    property bool firstUnlock: true

    function toast(message) {
        toastPopup.show(message)
    }

    function alert(title, message) {
        alertDialog.title = title
        alertDialog.text = message
        alertDialog.open()
    }

    // First screen for the state of the vault: creation, unlocking or list.
    function showStart() {
        var next = App.alreadyRunning ? "running"
                 : Vault.unlocked ? "vault"
                 : Vault.exists ? "unlock" : "setup"
        if (next === currentScreen)
            return
        currentScreen = next
        var component = next === "running" ? runningComponent
                      : next === "vault" ? vaultComponent
                      : next === "unlock" ? unlockComponent : setupComponent
        // The biometric prompt opens by itself at start only, not after a lock in front of the user.
        var properties = next === "unlock" ? { "promptNow": firstUnlock } : {}
        if (next === "unlock" || next === "vault")
            firstUnlock = false
        mainStack.replace(null, component, properties, StackView.Immediate)
    }

    width: 480
    height: 800
    minimumWidth: 340
    minimumHeight: 520
    visible: true
    title: "Passkeep"

    Material.theme: Prefs.theme === 1 ? Material.Light : (Prefs.theme === 2 ? Material.Dark : Material.System)
    Material.primary: Theme.primary
    Material.accent: Theme.accent

    Component.onCompleted: showStart()

    // Android back button: back to the previous page rather than closing the application.
    onClosing: function(close) {
        if (App.android && mainStack.depth > 1) {
            close.accepted = false
            if (typeof mainStack.currentItem.leave === "function")
                mainStack.currentItem.leave()
            else
                mainStack.pop()
        }
    }

    StackView {
        id: mainStack
        anchors.fill: parent
    }

    Component {
        id: setupComponent
        SetupPage {}
    }
    Component {
        id: unlockComponent
        UnlockPage {}
    }
    Component {
        id: vaultComponent
        VaultPage {
            stack: mainStack
        }
    }
    Component {
        id: runningComponent
        Page {
            Label {
                anchors.centerIn: parent
                width: parent.width - 48
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("Passkeep est déjà ouvert dans une autre fenêtre.\n\nFermez cette fenêtre et utilisez l'autre : deux fenêtres sur le même coffre écraseraient leurs modifications.")
            }
        }
    }

    Connections {
        target: Vault
        function onUnlockedChanged() {
            window.showStart()
        }
        function onExistsChanged() {
            window.showStart()
        }
        function onSaveFailed(message) {
            window.alert(qsTr("Enregistrement impossible"), message)
        }
    }

    Connections {
        target: Biometrics
        function onNotice(message) {
            window.toast(message)
        }
    }

    Connections {
        target: Sync
        function onSynced(deviceName, received, sent) {
            if (received > 0)
                window.toast(qsTr("Synchronisé avec %1 : %2 changement(s) reçu(s).").arg(deviceName).arg(received))
        }
    }

    Connections {
        target: Clipboard
        function onCopied(sensitive) {
            window.toast(sensitive && Prefs.clipboardSeconds > 0
                         ? qsTr("Copié. Le presse-papiers sera effacé dans %1 s.").arg(Prefs.clipboardSeconds)
                         : qsTr("Copié dans le presse-papiers."))
        }
    }

    // Countdown of the clipboard clearing, with a button to clear it at once.
    Pane {
        id: clipboardBanner
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        visible: Clipboard.remaining > 0 && Vault.unlocked
        padding: 6
        leftPadding: 16 + App.safeLeft
        rightPadding: 8 + App.safeRight
        bottomPadding: 6 + App.safeBottom
        Material.elevation: 8
        Material.background: Theme.toolbarDark
        Material.foreground: "white"

        RowLayout {
            width: parent.width
            Label {
                Layout.fillWidth: true
                text: qsTr("Presse-papiers effacé dans %1 s").arg(Clipboard.remaining)
                elide: Text.ElideRight
            }
            Button {
                text: qsTr("Effacer")
                flat: true
                onClicked: Clipboard.clearNow()
            }
        }
    }

    Toast {
        id: toastPopup
        bottomOffset: window.bottomOverlay
    }

    // Linux: the fingerprint prompt is drawn by the application.
    FingerprintPrompt {}

    ConfirmDialog {
        id: alertDialog
        acceptText: qsTr("OK")
        showReject: false
    }

    // Encryption in progress (export, import, password change).
    Popup {
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        visible: Vault.busy && Vault.unlocked
        closePolicy: Popup.NoAutoClose
        padding: 24

        RowLayout {
            spacing: 16
            BusyIndicator {
                running: true
            }
            Label {
                text: qsTr("Chiffrement en cours…")
            }
        }
    }
}
