import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Tool bar of every page; it extends under the Android status bar.
ToolBar {
    id: bar

    property string title
    property string subtitle
    property bool showBack: false
    default property alias actions: actionsRow.data

    signal backClicked()

    Material.background: Theme.toolbar
    Material.foreground: "white"
    Material.elevation: 2
    topPadding: App.safeTop
    leftPadding: App.safeLeft + 4
    rightPadding: App.safeRight + 4

    RowLayout {
        anchors.fill: parent
        spacing: 0

        ToolButton {
            visible: bar.showBack
            icon.source: Theme.icon("back")
            Accessible.name: qsTr("Retour")
            onClicked: bar.backClicked()
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: bar.showBack ? 4 : 12
            spacing: 0

            Label {
                Layout.fillWidth: true
                text: bar.title
                font.pixelSize: 20
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                visible: bar.subtitle.length > 0
                text: bar.subtitle
                font.pixelSize: 12
                opacity: 0.8
                elide: Text.ElideRight
            }
        }

        RowLayout {
            id: actionsRow
            spacing: 0
        }
    }
}
