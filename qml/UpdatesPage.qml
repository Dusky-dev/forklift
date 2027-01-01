pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

Item {
    id: root

    /// False while something else is being installed or reviewed.
    property bool canUpdate: true

    signal openPackage(string name)
    signal openAur(item: aurPackage)
    signal openFlatpak(string appId)
    signal openGit
    signal openAppImages
    signal openPython(string key)
    signal openEnvironment(string key)
    signal updateSelected(repositories: bool, items: list<aurPackage>, flatpak: bool, python: bool, git: bool)

    readonly property list<aurPackage> aurUpdates: Backend.aur.updates
    readonly property list<flatpakItem> flatpakUpdates: Backend.flatpakEnabled ? Backend.flatpak.updates : []
    readonly property int chosenFlatpak: flatpakUpdates.filter(item => !Backend.skippedFlatpakUpdates.includes(item.ref)).length
    readonly property list<pythonUpdate> pythonUpdates: Backend.pythonEnabled ? Backend.python.updates : []
    readonly property int chosenPython: Backend.chosenPythonUpdates.length
    readonly property list<gitUpdate> gitUpdates: Backend.gitUpdates.items
    readonly property int chosenGit: Backend.gitUpdates.chosen.length
    // these have no update of their own, only news
    readonly property int followedNews: Backend.gitEnabled ? Backend.git.projects.filter(project => project.news).length : 0
    // a newer Forklift for an AppImage that was downloaded by hand cannot be ticked
    readonly property int noticeCount: gitUpdates.filter(update => update.kind === "release").length
    // with Git off, what is in the git section is Forklift itself, AppImages or both
    readonly property int ownCount: gitUpdates.filter(update => update.kind !== "appimage").length
    readonly property int totalCount: filter.count + aurUpdates.length + flatpakUpdates.length + pythonUpdates.length + gitUpdates.length
    readonly property int skippedCount: Backend.skippedUpdates.length
    readonly property int skippedTotal: skippedCount + Backend.skippedAurUpdates.length + flatpakUpdates.length - chosenFlatpak + pythonUpdates.length - chosenPython + gitUpdates.length - noticeCount - chosenGit
    readonly property int chosenCount: filter.count - skippedCount
    readonly property int chosenTotal: totalCount - noticeCount - skippedTotal
    readonly property bool checkingFlatpak: Backend.flatpakEnabled && (Backend.flatpak.loading || Backend.flatpak.checkingUpdates)
    readonly property bool checking: Backend.checkingUpdates || Backend.aur.checkingUpdates || checkingFlatpak || Backend.python.checkingUpdates || Backend.gitUpdates.checking

    // `revision` only makes the bindings ask again after an answer.
    function pythonAge(update: pythonUpdate, revision: int): string {
        return Backend.youngAge(Backend.python.checks.published(update.name, update.latest));
    }

    function pythonAlarm(update: pythonUpdate, revision: int): string {
        return Backend.python.checks.reports(update.name, update.latest).length > 0 ? qsTr("Reported as malware") : "";
    }

    // the version is as old as the last change of its recipe, while the newest source code has no date
    function aurAge(item: aurPackage): string {
        return item.newSource ? "" : Backend.youngAge(item.lastModified);
    }

    // Ticked, and out for so short a time that nobody may have noticed if something is wrong with it
    readonly property var youngAur: chosenAur().filter(item => aurAge(item).length > 0).map(item => item.name)
    readonly property var youngPython: pythonUpdates.filter(update => Backend.chosenPythonUpdates.includes(update.key)
        && pythonAge(update, Backend.python.checks.revision).length > 0).map(update => update.key)
    readonly property int youngCount: youngAur.length + youngPython.length

    // not due yet, see Backend.pace: these are only ticked one by one
    readonly property list<string> waitingAur: aurUpdates.filter(item => waitsUntil("pacman:" + item.name).length > 0).map(item => item.name)
    readonly property list<string> waitingGit: gitUpdates.filter(update => waitsUntil(update.pace).length > 0).map(update => update.key)
    readonly property int waitingCount: waitingAur.length + waitingGit.length
    /// What "Select all" would tick.
    readonly property int unticked: skippedTotal - waitingAur.filter(name => Backend.skippedAurUpdates.includes(name)).length
        - waitingGit.filter(key => !Backend.gitUpdates.chosen.includes(key)).length

    function waitsUntil(key: string): string {
        return Backend.pace.waiting[key] ?? "";
    }

    function chosenAur(): list<aurPackage> {
        return aurUpdates.filter(item => !Backend.skippedAurUpdates.includes(item.name));
    }

    WhatsNewDialog {
        id: whatsNewDialog
    }

    PackageFilter {
        id: filter
        sourceModel: Backend.packages
        mode: PackageFilter.Updates
    }

    PageHeader {
        id: pageHeader
        title: root.totalCount > 0 ? qsTr("%n update(s) available", "", root.totalCount) : qsTr("Updates")
        subtitle: Backend.checkingUpdates ? qsTr("Checking the repositories…")
            : Backend.aur.checkingUpdates ? qsTr("Checking the AUR…")
            : root.checkingFlatpak ? qsTr("Checking Flatpak…")
            : Backend.python.checkingUpdates ? qsTr("Checking the Python packages…")
            : Backend.gitUpdates.checking ? (Backend.gitEnabled ? qsTr("Checking the git projects…") : Backend.appImagesEnabled ? qsTr("Checking the AppImages…") : qsTr("Checking for a new Forklift…"))
            : root.gitUpdates.length > 0 && filter.count + root.aurUpdates.length + root.flatpakUpdates.length + root.pythonUpdates.length === 0 ? (root.gitUpdates.length === root.noticeCount ? "" : qsTr("Tick what you want to update."))
            : qsTr("Untick what should stay as it is.")
        actions: [
            PillButton {
                tone: "soft"
                text: qsTr("Check again")
                enabled: root.canUpdate && !Backend.loading && !root.checking
                onClicked: {
                    if (Backend.flatpakEnabled)
                        Backend.flatpak.refresh();
                    if (Backend.pythonEnabled)
                        Backend.python.checkUpdates(true);
                    Backend.gitUpdates.check();
                    Backend.reload();
                }
            },
            PillButton {
                visible: root.totalCount - root.noticeCount - root.waitingCount > 1
                tone: "soft"
                text: root.unticked > 0 ? qsTr("Select all") : qsTr("Select none")
                onClicked: {
                    const all = root.unticked > 0;
                    Backend.skipUpdates(all ? [] : filter.shownNames());
                    Backend.skipAurUpdates(all ? Backend.skippedAurUpdates.filter(name => root.waitingAur.includes(name)) : root.aurUpdates.map(item => item.name));
                    Backend.skipFlatpakUpdates(all ? [] : root.flatpakUpdates.map(item => item.ref));
                    Backend.choosePythonUpdates(root.pythonUpdates.map(item => item.key), all);
                    Backend.gitUpdates.choose(root.gitUpdates.map(item => item.key).filter(key => !all || !root.waitingGit.includes(key)), all);
                }
            },
            PillButton {
                visible: root.totalCount === 0 || root.totalCount > root.noticeCount
                text: root.skippedTotal > 0 ? qsTr("Update %1 of %2").arg(root.chosenTotal).arg(root.totalCount - root.noticeCount) : qsTr("Update all")
                enabled: root.canUpdate && root.chosenTotal > 0
                onClicked: root.updateSelected(root.chosenCount > 0, root.chosenAur(), root.chosenFlatpak > 0, root.chosenPython > 0, root.chosenGit > 0)
            }
        ]

        UpdateNoticeBox {
            width: pageHeader.width
        }

        MalwareNotices {
            width: pageHeader.width
            onOpenPackage: name => root.openPackage(name)
            onOpenPython: key => root.openPython(key)
            onOpenEnvironment: key => root.openEnvironment(key)
            onOpenAppImages: root.openAppImages()
            onOpenGit: root.openGit()
        }

        Notice {
            width: pageHeader.width
            text: root.youngCount > 0 ? qsTr("%n of the ticked update(s) came out in the last 3 days. Malicious versions are usually found within days, so waiting is a little safer.", "", root.youngCount) : ""

            PillButton {
                size: "small"
                tone: "soft"
                text: qsTr("Untick")
                Accessible.name: qsTr("Untick the updates that came out in the last 3 days")
                onClicked: {
                    Backend.choosePythonUpdates(root.youngPython, false);
                    Backend.skipAurUpdates(Backend.skippedAurUpdates.concat(root.youngAur));
                }
            }
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Warning
            text: Backend.aur.updateCheckFailed ? qsTr("The AUR could not be reached, so its updates may be missing.") : ""
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Warning
            text: Backend.flatpakEnabled && Backend.flatpak.updateCheckFailed ? qsTr("Flatpak could not look for updates, so its updates may be missing.") : ""
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Warning
            text: Backend.python.updateFailures.length > 0 ? qsTr("Some Python updates may be missing, because this did not answer: %1").arg(Backend.python.updateFailures.join(", ")) : ""
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Warning
            text: Backend.gitUpdates.checkFailures.length > 0 ? (Backend.gitEnabled ? qsTr("Some git updates may be missing: %1") : qsTr("Some AppImage updates may be missing: %1")).arg(Backend.gitUpdates.checkFailures.join("\n")) : ""
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Danger
            text: Backend.gitUpdates.failures.join("\n")
        }

        // it waits for an answer when the malware scan recognised something
        AppImageStatus {
            visible: Backend.gitUpdates.running && client.undecided
            width: pageHeader.width
        }

        Row {
            id: gitRun
            visible: Backend.gitUpdates.running && Backend.gitUpdates.subject.length > 0 && !Backend.appImages.undecided
            width: pageHeader.width
            spacing: 10

            BusyIndicator {
                width: 22
                height: 22
                running: gitRun.visible
            }

            CopyLine {
                anchors.verticalCenter: parent.verticalCenter
                width: gitRun.width - stopGit.width - 42
                text: qsTr("Updating %1 (%2 of %3)…").arg(Backend.gitUpdates.subject).arg(Backend.gitUpdates.position).arg(Backend.gitUpdates.total)
                    + (Backend.gitUpdates.progress < 0 ? "" : qsTr(" %1 %").arg(Backend.gitUpdates.progress))
                font.pixelSize: Look.fontBody
                elide: Text.ElideMiddle
                muted: true
            }

            PillButton {
                id: stopGit
                size: "small"
                tone: "soft"
                text: qsTr("Stop")
                Accessible.name: qsTr("Stop updating the git projects")
                onClicked: Backend.gitUpdates.stop()
            }
        }

        // these are not installed, so there is nothing to update
        Notice {
            width: pageHeader.width
            text: root.followedNews > 0 ? qsTr("%n project(s) you follow without installing have a new release.", "", root.followedNews) : ""

            PillButton {
                size: "small"
                tone: "soft"
                text: qsTr("Show")
                Accessible.name: qsTr("Show the Git page")
                onClicked: root.openGit()
            }
        }
    }

    PageList {
        id: list
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        anchors.bottom: partial.visible ? partial.top : root.bottom
        anchors.bottomMargin: partial.visible ? 12 : 0
        model: filter

        delegate: PackageRow {
            id: row

            required property string name
            required property string version
            required property string installedVersion
            required title
            required summary
            required source

            width: list.rowWidth
            pkgName: row.name
            trailing: row.installedVersion + "  →  " + row.version
            trailingColor: selected ? Look.accent : Look.textMuted
            selectable: true
            selected: !Backend.skippedUpdates.includes(row.name)
            onToggleSelection: Backend.toggleUpdate(row.name)
            onClicked: root.openPackage(row.name)
        }

        // Built one by one after the repository updates, each with its review.
        footer: Column {
            width: list.rowWidth
            visible: root.aurUpdates.length + root.flatpakUpdates.length + root.pythonUpdates.length + root.gitUpdates.length > 0
            height: visible ? implicitHeight : 0
            topPadding: filter.count > 0 ? 18 : 0
            spacing: list.spacing

            SectionTitle {
                visible: root.aurUpdates.length > 0
                text: qsTr("From the AUR")
            }

            CopyText {
                visible: root.aurUpdates.length > 0
                width: parent.width
                text: filter.count > 0
                    ? qsTr("Built on your machine after the other updates. You review each PKGBUILD first.")
                    : qsTr("Built on your machine. You review each PKGBUILD first.")
                muted: true
            }

            Repeater {
                model: root.aurUpdates

                delegate: PackageRow {
                    required property aurPackage modelData

                    width: list.rowWidth
                    pkgName: modelData.name
                    title: modelData.name
                    summary: modelData.description
                    source: "aur"
                    age: root.aurAge(modelData)
                    // the AUR names no newer version, only its source has new commits
                    trailing: modelData.newSource ? qsTr("%1 → newest commit").arg(modelData.installedVersion)
                        : modelData.installedVersion + "  →  " + modelData.version
                    trailingColor: selected ? Look.accent : Look.textMuted
                    selectable: true
                    waitsUntil: root.waitsUntil("pacman:" + modelData.name)
                    selected: !Backend.skippedAurUpdates.includes(modelData.name)
                    onToggleSelection: Backend.toggleAurUpdate(modelData.name)
                    onClicked: root.openAur(modelData)
                }
            }

            SectionTitle {
                visible: root.flatpakUpdates.length > 0
                topPadding: root.aurUpdates.length > 0 ? 18 : 0
                text: qsTr("Flatpak")
            }

            Repeater {
                model: root.flatpakUpdates

                delegate: PackageRow {
                    required property flatpakItem modelData

                    width: list.rowWidth
                    pkgName: "flatpak/" + modelData.id
                    title: modelData.title
                    summary: modelData.isApp ? modelData.id : qsTr("Runtime or extension that apps share")
                    source: "flatpak"
                    // runtimes often have no version number
                    trailing: modelData.version.length === 0 ? qsTr("Update")
                        : modelData.installedVersion.length === 0 ? modelData.version
                        : modelData.installedVersion + "  →  " + modelData.version
                    trailingColor: selected ? Look.accent : Look.textMuted
                    selectable: true
                    selected: !Backend.skippedFlatpakUpdates.includes(modelData.ref)
                    onToggleSelection: Backend.toggleFlatpakUpdate(modelData.ref)
                    onClicked: {
                        if (modelData.isApp)
                            root.openFlatpak(modelData.id);
                    }
                }
            }

            SectionTitle {
                visible: root.pythonUpdates.length > 0
                topPadding: root.aurUpdates.length + root.flatpakUpdates.length > 0 ? 18 : 0
                text: qsTr("Python packages")
            }

            CopyText {
                visible: root.pythonUpdates.length > 0
                width: parent.width
                text: qsTr("Apps from pipx and uv have an environment of their own. Packages from pip share what they need, so tick those only when you want them.")
                muted: true
            }

            Repeater {
                model: root.pythonUpdates

                delegate: PackageRow {
                    required property pythonUpdate modelData

                    width: list.rowWidth
                    pkgName: "python/" + modelData.name
                    title: modelData.name
                    summary: modelData.refusedBy.name.length > 0 ? qsTr("%1 asks for %2, so pip will probably refuse this alone").arg(modelData.refusedBy.name).arg(modelData.refusedBy.wanted)
                        : modelData.pin.length > 0 ? qsTr("You asked for %1 when you installed it").arg(modelData.pin) : modelData.summary
                    source: modelData.origin
                    age: root.pythonAge(modelData, Backend.python.checks.revision)
                    alarm: root.pythonAlarm(modelData, Backend.python.checks.revision)
                    trailing: modelData.latest.length === 0 ? qsTr("%1 → newest commit").arg(modelData.version)
                        : modelData.version + "  →  " + modelData.latest
                    trailingColor: selected ? Look.accent : Look.textMuted
                    selectable: true
                    selected: Backend.chosenPythonUpdates.includes(modelData.key)
                    onToggleSelection: Backend.choosePythonUpdates([modelData.key], !selected)
                    onClicked: root.openPython(modelData.key)
                }
            }

            SectionTitle {
                visible: root.gitUpdates.length > 0
                topPadding: root.aurUpdates.length + root.flatpakUpdates.length + root.pythonUpdates.length > 0 ? 18 : 0
                text: Backend.gitEnabled ? qsTr("Git") : root.ownCount === 0 ? qsTr("AppImages")
                    : root.ownCount === root.gitUpdates.length ? "Forklift" : qsTr("AppImages and Forklift")
            }

            CopyText {
                visible: root.gitUpdates.length > 0
                width: parent.width
                text: Backend.gitEnabled ? qsTr("These come straight from their projects, so tick those you want. You review each Arch package before it is installed.")
                    : root.ownCount === root.gitUpdates.length ? qsTr("A newer release of Forklift itself.")
                    : qsTr("These come straight from their projects, so tick those you want.")
                muted: true
            }

            Repeater {
                model: root.gitUpdates

                delegate: PackageRow {
                    required property gitUpdate modelData
                    readonly property bool packaged: modelData.kind === "package" || modelData.kind === "source"

                    width: list.rowWidth
                    pkgName: modelData.kind === "appimage" ? "appimage/" + modelData.id : modelData.name
                    title: modelData.name
                    readonly property bool notice: modelData.kind === "release"
                    summary: notice ? qsTr("Download it from its release page") : modelData.place
                    source: modelData.kind
                    trailing: modelData.commits > 0 ? qsTr("New commits: %1").arg(modelData.commits)
                        : modelData.installed.length === 0 ? modelData.release
                        : modelData.installed + "  →  " + modelData.release
                    trailingColor: selected ? Look.accent : Look.textMuted
                    selectable: !notice
                    whatsNew: modelData.page.length > 0
                    onWhatsNewClicked: whatsNewDialog.openFor(modelData.name, modelData.page, modelData.from, modelData.release, true)
                    waitsUntil: root.waitsUntil(modelData.pace)
                    selected: Backend.gitUpdates.chosen.includes(modelData.key)
                    onToggleSelection: Backend.gitUpdates.choose([modelData.key], !selected)
                    onClicked: {
                        if (notice)
                            Qt.openUrlExternally(modelData.id);
                        else if (packaged)
                            root.openPackage(modelData.id);
                        else
                            Backend.gitEnabled ? root.openGit() : root.openAppImages();
                    }
                }
            }
        }
    }

    // Below the list, so that the rows stay where they are while they are unticked.
    Notice {
        id: partial
        // with nothing chosen there is nothing to warn about yet
        visible: root.skippedCount > 0 && root.chosenCount > 0
        x: Look.pagePadding
        anchors.bottom: root.bottom
        anchors.bottomMargin: Math.max(18, Look.barInset)
        width: list.rowWidth
        tone: Notice.Warning
        text: qsTr("Leaving out updates is not supported by Arch or CachyOS. Programs can stop working when only some packages are new, so update the rest soon.")
    }

    EmptyState {
        anchors.centerIn: list
        visible: root.totalCount === 0
        busy: Backend.loading || root.checking
        plain: true
        title: busy || Backend.aur.updateCheckFailed ? "" : qsTr("Your system is up to date.")
    }
}
