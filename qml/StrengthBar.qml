import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Five segments and a label: estimated strength of a password, or of the generator settings
// when bits is given (useBits).
ColumnLayout {
    id: meter

    property string password
    property bool useBits: false
    property real bits: 0

    readonly property var info: useBits ? ({ "score": Generator.scoreForBits(bits), "bits": bits, "common": false })
                                        : Generator.strength(password)
    readonly property int score: info.score

    spacing: 4
    visible: useBits || password.length > 0

    RowLayout {
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: 5
            Rectangle {
                required property int index
                Layout.fillWidth: true
                implicitHeight: 5
                radius: 2.5
                color: index <= meter.score ? Theme.strengthColor(meter.score)
                                            : (meter.Material.theme === Material.Dark ? "#40FFFFFF" : "#22000000")
            }
        }
    }

    Label {
        Layout.fillWidth: true
        text: meter.info.common
              ? qsTr("%1 : mot de passe très répandu, facile à deviner").arg(Generator.scoreLabel(meter.score))
              : qsTr("%1 · environ %2 bits d'entropie").arg(Generator.scoreLabel(meter.score)).arg(Math.round(meter.info.bits))
        color: meter.score <= 1 ? Theme.strengthColor(meter.score) : Material.secondaryTextColor
        font.pixelSize: 12
        wrapMode: Text.WordWrap
    }
}
