import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtMultimedia
import Passkeep.Core

// Camera viewfinder that reads the QR code shown by a site when two-factor authentication is
// switched on. Only built where the camera scanner is (Android).
Page {
    id: page

    property StackView stack
    readonly property bool hasCamera: devices.videoInputs.length > 0
    readonly property bool granted: QrCamera.permission === QrCamera.Granted

    // A two-factor key was read; the page closes itself.
    signal scanned(string text)

    function backCamera() {
        var inputs = devices.videoInputs
        for (var i = 0; i < inputs.length; ++i) {
            if (inputs[i].position === CameraDevice.BackFace)
                return inputs[i]
        }
        return devices.defaultVideoInput
    }

    // The permission dialog of Android must not lock the vault.
    Component.onCompleted: {
        AutoLock.inhibit()
        QrCamera.requestPermission()
    }
    Component.onDestruction: {
        QrCamera.watch(null)
        AutoLock.release()
    }

    header: AppToolBar {
        title: qsTr("Scanner le QR code")
        showBack: true
        onBackClicked: page.stack.pop()

        ToolButton {
            visible: camera.active && camera.isTorchModeSupported(Camera.TorchOn)
            checkable: true
            checked: camera.torchMode === Camera.TorchOn
            icon.source: Theme.icon("flash_on")
            Accessible.name: checked ? qsTr("Éteindre la lampe") : qsTr("Allumer la lampe")
            onClicked: camera.torchMode = checked ? Camera.TorchOn : Camera.TorchOff
        }
    }

    MediaDevices {
        id: devices
    }

    CaptureSession {
        camera: Camera {
            id: camera
            cameraDevice: page.backCamera()
            active: page.granted && page.hasCamera && page.StackView.status === StackView.Active
                    && Qt.application.state === Qt.ApplicationActive
            // QR codes are read up close; ignored by cameras without this mode.
            focusMode: Camera.FocusModeAutoNear
        }
        videoOutput: viewfinder
    }

    Connections {
        target: QrCamera
        function onFound(text) {
            page.scanned(text)
            page.stack.pop()
        }
    }

    background: Rectangle {
        color: "black"
    }

    VideoOutput {
        id: viewfinder
        anchors.fill: parent
        visible: camera.active
        fillMode: VideoOutput.PreserveAspectCrop
        Component.onCompleted: QrCamera.watch(viewfinder.videoSink)
    }

    // Square with corner marks where the code should be.
    Item {
        id: target
        visible: camera.active
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -24
        width: Math.min(parent.width, parent.height) * 0.68
        height: width
        Accessible.ignored: true

        Repeater {
            model: 4
            Item {
                id: corner
                required property int index
                readonly property bool atRight: index === 1 || index === 2
                readonly property bool atBottom: index >= 2
                x: atRight ? target.width - width : 0
                y: atBottom ? target.height - height : 0
                width: 36
                height: 36
                Rectangle {
                    y: corner.atBottom ? corner.height - height : 0
                    width: corner.width
                    height: 4
                    radius: 2
                    color: Theme.accent
                }
                Rectangle {
                    x: corner.atRight ? corner.width - width : 0
                    width: 4
                    height: corner.height
                    radius: 2
                    color: Theme.accent
                }
            }
        }
    }

    Pane {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 16
        anchors.bottomMargin: 16 + App.safeBottom
        visible: camera.active
        padding: 12
        background: Rectangle {
            radius: 8
            color: Qt.rgba(0, 0, 0, 0.6)
        }

        Label {
            width: parent.width
            text: QrCamera.message.length > 0 ? QrCamera.message
                                              : qsTr("Visez le QR code affiché par le site : il est lu dès qu'il est net.")
            color: QrCamera.message.length > 0 ? Theme.warning : "white"
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
        }
    }

    // No camera, or no permission.
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(360, parent.width - 48)
        visible: !camera.active && (QrCamera.permission === QrCamera.Denied || !page.hasCamera)
        spacing: 16

        Label {
            Layout.fillWidth: true
            text: !page.hasCamera ? qsTr("Aucun appareil photo n'a été trouvé.")
                                  : qsTr("Passkeep n'a pas l'autorisation d'utiliser l'appareil photo. Autorisez-la dans les paramètres d'Android (Applications, Passkeep, Autorisations), ou saisissez la clé à la main.")
            color: "white"
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
        }
        Button {
            Layout.alignment: Qt.AlignHCenter
            visible: page.hasCamera
            text: qsTr("Réessayer")
            onClicked: QrCamera.requestPermission()
        }
    }
}
