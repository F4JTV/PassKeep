import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Passkeep.Core

// Import of the accounts of Google Authenticator: its export shows one or several QR codes
// (otpauth-migration://), read one after the other; the accounts found are matched with the
// entries of the vault and imported in one go.
Page {
    id: page

    property StackView stack
    property string message: ""
    property bool messageIsError: false
    readonly property var accounts: Vault.migrationAccounts
    readonly property var progress: Vault.migrationProgress
    readonly property bool hasNew: {
        for (var i = 0; i < accounts.length; ++i) {
            if (accounts[i].status === "new" && accounts[i].selected)
                return true
        }
        return false
    }

    function toast(text) {
        var w = ApplicationWindow.window
        if (w)
            w.toast(text)
    }

    function showMessage(text, isError) {
        message = text
        messageIsError = isError
    }

    function onScanned(result) {
        if (!result.ok) {
            showMessage(result.error, true)
            return
        }
        if (result.kind === "pairing") {
            showMessage(qsTr("Ce QR code sert à associer un appareil pour la synchronisation : ouvrez Paramètres, Synchronisation."), true)
            return
        }
        if (result.kind !== "migration") {
            showMessage(qsTr("Ce QR code est celui d'un seul site, pas un export de Google Authenticator : ajoutez sa clé depuis la fiche de l'identifiant."), true)
            return
        }
        var r = Vault.addMigration(result.text)
        if (!r.ok)
            showMessage(r.error, true)
        else if (r.added === 0)
            showMessage(qsTr("Ce QR code avait déjà été lu."), false)
        else
            showMessage(qsTr("QR code %1 sur %2 lu : %3 compte(s).").arg(r.index).arg(r.size).arg(r.added), false)
    }

    function importAccounts() {
        var r = Vault.applyMigration()
        if (!r.ok) {
            showMessage(r.error, true)
            return
        }
        var parts = []
        if (r.attached > 0)
            parts.push(qsTr("%1 clé(s) ajoutée(s) à des identifiants existants").arg(r.attached))
        if (r.replaced > 0)
            parts.push(qsTr("%1 clé(s) remplacée(s)").arg(r.replaced))
        if (r.created > 0)
            parts.push(qsTr("%1 identifiant(s) créé(s)").arg(r.created))
        toast(parts.length > 0 ? parts.join(", ") + "." : qsTr("Rien à importer."))
        stack.pop()
    }

    function leave() {
        if (accounts.length > 0)
            discardDialog.open()
        else
            stack.pop()
    }

    function statusText(account) {
        switch (account.status) {
        case "attach":
            return qsTr("Clé ajoutée à %1").arg(account.target)
        case "replace":
            return qsTr("Remplace la clé, différente, de %1").arg(account.target)
        case "same":
            return qsTr("Déjà dans %1").arg(account.target)
        case "new":
            return qsTr("Nouvel identifiant, sans mot de passe")
        }
        return account.problem
    }

    Component.onDestruction: Vault.clearMigration()

    header: AppToolBar {
        title: qsTr("Google Authenticator")
        showBack: true
        onBackClicked: page.leave()
    }

    QrScanner {
        id: scanner
        stack: page.stack
        onFinished: function(result) { page.onScanned(result) }
    }

    ScrollPage {
        anchors.fill: parent
        extraBottom: ApplicationWindow.window ? ApplicationWindow.window.bottomOverlay : 0

        SectionCard {
            title: qsTr("Importer depuis Google Authenticator")

            Label {
                Layout.fillWidth: true
                text: qsTr("1. Dans Google Authenticator, ouvrez le menu, puis « Transférer des comptes » et « Exporter des comptes ».\n2. Choisissez les comptes : un ou plusieurs QR codes s'affichent.\n3. Lisez chacun d'eux ici, puis importez.")
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: QrCode.cameraAvailable
                      ? qsTr("Si Google Authenticator est sur ce téléphone, il peut refuser les captures d'écran : scannez alors ses QR codes depuis un autre appareil, ou prenez-les en photo.")
                      : qsTr("Google Authenticator peut refuser les captures d'écran : prenez alors ses QR codes en photo et ouvrez la photo ici (« Ouvrir une image… »).")
                color: Material.secondaryTextColor
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }

            Button {
                id: readButton
                Layout.fillWidth: true
                text: page.accounts.length > 0 ? qsTr("Lire un autre QR code") : qsTr("Lire un QR code")
                icon.source: Theme.icon("qr_code")
                highlighted: page.accounts.length === 0 || page.progress.missing.length > 0
                enabled: !scanner.busy
                onClicked: {
                    page.message = ""
                    scanner.open(readButton)
                }
            }
            BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                running: scanner.busy
                visible: running
            }
            Label {
                Layout.fillWidth: true
                visible: page.message.length > 0
                text: page.message
                color: page.messageIsError ? Theme.danger : Material.foreground
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: page.progress.size > 1
                text: page.progress.missing.length > 0
                      ? qsTr("QR codes lus : %1 sur %2. À lire encore : %3.").arg(page.progress.read).arg(page.progress.size).arg(page.progress.missing)
                      : qsTr("Les %1 QR codes de l'export sont lus.").arg(page.progress.size)
                color: page.progress.missing.length > 0 ? Theme.warning : Theme.success
                wrapMode: Text.WordWrap
            }
        }

        SectionCard {
            visible: page.accounts.length > 0
            title: qsTr("Comptes trouvés")
            subtitle: qsTr("Les comptes déjà présents dans le coffre reçoivent leur clé ; les autres deviennent des identifiants sans mot de passe.")

            Repeater {
                model: page.accounts

                RowLayout {
                    id: accountRow
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 4

                    CheckBox {
                        Layout.alignment: Qt.AlignTop
                        checked: accountRow.modelData.selected
                        enabled: accountRow.modelData.selectable
                        Accessible.name: accountRow.modelData.issuer.length > 0
                                         ? accountRow.modelData.issuer + ", " + accountRow.modelData.account
                                         : accountRow.modelData.account
                        onToggled: Vault.selectMigrationAccount(accountRow.modelData.index, checked)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: accountRow.modelData.issuer.length > 0
                                  ? qsTr("%1 — %2").arg(accountRow.modelData.issuer).arg(accountRow.modelData.account)
                                  : accountRow.modelData.account
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: page.statusText(accountRow.modelData)
                            color: accountRow.modelData.status === "unsupported" ? Theme.danger
                                 : accountRow.modelData.status === "replace" ? Theme.warning
                                 : Material.secondaryTextColor
                            font.pixelSize: 12
                            wrapMode: Text.WordWrap
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            visible: page.hasNew
            text: qsTr("Un identifiant sans mot de passe donne seulement les codes de double authentification : vous pourrez y ajouter le mot de passe plus tard.")
            color: Material.secondaryTextColor
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }

        Button {
            Layout.fillWidth: true
            visible: page.accounts.length > 0
            text: qsTr("Importer %1 compte(s)").arg(Vault.migrationSelectedCount)
            highlighted: true
            enabled: Vault.migrationSelectedCount > 0 && !Vault.busy
            onClicked: page.importAccounts()
        }
    }

    ConfirmDialog {
        id: discardDialog
        title: qsTr("Abandonner l'import ?")
        text: qsTr("Les comptes lus ne seront pas importés.")
        acceptText: qsTr("Abandonner")
        rejectText: qsTr("Continuer")
        destructive: true
        onAccepted: page.stack.pop()
    }
}
