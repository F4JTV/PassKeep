import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Question with two buttons. With confirmWord set, the user must type it to confirm.
Dialog {
    id: dialog

    property alias text: message.text
    property string acceptText: qsTr("Confirmer")
    property string rejectText: qsTr("Annuler")
    property bool destructive: false
    property string confirmWord
    property bool showReject: true

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(460, parent.width - 32)
    modal: true
    focus: true
    onAboutToShow: typed.text = ""

    ColumnLayout {
        width: parent.width
        spacing: 12

        Label {
            id: message
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
        TextField {
            id: typed
            Layout.fillWidth: true
            visible: dialog.confirmWord.length > 0
            placeholderText: qsTr("Tapez %1").arg(dialog.confirmWord)
            inputMethodHints: Qt.ImhNoPredictiveText
        }
    }

    footer: DialogButtonBox {
        Button {
            text: dialog.rejectText
            flat: true
            visible: dialog.showReject
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            text: dialog.acceptText
            flat: true
            enabled: dialog.confirmWord.length === 0 || typed.text.trim().toUpperCase() === dialog.confirmWord
            Material.foreground: dialog.destructive ? Theme.danger : Material.accent
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
    }
}
