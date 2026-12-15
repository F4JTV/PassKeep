import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Controls.impl
import QtQuick.Layouts
import Passkeep.Core

// Local network sync: devices of the group, this device, pairing, leaving.
Page {
    id: page

    property StackView stack

    function toast(text) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(text)
    }

    function lastSyncText(device) {
        if (device.syncing)
            return qsTr("Synchronisation en cours…")
        var presence = device.online ? qsTr("Présent sur le réseau") : qsTr("Absent")
        if (!device.lastSync)
            return qsTr("%1 · jamais synchronisé").arg(presence)
        var date = new Date(device.lastSync)
        var today = new Date()
        var when = date.toDateString() === today.toDateString()
                   ? qsTr("aujourd'hui à %1").arg(date.toLocaleTimeString(Qt.locale(), "HH:mm"))
                   : qsTr("le %1").arg(date.toLocaleString(Qt.locale(), "d MMMM 'à' HH:mm"))
        return qsTr("%1 · synchronisé %2").arg(presence).arg(when)
    }

    header: AppToolBar {
        title: qsTr("Synchronisation")
        showBack: true
        onBackClicked: page.stack.pop()
    }

    Component {
        id: hostComponent
        PairHostPage {
            stack: page.stack
        }
    }
    Component {
        id: joinComponent
        PairJoinPage {
            stack: page.stack
        }
    }

    ScrollPage {
        anchors.fill: parent

        // --- Not set up yet ---------------------------------------------------------------------
        SectionCard {
            visible: !Sync.configured
            title: qsTr("Synchroniser vos appareils")

            Label {
                Layout.fillWidth: true
                text: qsTr("Vos identifiants passent directement d'un appareil à l'autre sur votre réseau local (Wi-Fi), chiffrés de bout en bout : ni serveur, ni cloud. Chaque appareil garde son propre mot de passe maître.")
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("La synchronisation se fait quand Passkeep est ouvert et déverrouillé sur les deux appareils, connectés au même réseau.")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Afficher un code d'association")
                icon.source: Theme.icon("qr_code")
                highlighted: true
                onClicked: page.stack.push(hostComponent)
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Saisir ou scanner un code")
                icon.source: Theme.icon("devices")
                onClicked: page.stack.push(joinComponent)
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Affichez le code sur un appareil, puis saisissez-le (ou scannez-le) sur l'autre.")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }

        // --- Devices ----------------------------------------------------------------------------
        SectionCard {
            visible: Sync.configured
            title: qsTr("Appareils associés")
            subtitle: Sync.devices.length === 0
                      ? qsTr("Aucun autre appareil pour l'instant : associez-en un avec le bouton ci-dessous.")
                      : ""

            Repeater {
                model: Sync.devices

                RowLayout {
                    id: deviceRow
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 12

                    Item {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        Layout.alignment: Qt.AlignVCenter
                        IconImage {
                            anchors.fill: parent
                            visible: !deviceRow.modelData.syncing
                            source: Theme.icon("devices")
                            sourceSize: Qt.size(24, 24)
                            color: deviceRow.modelData.online ? Theme.success : Material.secondaryTextColor
                            Accessible.ignored: true
                        }
                        BusyIndicator {
                            anchors.centerIn: parent
                            width: 32
                            height: 32
                            running: deviceRow.modelData.syncing
                            visible: running
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: deviceRow.modelData.name.length > 0 ? deviceRow.modelData.name : qsTr("Appareil sans nom")
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: page.lastSyncText(deviceRow.modelData)
                            color: Material.secondaryTextColor
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                    }
                    ToolButton {
                        icon.source: Theme.icon("delete")
                        Accessible.name: qsTr("Retirer « %1 » de la liste").arg(deviceRow.modelData.name)
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        onClicked: {
                            forgetDialog.device = deviceRow.modelData.device
                            forgetDialog.name = deviceRow.modelData.name
                            forgetDialog.open()
                        }
                    }
                }
            }

            Button {
                Layout.fillWidth: true
                text: qsTr("Synchroniser maintenant")
                icon.source: Theme.icon("sync")
                highlighted: true
                enabled: Sync.active && !Sync.syncing
                onClicked: Sync.syncNow()
            }
            Label {
                Layout.fillWidth: true
                visible: Sync.message.length > 0
                text: Sync.message
                color: Theme.warning
                wrapMode: Text.WordWrap
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Associer un autre appareil")
                icon.source: Theme.icon("qr_code")
                onClicked: page.stack.push(hostComponent)
            }
        }

        // --- This device ------------------------------------------------------------------------
        SectionCard {
            visible: Sync.configured
            title: qsTr("Cet appareil")

            TextField {
                id: nameField
                Layout.fillWidth: true
                placeholderText: qsTr("Nom de cet appareil")
                text: Sync.deviceName
                maximumLength: 40
                onEditingFinished: {
                    if (text.trim().length > 0 && text !== Sync.deviceName)
                        Sync.deviceName = text.trim()
                }
            }
            Switch {
                Layout.fillWidth: true
                text: qsTr("Synchroniser automatiquement")
                checked: Sync.autoSync
                onToggled: Sync.autoSync = checked
            }
            Label {
                Layout.fillWidth: true
                text: Sync.autoSync
                      ? qsTr("Les changements partent dès qu'un autre appareil associé est présent sur le réseau.")
                      : qsTr("Les changements ne partent qu'avec « Synchroniser maintenant ».")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Quitter la synchronisation")
                icon.source: Theme.icon("warning")
                onClicked: leaveDialog.open()
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Appareil perdu ? Son coffre reste protégé par son mot de passe maître. Pour lui retirer aussi la synchronisation, quittez-la sur tous vos appareils puis associez-les à nouveau entre eux : une nouvelle clé sera créée.")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }
    }

    ConfirmDialog {
        id: leaveDialog
        title: qsTr("Quitter la synchronisation ?")
        text: qsTr("Cet appareil ne se synchronisera plus. Ses identifiants restent dans son coffre, et les autres appareils continuent de se synchroniser entre eux.")
        acceptText: qsTr("Quitter")
        destructive: true
        onAccepted: {
            if (Sync.leaveGroup())
                page.toast(qsTr("Cet appareil ne se synchronise plus."))
        }
    }

    ConfirmDialog {
        id: forgetDialog
        property string device
        property string name
        title: qsTr("Retirer « %1 » ?").arg(name)
        text: qsTr("Il disparaît de cette liste, mais garde la clé du groupe : s'il revient sur le réseau, il se synchronisera de nouveau. Pour l'exclure, voir « Appareil perdu ? ».")
        acceptText: qsTr("Retirer")
        onAccepted: Sync.forgetDevice(device)
    }
}
