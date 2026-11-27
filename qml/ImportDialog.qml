import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Summary of the identifiers read from a backup or a CSV file, and what to do with duplicates.
Dialog {
    id: dialog

    property string details
    property bool fromCsv: false

    signal imported(var result)

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(480, parent.width - 32)
    modal: true
    title: qsTr("Importer des identifiants")
    onAboutToShow: skip.checked = true
    onClosed: Vault.cancelImport()

    ColumnLayout {
        width: parent.width
        spacing: 8

        Label {
            Layout.fillWidth: true
            text: Vault.pendingImportCount === 1 ? qsTr("1 identifiant trouvé.")
                                                 : qsTr("%1 identifiants trouvés.").arg(Vault.pendingImportCount)
            font.weight: Font.Medium
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            visible: dialog.details.length > 0
            text: dialog.details
            color: Material.secondaryTextColor
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            visible: Vault.pendingImportDuplicates > 0
            text: Vault.pendingImportDuplicates === 1
                  ? qsTr("1 existe déjà dans le coffre (même service et même identifiant). Pour celui-là :")
                  : qsTr("%1 existent déjà dans le coffre (même service et même identifiant). Pour ceux-là :")
                    .arg(Vault.pendingImportDuplicates)
            wrapMode: Text.WordWrap
        }
        ColumnLayout {
            visible: Vault.pendingImportDuplicates > 0
            spacing: 0
            RadioButton {
                id: skip
                text: qsTr("Garder la version du coffre")
                checked: true
            }
            RadioButton {
                id: replace
                text: qsTr("Prendre la version du fichier")
            }
            RadioButton {
                id: both
                text: qsTr("Garder les deux")
            }
        }
        Label {
            Layout.fillWidth: true
            visible: dialog.fromCsv
            text: qsTr("Après l'importation, supprimez le fichier CSV : il contient vos mots de passe en clair.")
            color: Theme.warning
            wrapMode: Text.WordWrap
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Annuler")
            flat: true
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            text: qsTr("Importer")
            flat: true
            onClicked: {
                var mode = replace.checked ? 1 : (both.checked ? 2 : 0)
                var result = Vault.applyImport(mode)
                dialog.close()
                dialog.imported(result)
            }
        }
    }
}
