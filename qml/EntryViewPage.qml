import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Controls.impl
import QtQuick.Layouts
import Passkeep.Core

// One identifier: fields, copy buttons, password shown on demand.
Page {
    id: page

    property StackView stack
    property string entryId
    property var info: ({})
    // Decrypted only while shown; hidden again after a while.
    property string shownPassword: ""
    property string notesText: ""
    readonly property bool hasPassword: info.hasPassword !== false

    function toast(message) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(message)
    }

    function refresh() {
        info = Vault.entry(entryId)
        notesText = info.hasNotes ? Vault.notes(entryId) : ""
        if (shownPassword.length > 0)
            shownPassword = Vault.password(entryId)
    }

    function togglePassword() {
        if (shownPassword.length > 0) {
            shownPassword = ""
            hideTimer.stop()
        } else {
            shownPassword = Vault.password(entryId)
            hideTimer.restart()
        }
    }

    Component.onCompleted: refresh()

    // Changed or deleted by a sync with another device.
    Connections {
        target: Vault
        function onContentChanged() {
            if (Vault.entry(page.entryId).id === undefined) {
                if (page.StackView.status === StackView.Active) {
                    page.toast(qsTr("Cet identifiant a été supprimé sur un autre appareil."))
                    page.stack.pop()
                }
                return
            }
            page.refresh()
        }
    }

    Component.onDestruction: {
        shownPassword = ""
        notesText = ""
    }

    header: AppToolBar {
        title: page.info.service !== undefined ? page.info.service : ""
        showBack: true
        onBackClicked: page.stack.pop()

        ToolButton {
            icon.source: Theme.icon("edit")
            Accessible.name: qsTr("Modifier")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: {
                var editor = page.stack.push(editComponent, { "entryId": page.entryId })
                editor.saved.connect(page.refresh)
            }
        }
        ToolButton {
            icon.source: Theme.icon("delete")
            Accessible.name: qsTr("Supprimer")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: deleteDialog.open()
        }
    }

    Component {
        id: editComponent
        EntryEditPage {
            stack: page.stack
        }
    }

    Timer {
        id: hideTimer
        interval: 30000
        onTriggered: page.shownPassword = ""
    }

    ScrollPage {
        anchors.fill: parent
        extraBottom: ApplicationWindow.window ? ApplicationWindow.window.bottomOverlay : 0

        RowLayout {
            Layout.fillWidth: true
            spacing: 16

            Avatar {
                size: 56
                letter: page.info.initial !== undefined ? page.info.initial : "?"
                colorIndex: page.info.colorIndex !== undefined ? page.info.colorIndex : 0
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: page.info.service !== undefined ? page.info.service : ""
                    font.pixelSize: 22
                    font.weight: Font.Medium
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.fillWidth: true
                    visible: page.info.modified !== undefined
                    text: page.info.modified !== undefined ? qsTr("Modifié le %1").arg(App.formatDate(page.info.modified)) : ""
                    color: Material.secondaryTextColor
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                }
            }
        }

        SectionCard {
            FieldRow {
                iconName: page.info.identifierType === "email" ? "email" : "person"
                caption: page.info.identifierType === "email" ? qsTr("Adresse mail") : qsTr("Pseudo")
                value: page.info.identifier !== undefined ? page.info.identifier : ""

                ToolButton {
                    icon.source: Theme.icon("copy")
                    Accessible.name: qsTr("Copier l'identifiant")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: Vault.copyIdentifier(page.entryId)
                }
            }

            MenuSeparator { Layout.fillWidth: true }

            FieldRow {
                iconName: "key"
                caption: qsTr("Mot de passe")
                value: !page.hasPassword ? qsTr("Aucun mot de passe enregistré")
                       : page.shownPassword.length > 0 ? page.shownPassword : "••••••••••••"
                monospace: page.shownPassword.length > 0
                selectable: page.shownPassword.length > 0

                ToolButton {
                    visible: page.hasPassword
                    icon.source: Theme.icon(page.shownPassword.length > 0 ? "visibility_off" : "visibility")
                    Accessible.name: page.shownPassword.length > 0 ? qsTr("Masquer") : qsTr("Afficher")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: page.togglePassword()
                }
                ToolButton {
                    visible: page.hasPassword
                    icon.source: Theme.icon("copy")
                    Accessible.name: qsTr("Copier le mot de passe")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: Vault.copyPassword(page.entryId)
                }
            }

            StrengthBar {
                Layout.fillWidth: true
                Layout.leftMargin: 34
                password: page.shownPassword
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 34
                visible: page.hasPassword && page.shownPassword.length === 0 && page.info.strengthLabel !== undefined
                text: qsTr("Robustesse : %1").arg(page.info.strengthLabel)
                color: page.info.strength <= 1 ? Theme.strengthColor(page.info.strength) : Material.secondaryTextColor
                font.pixelSize: 12
            }
            Label {
                Layout.fillWidth: true
                Layout.leftMargin: 34
                visible: page.info.reused === true
                text: qsTr("Ce mot de passe sert aussi pour d'autres identifiants du coffre : s'il fuit, tous ces comptes sont exposés.")
                color: Theme.warning
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            MenuSeparator {
                Layout.fillWidth: true
                visible: totpRow.visible
            }

            RowLayout {
                id: totpRow
                Layout.fillWidth: true
                visible: page.info.hasTotp === true
                spacing: 12

                IconImage {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 4
                    source: Theme.icon("otp")
                    sourceSize: Qt.size(22, 22)
                    color: Material.secondaryTextColor
                    Accessible.ignored: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Code de double authentification")
                        font.pixelSize: 12
                        color: Material.secondaryTextColor
                        wrapMode: Text.WordWrap
                    }
                    TotpCode {
                        Layout.fillWidth: true
                        entryId: page.info.hasTotp === true ? page.entryId : ""
                        active: totpRow.visible && page.StackView.status === StackView.Active
                                && Qt.application.state === Qt.ApplicationActive
                        onActivated: Vault.copyTotp(page.entryId)
                    }
                }
                ToolButton {
                    Layout.alignment: Qt.AlignVCenter
                    icon.source: Theme.icon("copy")
                    Accessible.name: qsTr("Copier le code")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: Vault.copyTotp(page.entryId)
                }
            }

            MenuSeparator {
                Layout.fillWidth: true
                visible: urlRow.visible
            }

            FieldRow {
                id: urlRow
                visible: page.info.url !== undefined && page.info.url.length > 0
                iconName: "link"
                caption: qsTr("Adresse du site")
                value: page.info.url !== undefined ? page.info.url : ""

                ToolButton {
                    icon.source: Theme.icon("open")
                    Accessible.name: qsTr("Ouvrir dans le navigateur")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: App.openUrl(page.info.url)
                }
            }

            MenuSeparator {
                Layout.fillWidth: true
                visible: notesRow.visible
            }

            FieldRow {
                id: notesRow
                visible: page.notesText.length > 0
                iconName: "info"
                caption: qsTr("Notes")
                value: page.notesText
            }
        }

        Label {
            Layout.fillWidth: true
            visible: page.info.created !== undefined
            text: page.info.created !== undefined ? qsTr("Créé le %1").arg(App.formatDate(page.info.created)) : ""
            color: Material.secondaryTextColor
            font.pixelSize: 12
            horizontalAlignment: Text.AlignHCenter
        }
    }

    ConfirmDialog {
        id: deleteDialog
        title: qsTr("Supprimer cet identifiant ?")
        text: (Sync.configured ? qsTr("« %1 » (%2) sera définitivement supprimé du coffre, et de vos appareils synchronisés.")
                              : qsTr("« %1 » (%2) sera définitivement supprimé du coffre."))
              .arg(page.info.service !== undefined ? page.info.service : "")
              .arg(page.info.identifier !== undefined ? page.info.identifier : "")
        acceptText: qsTr("Supprimer")
        destructive: true
        onAccepted: {
            if (Vault.deleteEntry(page.entryId)) {
                page.toast(qsTr("Identifiant supprimé."))
                page.stack.pop()
            }
        }
    }
}
