import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Joins the sync group of another device with its pairing code, typed or scanned.
Page {
    id: page

    property StackView stack
    property string error: ""
    readonly property var check: Sync.checkPairingText(codeField.text)

    function toast(text) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(text)
    }

    function joinWith(text) {
        error = ""
        Sync.join(text)
    }

    function onScanned(result) {
        if (!result.ok) {
            error = result.error
            return
        }
        if (result.kind !== "pairing") {
            error = qsTr("Ce QR code n'est pas un code d'association de Passkeep.")
            return
        }
        joinWith(result.text)
    }

    Component.onDestruction: Sync.cancelJoin()

    Connections {
        target: Sync
        function onJoinFinished(ok, message) {
            if (ok) {
                page.toast(message)
                page.stack.pop()
            } else if (message.length > 0) {
                page.error = message
            }
        }
    }

    QrScanner {
        id: scanner
        stack: page.stack
        onFinished: function(result) { page.onScanned(result) }
    }

    header: AppToolBar {
        title: qsTr("Rejoindre un appareil")
        showBack: true
        onBackClicked: page.stack.pop()
    }

    ScrollPage {
        anchors.fill: parent

        SectionCard {
            title: qsTr("Code de l'autre appareil")

            Label {
                Layout.fillWidth: true
                text: qsTr("Sur l'autre appareil, ouvrez Paramètres, Synchronisation, « Afficher un code d'association ». Les deux appareils doivent être sur le même réseau.")
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: Sync.configured
                text: qsTr("Cet appareil se synchronise déjà : en rejoindre un autre groupe le fera quitter l'actuel.")
                color: Theme.warning
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            Button {
                id: scanButton
                Layout.fillWidth: true
                text: QrCode.cameraAvailable ? qsTr("Scanner le QR code") : qsTr("Lire le QR code")
                icon.source: Theme.icon("qr_code")
                highlighted: QrCode.cameraAvailable
                enabled: !Sync.joining && !scanner.busy
                onClicked: {
                    page.error = ""
                    scanner.open(scanButton)
                }
            }

            Label {
                Layout.topMargin: 6
                text: qsTr("Ou saisissez le code")
                font.weight: Font.Medium
            }
            TextField {
                id: codeField
                Layout.fillWidth: true
                placeholderText: "XXXX-XXXX-XXXX"
                font.family: App.monoFont
                font.capitalization: Font.AllUppercase
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhPreferUppercase | Qt.ImhNoAutoUppercase
                enabled: !Sync.joining
                onAccepted: if (page.check.ok) page.joinWith(text)
            }
            Label {
                Layout.fillWidth: true
                visible: codeField.text.length >= 12 && !page.check.ok
                text: page.check.error !== undefined ? page.check.error : ""
                color: Theme.danger
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Associer")
                highlighted: !QrCode.cameraAvailable
                enabled: page.check.ok && !Sync.joining
                onClicked: page.joinWith(codeField.text)
            }

            RowLayout {
                Layout.fillWidth: true
                visible: Sync.joining
                spacing: 12
                BusyIndicator {
                    running: Sync.joining
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Recherche de l'autre appareil…")
                    wrapMode: Text.WordWrap
                }
                Button {
                    text: qsTr("Annuler")
                    flat: true
                    onClicked: Sync.cancelJoin()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: page.error.length > 0
                text: page.error
                color: Theme.danger
                wrapMode: Text.WordWrap
            }
        }
    }
}
