import QtQuick
import QtQuick.Controls
import Passkeep.Core

// Password input with a button that shows or hides the characters.
TextField {
    id: field

    property bool revealed: false
    property string showText: qsTr("Afficher le mot de passe")
    property string hideText: qsTr("Masquer le mot de passe")

    echoMode: revealed ? TextInput.Normal : TextInput.Password
    inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase | Qt.ImhSensitiveData
    selectByMouse: true
    rightPadding: eye.width + 4
    // The style's font, or the fixed-width font while the password is shown.
    font.family: revealed ? App.monoFont
                          : (ApplicationWindow.window ? ApplicationWindow.window.font.family : Qt.application.font.family)

    ToolButton {
        id: eye
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        focusPolicy: Qt.NoFocus
        icon.source: Theme.icon(field.revealed ? "visibility_off" : "visibility")
        Accessible.name: field.revealed ? field.hideText : field.showText
        ToolTip.visible: hovered
        ToolTip.text: Accessible.name
        onClicked: field.revealed = !field.revealed
    }
}
