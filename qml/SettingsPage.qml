import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts
import Passkeep.Core

// Security, backup and transfer, appearance, about.
Page {
    id: page

    property StackView stack
    // Encrypted backup: password chosen before the file.
    property string backupPassword: ""
    property url chosenFile

    function toast(message) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(message)
    }

    function alert(title, message) {
        var w = ApplicationWindow.window
        if (w)
            w.alert(title, message)
    }

    // One file dialog for the four transfers. The automatic lock waits while it is open: on
    // Android the system file picker sends the application to the background.
    function chooseFile(purpose, save, suffix, filter, suggestedName) {
        fileDialog.purpose = purpose
        fileDialog.fileMode = save ? FileDialog.SaveFile : FileDialog.OpenFile
        fileDialog.nameFilters = App.android ? [] : [filter, qsTr("Tous les fichiers (*)")]
        fileDialog.defaultSuffix = suffix
        var folder = App.documentsFolder()
        if (!App.android && folder.toString().length > 0) {
            fileDialog.currentFolder = folder
            if (save)
                fileDialog.selectedFile = App.documentsFile(suggestedName)
        }
        AutoLock.inhibit()
        fileDialog.open()
        // The non-native dialog of Qt 6.4 lists the previous folder until the folder changes again.
        if (!App.android && folder.toString().length > 0)
            Qt.callLater(function() { fileDialog.currentFolder = folder })
    }

    function fileChosen(purpose, file) {
        chosenFile = file
        if (purpose === "exportBackup") {
            Vault.exportBackup(file, backupPassword)
            backupPassword = ""
        } else if (purpose === "exportCsv") {
            Vault.exportCsv(file)
        } else if (purpose === "importBackup") {
            importPasswordDialog.open()
        } else if (purpose === "importCsv") {
            importDialog.fromCsv = true
            Vault.readCsv(file)
        }
    }

    function importSummary(result) {
        var parts = []
        if (result.added > 0)
            parts.push(result.added === 1 ? qsTr("1 ajouté") : qsTr("%1 ajoutés").arg(result.added))
        if (result.replaced > 0)
            parts.push(result.replaced === 1 ? qsTr("1 remplacé") : qsTr("%1 remplacés").arg(result.replaced))
        if (result.skipped > 0)
            parts.push(result.skipped === 1 ? qsTr("1 ignoré") : qsTr("%1 ignorés").arg(result.skipped))
        return parts.length > 0 ? qsTr("Importation terminée : %1.").arg(parts.join(", ")) : qsTr("Rien à importer.")
    }

    Component.onDestruction: backupPassword = ""

    header: AppToolBar {
        title: qsTr("Paramètres")
        showBack: true
        onBackClicked: page.stack.pop()
    }

    Component {
        id: changePasswordComponent
        ChangePasswordPage {
            stack: page.stack
        }
    }

    Component {
        id: syncComponent
        SyncPage {
            stack: page.stack
        }
    }

    Component {
        id: googleImportComponent
        GoogleImportPage {
            stack: page.stack
        }
    }

    Connections {
        target: Biometrics
        function onEnableFinished(ok, message) {
            if (ok)
                page.toast(qsTr("Déverrouillage avec %1 activé.").arg(Biometrics.methodName))
            else if (message.length > 0)
                page.alert(qsTr("Biométrie non activée"), message)
        }
    }

    Connections {
        target: Vault
        function onExportFinished(ok, message) {
            if (ok)
                page.toast(message)
            else
                page.alert(qsTr("Exportation impossible"), message)
        }
        function onImportReady(ok, message) {
            if (!ok) {
                page.alert(qsTr("Importation impossible"), message)
                return
            }
            importDialog.details = message
            importDialog.open()
        }
    }

    ScrollPage {
        anchors.fill: parent
        extraBottom: ApplicationWindow.window ? ApplicationWindow.window.bottomOverlay : 0

        SectionCard {
            title: qsTr("Synchronisation")
            subtitle: Sync.configured
                      ? (Sync.devices.length === 0 ? qsTr("Activée, sans autre appareil associé pour l'instant.")
                                                   : qsTr("Activée avec %1 appareil(s), en réseau local.").arg(Sync.devices.length))
                      : qsTr("Retrouvez vos identifiants sur vos autres appareils (Windows, Ubuntu, Android), directement par votre réseau local.")

            Button {
                Layout.fillWidth: true
                text: Sync.configured ? qsTr("Gérer la synchronisation") : qsTr("Configurer la synchronisation")
                icon.source: Theme.icon("sync")
                onClicked: page.stack.push(syncComponent)
            }
        }

        SectionCard {
            title: qsTr("Déverrouillage du coffre")
            visible: Biometrics.supported

            RadioButton {
                Layout.fillWidth: true
                text: qsTr("Mot de passe maître")
                checkable: false
                checked: !Biometrics.enabled
                enabled: !Biometrics.busy
                onClicked: {
                    if (!Biometrics.enabled)
                        return
                    Biometrics.disable()
                    page.toast(qsTr("Déverrouillage par mot de passe maître uniquement."))
                }
            }
            RadioButton {
                id: biometricChoice
                Layout.fillWidth: true
                text: Biometrics.choiceLabel
                checkable: false
                checked: Biometrics.enabled
                enabled: (Biometrics.available || Biometrics.enabled) && !Biometrics.busy
                onClicked: {
                    if (!Biometrics.enabled)
                        Biometrics.enable()
                }
                contentItem: Label {
                    leftPadding: biometricChoice.indicator.width + biometricChoice.spacing
                    text: biometricChoice.text
                    wrapMode: Text.WordWrap
                    verticalAlignment: Text.AlignVCenter
                    opacity: biometricChoice.enabled ? 1 : 0.5
                }
            }
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                visible: Biometrics.busy
                running: visible
            }
            Label {
                Layout.fillWidth: true
                visible: !Biometrics.available && !Biometrics.enabled
                text: Biometrics.unavailableReason
                color: Theme.warning
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: Biometrics.explanation
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }

        SectionCard {
            title: qsTr("Sécurité")

            Label {
                text: qsTr("Verrouillage automatique sans activité")
            }
            ComboBox {
                id: autoLockBox
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: [
                    { "value": 1, "text": qsTr("Après 1 minute") },
                    { "value": 2, "text": qsTr("Après 2 minutes") },
                    { "value": 5, "text": qsTr("Après 5 minutes") },
                    { "value": 10, "text": qsTr("Après 10 minutes") },
                    { "value": 15, "text": qsTr("Après 15 minutes") },
                    { "value": 30, "text": qsTr("Après 30 minutes") },
                    { "value": 60, "text": qsTr("Après 1 heure") },
                    { "value": 0, "text": qsTr("Jamais") }
                ]
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(Prefs.autoLockMinutes))
                onActivated: Prefs.autoLockMinutes = currentValue
            }

            Label {
                Layout.topMargin: 4
                text: qsTr("Effacement du presse-papiers après une copie")
            }
            ComboBox {
                Layout.fillWidth: true
                textRole: "text"
                valueRole: "value"
                model: [
                    { "value": 10, "text": qsTr("Après 10 secondes") },
                    { "value": 20, "text": qsTr("Après 20 secondes") },
                    { "value": 30, "text": qsTr("Après 30 secondes") },
                    { "value": 60, "text": qsTr("Après 1 minute") },
                    { "value": 120, "text": qsTr("Après 2 minutes") },
                    { "value": 300, "text": qsTr("Après 5 minutes") },
                    { "value": 0, "text": qsTr("Jamais") }
                ]
                Component.onCompleted: currentIndex = Math.max(0, indexOfValue(Prefs.clipboardSeconds))
                onActivated: Prefs.clipboardSeconds = currentValue
            }

            Switch {
                Layout.fillWidth: true
                text: App.mobile ? qsTr("Verrouiller dès que l'application passe en arrière-plan")
                                 : qsTr("Verrouiller quand la fenêtre est réduite")
                checked: Prefs.lockOnHide
                onToggled: Prefs.lockOnHide = checked
                contentItem: Label {
                    leftPadding: parent.indicator.width + parent.spacing
                    text: parent.text
                    wrapMode: Text.WordWrap
                    verticalAlignment: Text.AlignVCenter
                }
            }

            Button {
                Layout.fillWidth: true
                text: qsTr("Changer le mot de passe maître")
                icon.source: Theme.icon("key")
                onClicked: page.stack.push(changePasswordComponent)
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Verrouiller maintenant")
                icon.source: Theme.icon("lock")
                onClicked: Vault.lock()
            }
        }

        SectionCard {
            title: qsTr("Sauvegarde")
            subtitle: qsTr("Une sauvegarde Passkeep est chiffrée avec le mot de passe de votre choix (le mot de passe maître convient). Elle permet de retrouver vos identifiants sur un autre appareil ou après une réinstallation.")

            Button {
                Layout.fillWidth: true
                text: qsTr("Exporter une sauvegarde chiffrée…")
                icon.source: Theme.icon("upload")
                enabled: Vault.count > 0 && !Vault.busy
                onClicked: exportPasswordDialog.open()
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Importer une sauvegarde…")
                icon.source: Theme.icon("download")
                enabled: !Vault.busy
                onClicked: page.chooseFile("importBackup", false, "passkeep",
                                           qsTr("Sauvegarde Passkeep (*.passkeep *.pkv)"), "")
            }
        }

        SectionCard {
            title: qsTr("Transfert depuis ou vers un autre gestionnaire")
            subtitle: qsTr("Fichiers CSV de Bitwarden, KeePass/KeePassXC, Chrome, Edge, Firefox, LastPass, 1Password, Dashlane, Proton Pass… ou de votre tableur (colonnes name, url, username, password, notes), et comptes de Google Authenticator.")

            Button {
                Layout.fillWidth: true
                text: qsTr("Importer un fichier CSV…")
                icon.source: Theme.icon("download")
                enabled: !Vault.busy
                onClicked: page.chooseFile("importCsv", false, "csv", qsTr("Fichier CSV (*.csv *.txt)"), "")
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Importer depuis Google Authenticator…")
                icon.source: Theme.icon("qr_code")
                enabled: !Vault.busy
                onClicked: page.stack.push(googleImportComponent)
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("Exporter en CSV (non chiffré)…")
                icon.source: Theme.icon("warning")
                enabled: Vault.count > 0 && !Vault.busy
                onClicked: csvWarning.open()
            }
        }

        SectionCard {
            title: qsTr("Apparence")

            RowLayout {
                Layout.fillWidth: true
                spacing: 0
                Repeater {
                    model: [qsTr("Système"), qsTr("Clair"), qsTr("Sombre")]
                    RadioButton {
                        required property int index
                        required property string modelData
                        text: modelData
                        checked: Prefs.theme === index
                        onClicked: Prefs.theme = index
                    }
                }
            }
        }

        SectionCard {
            title: qsTr("À propos")

            Label {
                Layout.fillWidth: true
                text: qsTr("Passkeep %1 · Qt %2").arg(App.version).arg(App.qtVersion)
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Le coffre est chiffré avec XChaCha20-Poly1305 ; la clé est dérivée du mot de passe maître par Argon2id (64 Mio, 3 passes). Bibliothèque : Monocypher. Les mots de passe ne sont déchiffrés en mémoire qu'au moment de les afficher ou de les copier.")
                color: Material.secondaryTextColor
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: !App.android
                text: (App.portable ? qsTr("Mode portable. ") : "") + qsTr("Dossier du coffre : %1").arg(App.dataDir)
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WrapAnywhere
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Logiciel libre sous licence GPL 3.0. Icônes : Material Design (Apache 2.0). Lecture des QR codes : quirc (ISC).")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }
    }

    FileDialog {
        id: fileDialog
        property string purpose
        title: purpose === "exportBackup" ? qsTr("Enregistrer la sauvegarde")
             : purpose === "exportCsv" ? qsTr("Enregistrer le fichier CSV")
             : purpose === "importBackup" ? qsTr("Choisir une sauvegarde Passkeep")
             : qsTr("Choisir un fichier CSV")
        onAccepted: {
            AutoLock.release()
            page.fileChosen(purpose, selectedFile)
        }
        onRejected: {
            AutoLock.release()
            page.backupPassword = ""
        }
    }

    PasswordDialog {
        id: exportPasswordDialog
        title: qsTr("Mot de passe de la sauvegarde")
        text: qsTr("Il sera demandé pour importer la sauvegarde. Vous pouvez reprendre votre mot de passe maître.")
        choosing: true
        acceptText: qsTr("Choisir le fichier…")
        onSubmitted: function(password) {
            page.backupPassword = password
            page.chooseFile("exportBackup", true, "passkeep", qsTr("Sauvegarde Passkeep (*.passkeep)"),
                            Vault.suggestedFileName("passkeep"))
        }
    }

    PasswordDialog {
        id: importPasswordDialog
        title: qsTr("Mot de passe de la sauvegarde")
        text: qsTr("Saisissez le mot de passe choisi lors de l'exportation de « %1 ».").arg(App.fileDisplayName(page.chosenFile))
        acceptText: qsTr("Ouvrir")
        onSubmitted: function(password) {
            importDialog.fromCsv = false
            Vault.readBackup(page.chosenFile, password)
        }
    }

    ImportDialog {
        id: importDialog
        onImported: function(result) {
            page.toast(page.importSummary(result))
        }
    }

    ConfirmDialog {
        id: csvWarning
        title: qsTr("Exporter en clair ?")
        text: qsTr("Le fichier CSV contiendra tous vos identifiants et mots de passe EN CLAIR : toute personne ou application qui y accède pourra les lire.\n\nN'utilisez-le que pour passer à un autre gestionnaire, puis supprimez-le. Pour une sauvegarde, préférez la sauvegarde chiffrée.")
        acceptText: qsTr("Exporter quand même")
        destructive: true
        onAccepted: page.chooseFile("exportCsv", true, "csv", qsTr("Fichier CSV (*.csv)"), Vault.suggestedFileName("csv"))
    }
}
