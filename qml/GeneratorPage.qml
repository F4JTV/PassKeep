import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Passkeep.Core

// Password generator, alone or to fill the password of an identifier (picking).
Page {
    id: page

    property StackView stack
    property bool picking: false

    signal picked(string password)

    function leave() {
        stack.pop()
    }

    header: AppToolBar {
        title: qsTr("Générateur")
        subtitle: page.picking ? qsTr("Choisissez un mot de passe pour cet identifiant") : ""
        showBack: true
        onBackClicked: page.stack.pop()

        ToolButton {
            visible: page.picking
            icon.source: Theme.icon("check")
            Accessible.name: qsTr("Utiliser ce mot de passe")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            enabled: panel.password.length > 0
            onClicked: {
                page.picked(panel.password)
                page.stack.pop()
            }
        }
    }

    ScrollPage {
        anchors.fill: parent
        extraBottom: ApplicationWindow.window ? ApplicationWindow.window.bottomOverlay : 0

        GeneratorPanel {
            id: panel
            Layout.fillWidth: true
        }

        Button {
            Layout.fillWidth: true
            visible: page.picking
            text: qsTr("Utiliser ce mot de passe")
            highlighted: true
            enabled: panel.password.length > 0
            onClicked: {
                page.picked(panel.password)
                page.stack.pop()
            }
        }
    }
}
