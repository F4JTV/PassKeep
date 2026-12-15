import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Two-factor (TOTP) code that changes at each period: the digits, the seconds left and a bar
// that empties. Shows the code of a vault entry (entryId) or, in the editor, the code of the key
// being typed (keyText). The key itself never reaches this component for a vault entry.
ColumnLayout {
    id: totp

    property string entryId: ""
    property string keyText: ""
    // Ticks only while shown.
    property bool active: visible
    property real codeSize: 26

    property var current: ({})
    readonly property bool valid: current.ok === true
    property real fraction: 1
    property int secondsLeft: 0
    readonly property bool ending: secondsLeft <= 5

    // The code was clicked or tapped.
    signal activated()

    function fetch() {
        current = entryId.length > 0 ? Vault.totp(entryId) : Vault.checkTotp(keyText)
    }

    function tick() {
        if (!valid)
            return
        var now = Date.now() / 1000
        var period = current.period
        if (Math.floor(now / period) !== current.counter) {
            fetch()
            if (!valid)
                return
            period = current.period
        }
        var left = period - (now % period)
        fraction = left / period
        secondsLeft = Math.ceil(left)
    }

    function refresh() {
        fetch()
        tick()
    }

    onEntryIdChanged: refresh()
    onKeyTextChanged: refresh()
    onActiveChanged: {
        if (active)
            refresh()
    }
    Component.onCompleted: refresh()
    Component.onDestruction: current = ({})

    spacing: 4

    Timer {
        interval: 200
        repeat: true
        running: totp.active && totp.valid
        onTriggered: totp.tick()
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 12

        Label {
            id: codeLabel
            text: totp.valid ? totp.current.display : "––– –––"
            font.family: App.monoFont
            font.pixelSize: totp.codeSize
            font.weight: Font.Medium
            font.letterSpacing: 1
            color: totp.valid && totp.ending ? Theme.warning : Material.foreground
            Accessible.role: Accessible.Button
            Accessible.name: totp.valid ? qsTr("Code %1, valable encore %2 secondes").arg(totp.current.code).arg(totp.secondsLeft)
                                        : qsTr("Aucun code")

            TapHandler {
                enabled: totp.valid
                onTapped: totp.activated()
            }
            HoverHandler {
                enabled: totp.valid
                cursorShape: Qt.PointingHandCursor
            }
        }
        Label {
            Layout.fillWidth: true
            visible: totp.valid
            text: qsTr("%1 s").arg(totp.secondsLeft)
            color: totp.ending ? Theme.warning : Material.secondaryTextColor
            font.pixelSize: 13
            Accessible.ignored: true
        }
    }

    ProgressBar {
        Layout.fillWidth: true
        Layout.maximumWidth: 240
        visible: totp.valid
        from: 0
        to: 1
        value: totp.fraction
        Material.accent: totp.ending ? Theme.warning : totp.Material.accent
        Accessible.ignored: true
    }
}
