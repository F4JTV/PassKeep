import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Asks for a password: an existing one (choosing: false) or a new one, typed twice.
Dialog {
    id: dialog

    property alias text: message.text
    property bool choosing: false
    property string acceptText: qsTr("Valider")

    readonly property bool valid: choosing
                                  ? first.text.length >= 8 && first.text === second.text
                                  : first.text.length > 0

    signal submitted(string password)

    function submit() {
        if (!valid)
            return
        var password = first.text
        first.text = ""
        second.text = ""
        close()
        submitted(password)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(460, parent.width - 32)
    modal: true
    focus: true

    onAboutToShow: {
        first.text = ""
        second.text = ""
        first.revealed = false
        second.revealed = false
    }
    onOpened: first.forceActiveFocus()
    onClosed: {
        first.text = ""
        second.text = ""
    }

    ColumnLayout {
        width: parent.width
        spacing: 10

        Label {
            id: message
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.WordWrap
        }
        PasswordField {
            id: first
            Layout.fillWidth: true
            placeholderText: dialog.choosing ? qsTr("Nouveau mot de passe") : qsTr("Mot de passe")
            onAccepted: dialog.choosing ? second.forceActiveFocus() : dialog.submit()
        }
        StrengthBar {
            Layout.fillWidth: true
            visible: dialog.choosing && first.text.length > 0
            password: first.text
        }
        PasswordField {
            id: second
            Layout.fillWidth: true
            visible: dialog.choosing
            placeholderText: qsTr("Confirmation")
            onAccepted: dialog.submit()
        }
        Label {
            Layout.fillWidth: true
            visible: dialog.choosing && first.text.length > 0
                     && (first.text.length < 8 || (second.text.length > 0 && first.text !== second.text))
            text: first.text.length < 8 ? qsTr("Au moins 8 caractères.") : qsTr("Les deux mots de passe sont différents.")
            color: Theme.danger
            font.pixelSize: 12
        }
    }

    footer: DialogButtonBox {
        Button {
            text: qsTr("Annuler")
            flat: true
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            text: dialog.acceptText
            flat: true
            enabled: dialog.valid
            onClicked: dialog.submit()
        }
    }
}
