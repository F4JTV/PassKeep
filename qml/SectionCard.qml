import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Titled card grouping related settings or fields.
Pane {
    id: card

    property string title
    property string subtitle
    default property alias content: inner.data

    Layout.fillWidth: true
    Material.elevation: 1
    padding: 16

    ColumnLayout {
        width: parent.width
        spacing: 10

        Label {
            Layout.fillWidth: true
            visible: card.title.length > 0
            text: card.title
            font.pixelSize: 16
            font.weight: Font.DemiBold
            color: Material.accent
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            visible: card.subtitle.length > 0
            text: card.subtitle
            color: Material.secondaryTextColor
            wrapMode: Text.WordWrap
        }
        ColumnLayout {
            id: inner
            Layout.fillWidth: true
            spacing: 10
        }
    }
}
