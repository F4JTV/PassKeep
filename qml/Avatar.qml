import QtQuick
import QtQuick.Controls

// Round badge with the first letter of a service.
Rectangle {
    id: avatar

    property string letter: "?"
    property int colorIndex: 0
    property int size: 40

    implicitWidth: size
    implicitHeight: size
    radius: size / 2
    color: Theme.avatarColor(colorIndex)
    Accessible.ignored: true

    Label {
        anchors.centerIn: parent
        text: avatar.letter
        color: "white"
        font.pixelSize: avatar.size * 0.45
        font.weight: Font.DemiBold
    }
}
