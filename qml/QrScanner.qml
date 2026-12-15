import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import Passkeep.Core

// Reads a QR code from the sources this computer or phone offers: camera (Android), screen
// (Windows, Linux under X11), screenshot on the clipboard, image file. open(item) shows the
// choice under item; the answer comes as finished(result): {ok, kind ("key", "migration" or
// "pairing"), text} or {ok: false, error}.
Item {
    id: scanner

    property StackView stack
    // This scanner asked QrCode for a reading (other pages may use QrCode too).
    property bool waiting: false
    readonly property bool busy: waiting && QrCode.busy

    signal finished(var result)

    function open(item) {
        menu.parent = item
        menu.x = item.width - menu.width
        menu.y = item.height
        menu.open()
    }

    function scanWithCamera() {
        // Only built where the camera scanner is (Android): loaded by name.
        var page = stack.push(Qt.resolvedUrl("QrCameraPage.qml"), { "stack": stack })
        if (page) {
            page.scanned.connect(function(text) {
                var kind = text.indexOf("otpauth-migration:") === 0 ? "migration"
                         : text.indexOf("passkeep-pair:") === 0 ? "pairing" : "key"
                scanner.finished({ "ok": true, "text": text, "kind": kind })
            })
        }
    }

    function readScreen() {
        var w = scanner.ApplicationWindow.window
        if (!w)
            return
        // Passkeep steps aside so that it does not hide the code.
        AutoLock.inhibit()
        screenTimer.target = w
        w.hide()
        screenTimer.start()
    }

    function openImage() {
        imageDialog.nameFilters = App.android ? [] : [qsTr("Images (*.png *.jpg *.jpeg *.bmp *.gif)"), qsTr("Tous les fichiers (*)")]
        AutoLock.inhibit()
        imageDialog.open()
    }

    Connections {
        target: QrCode
        function onFinished(result) {
            if (!scanner.waiting)
                return
            scanner.waiting = false
            scanner.finished(result)
        }
    }

    Timer {
        id: screenTimer
        property Window target
        interval: 400
        onTriggered: {
            scanner.waiting = true
            QrCode.readScreen()
            var w = target
            target = null
            // Back in its previous state (maximised, full screen...).
            w.show()
            w.raise()
            w.requestActivate()
            AutoLock.release()
        }
    }

    FileDialog {
        id: imageDialog
        title: qsTr("Choisir une image du QR code")
        fileMode: FileDialog.OpenFile
        onAccepted: {
            AutoLock.release()
            scanner.waiting = true
            QrCode.readFile(selectedFile)
        }
        onRejected: AutoLock.release()
    }

    Menu {
        id: menu
        width: Math.min(320, scanner.ApplicationWindow.window ? scanner.ApplicationWindow.window.width - 32 : 320)

        MenuItem {
            text: qsTr("Scanner avec l'appareil photo")
            visible: QrCode.cameraAvailable
            height: visible ? implicitHeight : 0
            onTriggered: scanner.scanWithCamera()
        }
        MenuItem {
            text: qsTr("Lire le QR code affiché à l'écran")
            visible: QrCode.screenAvailable
            height: visible ? implicitHeight : 0
            onTriggered: scanner.readScreen()
        }
        MenuItem {
            text: qsTr("Coller une capture d'écran")
            visible: !App.android
            height: visible ? implicitHeight : 0
            onTriggered: {
                scanner.waiting = true
                QrCode.readClipboard()
            }
        }
        MenuItem {
            text: App.android ? qsTr("Choisir une capture ou une photo…") : qsTr("Ouvrir une image…")
            onTriggered: scanner.openImage()
        }
    }
}
