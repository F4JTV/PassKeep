import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Controls.impl
import QtQuick.Layouts
import Passkeep.Core

// One line of the vault list: service, identifier, warnings and quick copy buttons (identifier,
// password, and two-factor code when the entry has a key).
ItemDelegate {
    id: row

    required property string entryId
    required property string service
    required property string identifier
    required property string identifierType
    required property int strength
    required property bool reused
    required property bool hasTotp
    required property bool hasPassword
    required property string initial
    required property int colorIndex

    signal opened(string id)

    width: ListView.view ? ListView.view.width : implicitWidth
    leftPadding: Theme.margin + App.safeLeft
    rightPadding: 4 + App.safeRight
    topPadding: 8
    bottomPadding: 8
    Accessible.name: service + ", " + identifier
    onClicked: row.opened(row.entryId)

    contentItem: RowLayout {
        spacing: 12

        Avatar {
            letter: row.initial
            colorIndex: row.colorIndex
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            Label {
                Layout.fillWidth: true
                text: row.service
                font.pixelSize: 16
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                IconImage {
                    source: Theme.icon(row.identifierType === "email" ? "email" : "person")
                    sourceSize: Qt.size(14, 14)
                    color: Material.secondaryTextColor
                    Accessible.ignored: true
                }
                Label {
                    Layout.fillWidth: true
                    text: row.identifier.length > 0 ? row.identifier : qsTr("sans identifiant")
                    font.italic: row.identifier.length === 0
                    color: Material.secondaryTextColor
                    elide: Text.ElideRight
                }
            }
            Label {
                visible: row.hasPassword && (row.strength <= 1 || row.reused)
                text: row.reused && row.strength <= 1 ? qsTr("Mot de passe faible et réutilisé")
                    : (row.reused ? qsTr("Mot de passe réutilisé") : qsTr("Mot de passe faible"))
                color: Theme.warning
                font.pixelSize: 12
            }
        }

        ToolButton {
            enabled: row.identifier.length > 0
            icon.source: Theme.icon("person")
            Accessible.name: qsTr("Copier l'identifiant")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: Vault.copyIdentifier(row.entryId)
        }
        ToolButton {
            enabled: row.hasPassword
            icon.source: Theme.icon("key")
            Accessible.name: qsTr("Copier le mot de passe")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: Vault.copyPassword(row.entryId)
        }
        // Kept in place (empty) on the other lines while some entry has a key, so that the
        // buttons stay in columns.
        ToolButton {
            visible: Vault.totpCount > 0
            enabled: row.hasTotp
            opacity: row.hasTotp ? 1 : 0
            Accessible.ignored: !row.hasTotp
            icon.source: Theme.icon("otp")
            Accessible.name: qsTr("Copier le code de double authentification")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: Vault.copyTotp(row.entryId)
        }
    }
}
