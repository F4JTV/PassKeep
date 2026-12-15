import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Controls.impl
import QtQuick.Layouts
import Passkeep.Core

// Fingerprint prompt drawn by the application (Linux: fprintd has no window of its own).
Popup {
    id: prompt

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(360, parent.width - 48)
    modal: true
    closePolicy: Popup.CloseOnEscape
    padding: 24
    onClosed: {
        if (Biometrics.promptActive)
            Biometrics.cancelPrompt()
    }

    Connections {
        target: Biometrics
        function onPromptChanged() {
            if (Biometrics.promptActive)
                prompt.open()
            else
                prompt.close()
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: 14

        IconImage {
            Layout.alignment: Qt.AlignHCenter
            source: Theme.icon("fingerprint")
            sourceSize: Qt.size(64, 64)
            color: Material.accent
            Accessible.ignored: true
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Empreinte digitale")
            font.pixelSize: 18
            font.weight: Font.Medium
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: Biometrics.promptMessage
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Annuler")
            flat: true
            onClicked: Biometrics.cancelPrompt()
        }
    }
}
