import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Passkeep.Core

// Scrollable column, centred and limited in width on large screens.
Flickable {
    id: flick

    default property alias content: column.data
    property int maxWidth: Theme.maxContentWidth
    property int extraBottom: 0

    clip: true
    contentWidth: width
    contentHeight: column.implicitHeight + 2 * Theme.margin + App.safeBottom + extraBottom
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    ColumnLayout {
        id: column
        width: Math.min(flick.maxWidth, flick.width - 2 * Theme.margin - App.safeLeft - App.safeRight)
        x: Math.max(Theme.margin + App.safeLeft, (flick.width - width) / 2)
        y: Theme.margin
        spacing: Theme.spacing
    }
}
