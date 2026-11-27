import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Controls.impl
import QtQuick.Layouts
import Passkeep.Core

// Read-only field of an entry: icon, caption, value, and action buttons on the right.
RowLayout {
    id: fieldRow

    property string iconName
    property string caption
    property string value
    property bool monospace: false
    property bool selectable: true
    default property alias actions: actionsRow.data

    Layout.fillWidth: true
    spacing: 12

    IconImage {
        Layout.alignment: Qt.AlignTop
        Layout.topMargin: 4
        source: Theme.icon(fieldRow.iconName)
        sourceSize: Qt.size(22, 22)
        color: Material.secondaryTextColor
        Accessible.ignored: true
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2

        Label {
            id: captionLabel
            Layout.fillWidth: true
            text: fieldRow.caption
            font.pixelSize: 12
            color: Material.secondaryTextColor
        }
        TextEdit {
            Layout.fillWidth: true
            text: fieldRow.value
            readOnly: true
            selectByMouse: fieldRow.selectable
            wrapMode: TextEdit.Wrap
            color: Material.foreground
            selectionColor: Material.accent
            selectedTextColor: "white"
            font.pixelSize: 16
            font.family: fieldRow.monospace ? App.monoFont : captionLabel.font.family
        }
    }

    RowLayout {
        id: actionsRow
        Layout.alignment: Qt.AlignVCenter
        spacing: 0
    }
}
