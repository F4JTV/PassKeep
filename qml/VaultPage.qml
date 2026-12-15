import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Controls.impl
import QtQuick.Layouts
import Passkeep.Core

// Unlocked vault: search, list of identifiers, access to the generator and the settings.
Page {
    id: page

    property StackView stack
    readonly property int bottomOverlay: ApplicationWindow.window ? ApplicationWindow.window.bottomOverlay : 0

    function openEntry(id) {
        stack.push(entryViewComponent, { "entryId": id })
    }

    function addEntry() {
        stack.push(entryEditComponent, { "entryId": "" })
    }

    function openSettings() {
        stack.push(settingsComponent)
    }

    header: AppToolBar {
        title: "Passkeep"
        subtitle: Vault.count === 0 ? qsTr("Coffre vide")
                : (Vault.count === 1 ? qsTr("1 identifiant") : qsTr("%1 identifiants").arg(Vault.count))

        // Sync: spins while a sync runs; a click syncs now, a long press opens the sync page.
        ToolButton {
            id: syncButton
            visible: Sync.configured
            icon.source: Theme.icon("sync")
            Accessible.name: Sync.syncing ? qsTr("Synchronisation en cours") : qsTr("Synchroniser maintenant")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: Sync.syncNow()
            onPressAndHold: page.stack.push(syncComponent)

            RotationAnimator on rotation {
                running: Sync.syncing
                from: 360
                to: 0
                duration: 1200
                loops: Animation.Infinite
                onStopped: syncButton.rotation = 0
            }
        }
        ToolButton {
            icon.source: Theme.icon("dice")
            Accessible.name: qsTr("Générateur de mots de passe")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: page.stack.push(generatorComponent)
        }
        ToolButton {
            icon.source: Theme.icon("settings")
            Accessible.name: qsTr("Paramètres")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: page.openSettings()
        }
        ToolButton {
            icon.source: Theme.icon("lock")
            Accessible.name: qsTr("Verrouiller")
            ToolTip.visible: hovered
            ToolTip.text: Accessible.name
            onClicked: Vault.lock()
        }
    }

    Component {
        id: entryViewComponent
        EntryViewPage {
            stack: page.stack
        }
    }
    Component {
        id: entryEditComponent
        EntryEditPage {
            stack: page.stack
        }
    }
    Component {
        id: generatorComponent
        GeneratorPage {
            stack: page.stack
        }
    }
    Component {
        id: settingsComponent
        SettingsPage {
            stack: page.stack
        }
    }
    Component {
        id: syncComponent
        SyncPage {
            stack: page.stack
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Search and filters.
        Pane {
            Layout.fillWidth: true
            visible: Vault.count > 0
            padding: 8
            leftPadding: 12 + App.safeLeft
            rightPadding: 12 + App.safeRight
            Material.elevation: 1

            ColumnLayout {
                width: parent.width
                spacing: 4

                TextField {
                    id: searchField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Rechercher un service, un identifiant, une adresse…")
                    inputMethodHints: Qt.ImhNoPredictiveText
                    leftPadding: 36
                    rightPadding: clearButton.visible ? clearButton.width : 8
                    text: Vault.entries.search
                    onTextChanged: Vault.entries.search = text

                    IconImage {
                        anchors.left: parent.left
                        anchors.leftMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        source: Theme.icon("search")
                        sourceSize: Qt.size(22, 22)
                        color: Material.hintTextColor
                        Accessible.ignored: true
                    }
                    ToolButton {
                        id: clearButton
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: searchField.text.length > 0
                        focusPolicy: Qt.NoFocus
                        icon.source: Theme.icon("clear")
                        Accessible.name: qsTr("Effacer la recherche")
                        onClicked: searchField.clear()
                    }
                }

                // Audit filters, when some passwords are weak or reused.
                TabBar {
                    id: filterBar
                    Layout.fillWidth: true
                    visible: Vault.weakCount > 0 || Vault.reusedCount > 0
                    currentIndex: Vault.entries.mode
                    Material.background: "transparent"
                    onCurrentIndexChanged: Vault.entries.mode = currentIndex

                    TabButton {
                        text: qsTr("Tous")
                    }
                    TabButton {
                        text: qsTr("Faibles (%1)").arg(Vault.weakCount)
                    }
                    TabButton {
                        text: qsTr("Réutilisés (%1)").arg(Vault.reusedCount)
                    }
                }
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: Vault.entries
            boundsBehavior: Flickable.StopAtBounds
            footer: Item {
                width: 1
                height: 88 + App.safeBottom + page.bottomOverlay
            }
            ScrollBar.vertical: ScrollBar {}
            delegate: EntryDelegate {
                onOpened: function(id) { page.openEntry(id) }
            }

            // Empty vault, or nothing matches the search.
            ColumnLayout {
                anchors.centerIn: parent
                width: Math.min(360, parent.width - 48)
                visible: list.count === 0
                spacing: 12

                Image {
                    Layout.alignment: Qt.AlignHCenter
                    source: Theme.icon("passkeep")
                    sourceSize: Qt.size(72, 72)
                    opacity: 0.85
                    visible: Vault.count === 0
                    Accessible.ignored: true
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: Vault.count === 0 ? qsTr("Votre coffre est vide") : qsTr("Aucun résultat")
                    font.pixelSize: 20
                    wrapMode: Text.WordWrap
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    visible: Vault.count === 0
                    text: qsTr("Ajoutez votre premier identifiant, ou importez ceux d'une sauvegarde ou d'un autre gestionnaire de mots de passe.")
                    color: Material.secondaryTextColor
                    wrapMode: Text.WordWrap
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    visible: Vault.count === 0
                    text: qsTr("Ajouter un identifiant")
                    highlighted: true
                    onClicked: page.addEntry()
                }
                Button {
                    Layout.alignment: Qt.AlignHCenter
                    visible: Vault.count === 0
                    text: qsTr("Importer…")
                    flat: true
                    onClicked: page.openSettings()
                }
            }
        }
    }

    RoundButton {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 20 + App.safeRight
        anchors.bottomMargin: 20 + App.safeBottom + page.bottomOverlay
        visible: Vault.count > 0
        width: 60
        height: 60
        highlighted: true
        icon.source: Theme.icon("add")
        icon.width: 28
        icon.height: 28
        Material.elevation: 6
        Accessible.name: qsTr("Ajouter un identifiant")
        onClicked: page.addEntry()
    }

    Shortcut {
        sequences: [StandardKey.Find]
        onActivated: searchField.forceActiveFocus()
    }
    Shortcut {
        sequences: [StandardKey.New]
        onActivated: page.addEntry()
    }
}
