pragma Singleton
import QtQuick

QtObject {
    // Brand colours: dark blue bars, teal accent.
    readonly property color toolbar: "#1B4166"
    readonly property color toolbarDark: "#0F2A44"
    readonly property color primary: "#1B4166"
    readonly property color accent: "#14B8A6"
    readonly property color danger: "#D32F2F"
    readonly property color warning: "#F57C00"
    readonly property color success: "#2E7D32"

    readonly property int margin: 16
    readonly property int spacing: 12
    readonly property int radius: 10
    readonly property int maxContentWidth: 720

    readonly property var avatarColors: ["#1E88E5", "#8E24AA", "#00897B", "#F4511E",
                                         "#3949AB", "#C0CA33", "#D81B60", "#6D4C41"]
    readonly property var strengthColors: ["#D32F2F", "#F57C00", "#FBC02D", "#7CB342", "#2E7D32"]

    function icon(name) {
        return "qrc:/qt/qml/Passkeep/icons/" + name + ".svg"
    }

    function avatarColor(index) {
        return avatarColors[Math.abs(index) % avatarColors.length]
    }

    function strengthColor(score) {
        return strengthColors[Math.max(0, Math.min(4, score))]
    }
}
