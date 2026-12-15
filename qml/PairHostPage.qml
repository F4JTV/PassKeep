import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Shows the pairing code of this device (and its QR code) for 3 minutes.
Page {
    id: page

    property StackView stack
    property string error: ""

    function toast(text) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(text)
    }

    Component.onCompleted: Sync.startPairing()
    Component.onDestruction: Sync.cancelPairing()

    Connections {
        target: Sync
        function onPairingFinished(ok, message) {
            if (ok) {
                page.toast(message)
                page.stack.pop()
            } else {
                page.error = message
            }
        }
    }

    header: AppToolBar {
        title: qsTr("Associer un appareil")
        showBack: true
        onBackClicked: page.stack.pop()
    }

    ScrollPage {
        anchors.fill: parent

        SectionCard {
            title: qsTr("Code d'association")

            Label {
                Layout.fillWidth: true
                text: qsTr("Sur l'autre appareil, ouvrez Paramètres, Synchronisation, « Saisir ou scanner un code », puis scannez ce QR code ou saisissez le code.")
                wrapMode: Text.WordWrap
            }

            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: Math.min(260, page.width - 96)
                Layout.preferredHeight: Layout.preferredWidth
                visible: Sync.pairing
                color: "white"
                radius: 8

                Image {
                    anchors.fill: parent
                    anchors.margins: 4
                    source: Sync.pairingText.length > 0 ? "image://qr/" + encodeURIComponent(Sync.pairingText) : ""
                    sourceSize: Qt.size(width, height)
                    cache: false
                    smooth: false
                    fillMode: Image.PreserveAspectFit
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("QR code d'association")
                }
            }

            Label {
                Layout.alignment: Qt.AlignHCenter
                visible: Sync.pairing
                text: Sync.pairingCode
                font.family: App.monoFont
                font.pixelSize: 28
                font.weight: Font.Medium
                font.letterSpacing: 2
                Accessible.name: qsTr("Code %1").arg(Sync.pairingCode.split("").join(" "))
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                visible: Sync.pairing
                text: qsTr("Valable encore %1:%2").arg(Math.floor(Sync.pairingSecondsLeft / 60))
                                                  .arg(("0" + Sync.pairingSecondsLeft % 60).slice(-2))
                color: Sync.pairingSecondsLeft <= 30 ? Theme.warning : Material.secondaryTextColor
            }
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                running: Sync.pairing
                visible: running
            }
            Label {
                Layout.fillWidth: true
                visible: page.error.length > 0
                text: page.error
                color: Theme.danger
                wrapMode: Text.WordWrap
            }
            Button {
                Layout.fillWidth: true
                visible: !Sync.pairing
                text: qsTr("Nouveau code")
                highlighted: true
                onClicked: {
                    page.error = ""
                    Sync.startPairing()
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Ne montrez ce code qu'à vos propres appareils : il donne accès à vos identifiants. Il ne sert qu'une fois.")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }
    }
}
