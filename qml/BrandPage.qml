import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Dark page with the logo and a card: creation and unlocking of the vault.
Page {
    id: page

    property string heading
    property string subheading
    default property alias content: card.content
    property alias footerText: footerLabel.text

    background: Rectangle {
        gradient: Gradient {
            GradientStop { position: 0.0; color: Theme.toolbar }
            GradientStop { position: 1.0; color: Theme.toolbarDark }
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        anchors.topMargin: App.safeTop
        anchors.bottomMargin: App.safeBottom
        anchors.leftMargin: App.safeLeft
        anchors.rightMargin: App.safeRight
        contentWidth: width
        contentHeight: Math.max(height, column.implicitHeight + 48)
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: column
            width: Math.min(440, flick.width - 32)
            x: (flick.width - width) / 2
            y: Math.max(24, (flick.contentHeight - implicitHeight) / 2)
            spacing: 16

            Image {
                Layout.alignment: Qt.AlignHCenter
                source: Theme.icon("passkeep")
                sourceSize: Qt.size(88, 88)
                Accessible.ignored: true
            }
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: page.heading
                color: "white"
                font.pixelSize: 26
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: text.length > 0
                horizontalAlignment: Text.AlignHCenter
                text: page.subheading
                color: "#CCFFFFFF"
                wrapMode: Text.WordWrap
            }
            SectionCard {
                id: card
                Layout.topMargin: 8
                Material.elevation: 6
                padding: 20
            }
            Label {
                id: footerLabel
                Layout.fillWidth: true
                visible: text.length > 0
                horizontalAlignment: Text.AlignHCenter
                color: "#99FFFFFF"
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }
    }
}
