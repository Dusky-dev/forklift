pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import CachyOS.PackageInstaller

Item {
    id: root

    readonly property AppImageClient client: Backend.appImages
    readonly property bool ready: Backend.appImagesEnabled

    // The file that is waiting for a yes
    property appImageCandidate candidate

    signal openSettings

    function propose(url: url): void {
        if (!ready || client.busy)
            return;
        candidate = client.inspect(url);
        addDialog.open();
    }

    // Started as "forklift some.AppImage": the file is offered once AppImage support is on.
    function offerStartupFile(): void {
        if (!ready || !Backend.hasStartupFile)
            return;
        const file = Backend.takeStartupFile();
        if (file.toString().length > 0)
            propose(file);
    }

    // Asked once per run, when other programs manage AppImages and nothing else is being asked.
    function offerImports(): void {
        if (ready && !client.busy && !addDialog.visible && client.takeImportPrompt())
            importDialog.open();
    }

    onReadyChanged: {
        offerStartupFile();
        offerImports();
    }
    Component.onCompleted: {
        client.clearMessage();
        offerStartupFile();
        offerImports();
    }

    Connections {
        target: root.client

        function onImportsChanged(): void {
            root.offerImports();
        }
    }

    // Files can be dropped anywhere on the page
    DropArea {
        id: dropArea
        anchors.fill: root
        enabled: root.ready
        onDropped: drop => {
            if (drop.hasUrls && drop.urls.length > 0) {
                drop.accept();
                root.propose(drop.urls[0]);
            }
        }
    }

    Rectangle {
        anchors.fill: root
        anchors.margins: 10
        visible: dropArea.containsDrag
        z: 5
        radius: Look.radius
        color: Look.accentSoft
        border.width: 2
        border.color: Look.accent

        Heading {
            anchors.centerIn: parent
            text: qsTr("Drop the AppImage to add it")
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Choose an AppImage")
        currentFolder: StandardPaths.writableLocation(StandardPaths.DownloadLocation)
        nameFilters: [qsTr("AppImage files (*.AppImage *.appimage)"), qsTr("All files (*)")]
        onAccepted: root.propose(selectedFile)
    }

    // Turned off: the switch lives on the settings page
    EmptyState {
        visible: !root.ready
        anchors.centerIn: root
        glyph: "M5 4h14a1 1 0 0 1 1 1v14a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zM12 8v8M8 12h8"
        title: qsTr("AppImage support is turned off")
        text: qsTr("Turn it on in the settings to add AppImage files to your menu.")
        action: qsTr("Open settings")
        onTriggered: root.openSettings()
    }

    PageHeader {
        id: pageHeader
        visible: root.ready
        title: qsTr("AppImage")
        subtitle: qsTr("Apps you downloaded as a single file. Not checked, not sandboxed and not updated by CachyOS.")
        actions: [
            PillButton {
                visible: root.client.tracking
                enabled: !root.client.checking
                tone: "soft"
                text: qsTr("Check for updates")
                onClicked: root.client.checkUpdates()
            },
            PillButton {
                enabled: !root.client.busy
                tone: "soft"
                text: qsTr("From a project…")
                onClicked: projectDialog.open()
            },
            PillButton {
                enabled: !root.client.busy
                text: qsTr("Add AppImage…")
                onClicked: fileDialog.open()
            }
        ]

        FuseNotice {
            width: pageHeader.width
        }

        // Users of Shelly or Gear Lever can bring their AppImages along
        Notice {
            width: pageHeader.width
            text: root.client.imports.length > 0 && !root.client.busy
                ? qsTr("You have %n AppImage(s) in %1. You can bring them along to this app.", "", root.client.imports.length).arg(root.client.importTools) : ""

            PillButton {
                size: "small"
                tone: "soft"
                text: qsTr("Move from %1…").arg(root.client.importTools)
                onClicked: importDialog.open()
            }
        }

        // What the last action came to
        AppImageStatus {
            width: pageHeader.width
        }
    }

    PageList {
        id: list
        visible: root.ready
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        anchors.bottom: root.bottom
        reuseItems: false
        model: root.client.apps

        delegate: AppImageRow {
            width: list.rowWidth
            onTune: optionsDialog.openFor(modelData)
            onRemove: removeDialog.openFor(modelData)
            onWhatsNew: whatsNewDialog.openFor(modelData.name, modelData.source, modelData.release, modelData.update, true)
        }
    }

    EmptyState {
        visible: root.ready && list.count === 0 && !root.client.busy
        anchors.centerIn: list
        plain: true
        title: qsTr("No AppImages added yet")
        text: qsTr("Drop an AppImage file here, choose one with “Add AppImage…” or take one from a project on GitHub, Codeberg or GitLab. It is copied to %1 and gets a menu entry.").arg(root.client.directory)
    }

    Sheet {
        id: addDialog
        firstButton: addCancel

        contentItem: Column {
            id: addBody
            spacing: 14

            CopyLine {
                width: addBody.width
                text: root.candidate.ok ? qsTr("Add %1?").arg(root.candidate.name) : qsTr("Cannot add this file")
                elide: Text.ElideMiddle
                font.pixelSize: Look.fontHeading
                font.weight: Font.Bold
            }

            CopyProse {
                width: addBody.width
                plain: root.candidate.ok
                    ? qsTr("The file (%1) is copied to %2 and added to your menu. To read its name and icon the file itself is run right away, so only add files from a source you trust: nobody has checked this program and it is not sandboxed.").arg(root.candidate.size).arg(root.client.directory)
                    : root.candidate.reason
                font.pixelSize: Look.fontBody
                muted: true
            }

            Row {
                anchors.right: addBody.right
                spacing: 10

                PillButton {
                    id: addCancel
                    tone: "soft"
                    text: root.candidate.ok ? qsTr("Cancel") : qsTr("Close")
                    onClicked: addDialog.close()
                }

                PillButton {
                    visible: root.candidate.ok
                    text: qsTr("Add")
                    onClicked: {
                        addDialog.close();
                        root.client.add(root.candidate.url);
                    }
                }
            }
        }
    }

    Sheet {
        id: importDialog
        firstButton: importLater

        contentItem: Column {
            id: importBody
            spacing: 14

            CopyText {
                width: importBody.width
                // two programs make it longer than a line
                text: qsTr("Bring your AppImages along from %1?").arg(root.client.importTools)
                font.pixelSize: Look.fontHeading
                font.weight: Font.Bold
            }

            CopyProse {
                width: importBody.width
                plain: qsTr("You added these AppImages with %1. They can be moved to %2 and looked after by this app from now on:").arg(root.client.importTools).arg(root.client.directory)
                font.pixelSize: Look.fontBody
                muted: true
            }

            CappedList {
                width: importBody.width
                spacing: 6

                Repeater {
                    model: root.client.imports

                    Column {
                        id: importedApp

                        required property appImageImport modelData

                        width: importBody.width
                        spacing: 2

                        CopyLine {
                            width: importedApp.width
                            text: importedApp.modelData.name
                            font.weight: Font.DemiBold
                        }

                        CopyLine {
                            width: importedApp.width
                            text: importedApp.modelData.detail
                            elide: Text.ElideMiddle
                            muted: true
                        }
                    }
                }
            }

            CopyProse {
                width: importBody.width
                plain: qsTr("Each file gets a new menu entry and its old one is removed, so it shows up only once. Apps that are updated from GitHub keep getting their updates here. Other update sources, environment variables and extra arguments are not carried over. To read its name and icon each file is run right away.")
                font.pixelSize: Look.fontBody
                muted: true
            }

            Row {
                anchors.right: importBody.right
                spacing: 10

                PillButton {
                    tone: "soft"
                    text: qsTr("Don't ask again")
                    onClicked: {
                        importDialog.close();
                        root.client.dismissImports();
                    }
                }

                PillButton {
                    id: importLater
                    tone: "soft"
                    text: qsTr("Not now")
                    onClicked: importDialog.close()
                }

                PillButton {
                    enabled: !root.client.busy && root.client.imports.length > 0
                    text: qsTr("Move")
                    onClicked: {
                        importDialog.close();
                        root.client.migrateImports();
                    }
                }
            }
        }
    }

    ProjectDialog {
        id: projectDialog
    }

    WhatsNewDialog {
        id: whatsNewDialog
    }

    AppImageOptionsDialog {
        id: optionsDialog
    }

    AppImageRemoveDialog {
        id: removeDialog
    }
}
