import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Generated password and its constraints (saved in the preferences).
ColumnLayout {
    id: panel

    property string password: ""

    function regenerate() {
        password = Generator.generate()
    }

    spacing: Theme.spacing
    Component.onCompleted: regenerate()

    Connections {
        target: Generator
        function onOptionsChanged() {
            panel.regenerate()
        }
    }

    SectionCard {
        title: qsTr("Mot de passe généré")

        Label {
            Layout.fillWidth: true
            visible: Generator.error.length > 0
            text: Generator.error
            color: Theme.danger
            wrapMode: Text.WordWrap
        }
        TextEdit {
            Layout.fillWidth: true
            visible: panel.password.length > 0
            text: panel.password
            readOnly: true
            selectByMouse: true
            wrapMode: TextEdit.WrapAnywhere
            font.family: App.monoFont
            font.pixelSize: 20
            color: Material.foreground
            selectionColor: Material.accent
            selectedTextColor: "white"
        }
        StrengthBar {
            Layout.fillWidth: true
            visible: Generator.error.length === 0
            useBits: true
            bits: Generator.entropy
        }
        RowLayout {
            Layout.fillWidth: true
            Button {
                text: qsTr("Nouveau")
                icon.source: Theme.icon("refresh")
                flat: true
                onClicked: panel.regenerate()
            }
            Item { Layout.fillWidth: true }
            Button {
                text: qsTr("Copier")
                icon.source: Theme.icon("copy")
                flat: true
                enabled: panel.password.length > 0
                onClicked: Clipboard.copyText(panel.password, true)
            }
        }
    }

    SectionCard {
        title: qsTr("Contraintes")

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Longueur")
            }
            SpinBox {
                from: Generator.minLength
                to: Generator.maxLength
                value: Prefs.genLength
                editable: true
                onValueModified: Prefs.genLength = value
            }
        }
        Slider {
            Layout.fillWidth: true
            from: Generator.minLength
            to: 64
            stepSize: 1
            value: Math.min(Prefs.genLength, 64)
            Accessible.name: qsTr("Longueur")
            onMoved: Prefs.genLength = Math.round(value)
        }

        Switch {
            Layout.fillWidth: true
            text: qsTr("Minuscules (a-z)")
            checked: Prefs.genLower
            onToggled: Prefs.genLower = checked
        }
        Switch {
            Layout.fillWidth: true
            text: qsTr("Majuscules (A-Z)")
            checked: Prefs.genUpper
            onToggled: Prefs.genUpper = checked
        }
        Switch {
            Layout.fillWidth: true
            text: qsTr("Chiffres (0-9)")
            checked: Prefs.genDigits
            onToggled: Prefs.genDigits = checked
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            visible: Prefs.genDigits
            Label {
                Layout.fillWidth: true
                text: qsTr("Nombre minimum de chiffres")
                wrapMode: Text.WordWrap
            }
            SpinBox {
                from: 1
                to: 32
                value: Prefs.genMinDigits
                editable: true
                onValueModified: Prefs.genMinDigits = value
            }
        }
        Switch {
            Layout.fillWidth: true
            text: qsTr("Caractères spéciaux")
            checked: Prefs.genSymbols
            onToggled: Prefs.genSymbols = checked
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            visible: Prefs.genSymbols
            Label {
                Layout.fillWidth: true
                text: qsTr("Nombre minimum de caractères spéciaux")
                wrapMode: Text.WordWrap
            }
            SpinBox {
                from: 1
                to: 32
                value: Prefs.genMinSymbols
                editable: true
                onValueModified: Prefs.genMinSymbols = value
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 24
            visible: Prefs.genSymbols
            spacing: 2
            Label {
                text: qsTr("Caractères spéciaux utilisés")
                font.pixelSize: 12
                color: Material.secondaryTextColor
            }
            RowLayout {
                Layout.fillWidth: true
                TextField {
                    id: symbolsField
                    Layout.fillWidth: true
                    text: Prefs.genSymbolSet
                    font.family: App.monoFont
                    inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    onEditingFinished: Prefs.genSymbolSet = text
                }
                ToolButton {
                    icon.source: Theme.icon("history")
                    Accessible.name: qsTr("Jeu de caractères par défaut")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                    onClicked: {
                        Prefs.genSymbolSet = Generator.defaultSymbols
                        symbolsField.text = Generator.defaultSymbols
                    }
                }
            }
        }

        Switch {
            Layout.fillWidth: true
            text: qsTr("Exclure les caractères ambigus (%1)").arg(Generator.ambiguousCharacters.split("").join(" "))
            checked: Prefs.genExcludeAmbiguous
            onToggled: Prefs.genExcludeAmbiguous = checked
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                text: qsTr("Caractères à ne jamais utiliser")
                font.pixelSize: 12
                color: Material.secondaryTextColor
            }
            TextField {
                Layout.fillWidth: true
                text: Prefs.genExcluded
                placeholderText: qsTr("Par exemple : \" ' \\ ou espace")
                font.family: App.monoFont
                inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                onEditingFinished: Prefs.genExcluded = text
            }
        }

        Button {
            Layout.alignment: Qt.AlignRight
            text: qsTr("Réglages par défaut")
            flat: true
            onClicked: {
                Prefs.resetGenerator()
                symbolsField.text = Prefs.genSymbolSet
            }
        }
    }
}
