pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Everything that came from a project on GitHub, Codeberg or GitLab: the apps installed from
// one and the projects that are only followed
Item {
    id: root

    readonly property GitClient client: Backend.git
    readonly property SourceClient source: Backend.source
    readonly property BinaryClient binaries: Backend.binaries
    readonly property CloneClient clones: Backend.clones
    readonly property AppImageClient appImages: Backend.appImages
    readonly property bool ready: Backend.gitEnabled
    // each app is listed once: AppImages have their own page, and only show here while that is off
    readonly property list<appImageItem> apps: Backend.appImagesEnabled ? [] : appImages.apps.filter(app => app.source.length > 0)
    readonly property bool empty: apps.length === 0 && client.packages.length === 0 && binaries.tracked.length === 0 && binaries.untracked.length === 0 && client.projects.length === 0 && clones.clones.length === 0
    readonly property bool fetchingAny: client.subject.length > 0 || source.subject.length > 0 || binaries.subject.length > 0
    readonly property bool checking: client.checking || binaries.checking || clones.checking || appImages.checking

    signal openSettings
    signal openPackage(string name)

    /// Offers what a project has to install.
    function addProject(link: string): void {
        projectDialog.openWith(link);
    }

    Component.onCompleted: {
        client.clearError();
        source.clearError();
        appImages.clearMessage();
        binaries.clearError();
        clones.clearError();
        if (ready) {
            binaries.refresh();
            clones.refresh();
        }
    }

    // Turned off: the switch lives on the settings page
    EmptyState {
        visible: !root.ready
        anchors.centerIn: root
        glyph: "M7 8.5v7M7 8.5a2 2 0 1 0 0-4a2 2 0 0 0 0 4zM7 19.5a2 2 0 1 0 0-4a2 2 0 0 0 0 4zM17 8.5a2 2 0 1 0 0-4a2 2 0 0 0 0 4zM17 8.5c0 4-4 4-8.5 5"
        title: qsTr("Git is turned off")
        text: qsTr("Turn it on in the settings to install apps from GitHub, Codeberg and GitLab and to follow their releases.")
        action: qsTr("Open settings")
        onTriggered: root.openSettings()
    }

    PageHeader {
        id: pageHeader
        visible: root.ready
        title: qsTr("Git")
        subtitle: qsTr("Apps straight from their projects. Not checked by CachyOS.")
        actions: [
            PillButton {
                visible: !root.empty
                enabled: !root.checking
                tone: "soft"
                text: qsTr("Check for updates")
                onClicked: {
                    root.client.checkUpdates();
                    root.binaries.checkUpdates();
                    root.clones.checkUpdates();
                    root.appImages.checkUpdates();
                }
            },
            PillButton {
                visible: root.clones.tracking
                tone: "soft"
                text: qsTr("Clone…")
                Accessible.name: qsTr("Clone a project into a folder")
                onClicked: cloneDialog.openFor("")
            },
            PillButton {
                enabled: !root.appImages.busy && !root.fetchingAny
                text: qsTr("Add project…")
                onClicked: projectDialog.open()
            }
        ]

        // only of interest once there is an AppImage
        FuseNotice {
            visible: text.length > 0 && root.apps.length > 0
            width: pageHeader.width
        }

        AppImageStatus {
            width: pageHeader.width
            alsoChecking: root.client.checking || root.binaries.checking || root.clones.checking
            addedNote: Backend.appImagesEnabled ? qsTr("You find it on the AppImage page.") : ""
        }

        Row {
            id: fetching
            visible: root.fetchingAny
            width: pageHeader.width
            spacing: 10

            BusyIndicator {
                width: 22
                height: 22
                running: fetching.visible
            }

            Muted {
                anchors.verticalCenter: parent.verticalCenter
                width: fetching.width - 32 - (stop.visible ? stop.width + 10 : 0)
                text: root.source.subject.length > 0 ? qsTr("Downloading the source code of %1…").arg(root.source.subject)
                    : root.binaries.subject.length > 0 ? (!root.binaries.downloading ? qsTr("Reading %1…").arg(root.binaries.subject)
                        : root.binaries.progress < 0 ? qsTr("Downloading %1…").arg(root.binaries.subject)
                        : qsTr("Downloading %1… %2 %").arg(root.binaries.subject).arg(root.binaries.progress))
                    : !root.client.downloading ? qsTr("Reading %1…").arg(root.client.subject)
                    : root.client.progress < 0 ? qsTr("Downloading %1…").arg(root.client.subject)
                    : qsTr("Downloading %1… %2 %").arg(root.client.subject).arg(root.client.progress)
                font.pixelSize: Look.fontBody
                elide: Text.ElideMiddle
            }

            PillButton {
                id: stop
                visible: root.client.downloading || root.binaries.downloading || root.source.subject.length > 0
                size: "small"
                tone: "soft"
                text: qsTr("Stop")
                onClicked: {
                    root.client.cancelFetch();
                    root.source.stop();
                    root.binaries.cancelFetch();
                }
            }
        }

        CloneStatus {
            width: pageHeader.width
        }

        PlainText {
            // the same failure is told once
            visible: text.length > 0 && text !== root.appImages.error
            width: pageHeader.width
            text: root.client.error
            color: Look.danger
            wrapMode: Text.WordWrap
        }

        PlainText {
            visible: text.length > 0
            width: pageHeader.width
            text: root.source.error
            color: Look.danger
            wrapMode: Text.WordWrap
        }

        PlainText {
            // the same failure is told once
            visible: text.length > 0 && text !== root.appImages.error && text !== root.client.error
            width: pageHeader.width
            text: root.binaries.error
            color: Look.danger
            wrapMode: Text.WordWrap
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Warning
            text: root.binaries.outsidePath && root.binaries.tracked.some(program => !program.system)
                ? qsTr("Your shell does not look for programs in %1. Add the folder to PATH to start them by name.").arg(root.binaries.folder) : ""
        }
    }

    ScrollPage {
        visible: root.ready
        anchors.top: pageHeader.bottom
        anchors.bottom: root.bottom
        width: root.width
        inset: 14
        clip: true

        Column {
            id: installed
            visible: root.apps.length > 0 || root.client.packages.length > 0 || root.binaries.tracked.length > 0
            width: parent.width
            spacing: 8

            SectionTitle {
                text: qsTr("Installed")
            }

            Repeater {
                model: root.apps

                AppImageRow {
                    width: installed.width
                    onTune: optionsDialog.openFor(modelData)
                    onWhatsNew: whatsNewDialog.openFor(modelData.name, modelData.source, modelData.release, modelData.update, true)
                    onRemove: removeDialog.openFor(modelData)
                }
            }

            Repeater {
                model: root.client.packages

                Card {
                    id: packageRow

                    required property gitPackage modelData
                    readonly property bool hasUpdate: modelData.update.length > 0
                    readonly property string about: modelData.summary.length > 0 ? modelData.summary : Backend.notes.descriptions[modelData.page] ?? ""

                    width: installed.width
                    height: about.length > 0 ? 90 : 72

                    AppIcon {
                        id: packageIcon
                        x: 14
                        anchors.verticalCenter: packageRow.verticalCenter
                        pkgName: packageRow.modelData.name
                        size: 44
                    }

                    Column {
                        id: packageTexts
                        anchors.left: packageIcon.right
                        anchors.leftMargin: 14
                        anchors.right: packageButtons.left
                        anchors.rightMargin: 14
                        anchors.verticalCenter: packageRow.verticalCenter
                        spacing: 2

                        Row {
                            width: packageTexts.width
                            spacing: 8

                            PlainText {
                                width: Math.min(implicitWidth, packageTexts.width - packageBadge.width - 8)
                                text: packageRow.modelData.name
                                font.pixelSize: Look.fontLead
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }

                            SourceBadge {
                                id: packageBadge
                                anchors.verticalCenter: parent.verticalCenter
                                source: packageRow.modelData.fromSource ? "source" : "package"
                            }
                        }

                        Muted {
                            visible: text.length > 0
                            width: packageTexts.width
                            text: packageRow.about
                            elide: Text.ElideRight
                        }

                        Muted {
                            width: packageTexts.width
                            text: packageRow.hasUpdate ? qsTr("Release %1 is available from %2").arg(packageRow.modelData.update).arg(packageRow.modelData.page)
                                : [packageRow.modelData.version, packageRow.modelData.page].filter(part => part.length > 0).join(" · ")
                            color: packageRow.hasUpdate ? Look.accent : Look.textMuted
                            elide: Text.ElideRight
                        }
                    }

                    Row {
                        id: packageButtons
                        anchors.right: packageRow.right
                        anchors.rightMargin: 12
                        anchors.verticalCenter: packageRow.verticalCenter
                        spacing: 8

                        PillButton {
                            visible: packageRow.hasUpdate
                            size: "small"
                            tone: "soft"
                            text: qsTr("What’s new")
                            Accessible.name: qsTr("What’s new in %1").arg(packageRow.modelData.name)
                            onClicked: whatsNewDialog.openFor(packageRow.modelData.name, packageRow.modelData.page, packageRow.modelData.release, packageRow.modelData.update, true)
                        }

                        PillButton {
                            visible: packageRow.hasUpdate
                            enabled: !root.fetchingAny
                            size: "small"
                            text: qsTr("Review update")
                            Accessible.name: qsTr("Review the update of %1").arg(packageRow.modelData.name)
                            onClicked: root.client.fetchUpdate(packageRow.modelData.name)
                        }

                        PillButton {
                            size: "small"
                            tone: "soft"
                            text: qsTr("Details")
                            Accessible.name: qsTr("Details of %1").arg(packageRow.modelData.name)
                            onClicked: root.openPackage(packageRow.modelData.name)
                        }

                        PillButton {
                            size: "small"
                            tone: "danger"
                            text: Backend.pendingCount > 0 && Backend.isPending(packageRow.modelData.name) ? qsTr("Will be removed") : qsTr("Remove")
                            Accessible.name: qsTr("Remove %1").arg(packageRow.modelData.name)
                            onClicked: Backend.togglePending(packageRow.modelData.name)
                        }
                    }
                }
            }

            Repeater {
                model: root.binaries.tracked

                ProgramRow {
                    width: installed.width
                    busy: root.fetchingAny
                    onTune: paceDialog.openFor("program:" + modelData.path, modelData.name)
                    onRemove: programRemoveDialog.openFor(modelData)
                    onWhatsNew: whatsNewDialog.openFor(modelData.name, modelData.page, modelData.release, modelData.update, true)
                }
            }
        }

        Column {
            id: cloned
            readonly property var due: root.clones.clones.filter(item => item.behind > 0 && item.ahead === 0 && !("clone:" + item.path in Backend.pace.waiting))
            visible: root.clones.clones.length > 0
            width: parent.width
            spacing: 8

            SectionTitle {
                text: qsTr("Git projects")
            }

            PillButton {
                visible: cloned.due.length > 1
                size: "small"
                text: qsTr("Update all")
                Accessible.name: qsTr("Update all cloned folders")
                onClicked: cloned.due.forEach(item => root.clones.update(item.path))
            }

            Repeater {
                model: root.clones.clones

                CloneRow {
                    width: cloned.width
                    onTune: paceDialog.openFor("clone:" + modelData.path, modelData.name)
                    onRemove: cloneRemoveDialog.openFor(modelData)
                }
            }
        }

        Column {
            id: followed
            visible: root.client.projects.length > 0
            width: parent.width
            spacing: 8

            SectionTitle {
                text: qsTr("Followed without installing")
            }

            Repeater {
                model: root.client.projects

                Card {
                    id: row

                    required property gitProject modelData
                    readonly property string about: Backend.notes.descriptions[modelData.page] ?? ""

                    width: followed.width
                    height: about.length > 0 ? 90 : 72
                    Component.onCompleted: Backend.notes.look(modelData.page)

                    Column {
                        id: texts
                        anchors.left: row.left
                        anchors.leftMargin: 16
                        anchors.right: buttons.left
                        anchors.rightMargin: 14
                        anchors.verticalCenter: row.verticalCenter
                        spacing: 2

                        PlainText {
                            width: texts.width
                            text: row.modelData.name
                            font.pixelSize: Look.fontLead
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }

                        Muted {
                            visible: text.length > 0
                            width: texts.width
                            text: row.about
                            elide: Text.ElideRight
                        }

                        Muted {
                            width: texts.width
                            text: row.modelData.news ? qsTr("Release %1 is new on %2").arg(row.modelData.release).arg(row.modelData.page)
                                : [row.modelData.release, row.modelData.page, row.modelData.preReleases ? qsTr("with pre-releases") : ""]
                                    .filter(part => part.length > 0).join(" · ")
                            color: row.modelData.news ? Look.accent : Look.textMuted
                            elide: Text.ElideRight
                        }
                    }

                    Row {
                        id: buttons
                        anchors.right: row.right
                        anchors.rightMargin: 12
                        anchors.verticalCenter: row.verticalCenter
                        spacing: 8

                        PillButton {
                            visible: row.modelData.news
                            size: "small"
                            tone: "soft"
                            text: qsTr("What’s new")
                            Accessible.name: qsTr("What’s new in %1").arg(row.modelData.name)
                            onClicked: whatsNewDialog.openFor(row.modelData.name, row.modelData.page, row.modelData.seen, row.modelData.release, false)
                        }

                        PillButton {
                            visible: row.modelData.news
                            size: "small"
                            text: qsTr("Mark as seen")
                            Accessible.name: qsTr("Mark release %1 of %2 as seen").arg(row.modelData.release).arg(row.modelData.name)
                            onClicked: root.client.markSeen(row.modelData.id, row.modelData.release)
                        }

                        PillButton {
                            size: "small"
                            tone: "soft"
                            text: qsTr("Open page")
                            Accessible.name: qsTr("Open the releases of %1 in the browser").arg(row.modelData.name)
                            onClicked: Qt.openUrlExternally(row.modelData.releases)
                        }

                        PillButton {
                            size: "small"
                            tone: "danger"
                            text: qsTr("Unfollow")
                            Accessible.name: qsTr("Unfollow %1").arg(row.modelData.name)
                            onClicked: root.client.unfollow(row.modelData.id)
                        }
                    }
                }
            }
        }

        Column {
            id: others
            visible: root.binaries.untracked.length > 0
            width: parent.width
            spacing: 8

            SectionTitle {
                text: qsTr("Untracked programs")
            }

            Muted {
                width: others.width
                text: qsTr("These are in your bin folders or the system’s, and Forklift knows no project or package they are from. Link one to its project to get updates for it. In /usr/bin and /usr/local/bin, an update is a package that takes the place of the file.")
                wrapMode: Text.WordWrap
            }

            Repeater {
                model: root.binaries.untracked

                ProgramRow {
                    width: others.width
                    busy: root.fetchingAny
                    onLink: linkDialog.openToLink(modelData)
                    onRemove: programRemoveDialog.openFor(modelData)
                }
            }
        }
    }

    EmptyState {
        visible: root.ready && root.empty && !root.appImages.busy && !root.fetchingAny && root.clones.subject.length === 0
        anchors.centerIn: root
        plain: true
        title: qsTr("No projects added yet")
        text: (root.clones.tracking
                ? qsTr("Give the link of a project with “Add project…” to install its AppImage or to be told about its releases, or clone its source code into a folder with “Clone…”.")
                : qsTr("Give the link of a project with “Add project…” to install its AppImage or to be told about its releases."))
            + (Backend.appImagesEnabled ? " " + qsTr("AppImages are listed on the AppImage page.") : "")
    }

    UpdatePaceDialog {
        id: paceDialog
    }

    WhatsNewDialog {
        id: whatsNewDialog
    }

    ProjectDialog {
        id: projectDialog
        everything: true
        onCloneWanted: link => cloneDialog.openFor(link)
    }

    ProjectDialog {
        id: linkDialog
    }

    CloneDialog {
        id: cloneDialog
    }

    CloneRemoveDialog {
        id: cloneRemoveDialog
    }

    ProgramDialog {
        id: programDialog
    }

    ProgramRemoveDialog {
        id: programRemoveDialog
    }

    Connections {
        target: root.binaries

        function onReviewReady(): void {
            programDialog.show();
        }
    }

    AppImageOptionsDialog {
        id: optionsDialog
    }

    AppImageRemoveDialog {
        id: removeDialog
    }
}
