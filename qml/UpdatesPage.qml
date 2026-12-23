pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

Item {
    id: root

    /// False while an AUR review is open already.
    property bool canReviewAur: true

    signal openPackage(string name)
    signal openAur(item: aurPackage)
    signal openGit
    signal openPython(string key)
    signal updateSelected(repositories: bool, items: list<aurPackage>, python: bool)

    readonly property list<aurPackage> aurUpdates: Backend.aur.updates
    readonly property list<pythonUpdate> pythonUpdates: Backend.pythonEnabled ? Backend.python.updates : []
    readonly property int chosenPython: Backend.chosenPythonUpdates.length
    readonly property int totalCount: filter.count + aurUpdates.length + pythonUpdates.length
    readonly property int skippedCount: Backend.skippedUpdates.length
    readonly property int skippedTotal: skippedCount + Backend.skippedAurUpdates.length + pythonUpdates.length - chosenPython
    readonly property int chosenCount: filter.count - skippedCount
    readonly property int chosenTotal: totalCount - skippedTotal
    readonly property bool checking: Backend.checkingUpdates || Backend.aur.checkingUpdates || Backend.python.checkingUpdates

    function chosenAur(): list<aurPackage> {
        return aurUpdates.filter(item => !Backend.skippedAurUpdates.includes(item.name));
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
            : Backend.python.checkingUpdates ? qsTr("Checking the Python packages…")
            : qsTr("Untick what should stay as it is.")
        actions: [
            PillButton {
                tone: "soft"
                text: qsTr("Check again")
                enabled: !Backend.loading && !root.checking
                onClicked: {
                    if (Backend.pythonEnabled)
                        Backend.python.checkUpdates(true);
                    Backend.reload();
                }
            },
            PillButton {
                visible: root.totalCount > 1
                tone: "soft"
                text: root.skippedTotal > 0 ? qsTr("Select all") : qsTr("Select none")
                onClicked: {
                    const all = root.skippedTotal > 0;
                    Backend.skipUpdates(all ? [] : filter.shownNames());
                    Backend.skipAurUpdates(all ? [] : root.aurUpdates.map(item => item.name));
                    Backend.choosePythonUpdates(root.pythonUpdates.map(item => item.key), all);
                }
            },
            PillButton {
                text: root.skippedTotal > 0 ? qsTr("Update %1 of %2").arg(root.chosenTotal).arg(root.totalCount) : qsTr("Update all")
                enabled: root.chosenCount + root.chosenPython > 0 || (root.canReviewAur && root.chosenTotal > 0)
                onClicked: root.updateSelected(root.chosenCount > 0, root.chosenAur(), root.chosenPython > 0)
            }
        ]

        UpdateNoticeBox {
            width: pageHeader.width
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Warning
            text: Backend.aur.updateCheckFailed ? qsTr("The AUR could not be reached, so its updates may be missing.") : ""
        }

        Notice {
            width: pageHeader.width
            tone: Notice.Warning
            text: Backend.python.updateFailures.length > 0 ? qsTr("Some Python updates may be missing, because this did not answer: %1").arg(Backend.python.updateFailures.join(", ")) : ""
        }

        // these are not part of a system update
        Notice {
            width: pageHeader.width
            text: Backend.gitUpdateCount > 0 ? qsTr("%n project(s) on the Git page have something new.", "", Backend.gitUpdateCount) : ""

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
            visible: root.aurUpdates.length + root.pythonUpdates.length > 0
            height: visible ? implicitHeight : 0
            topPadding: filter.count > 0 ? 18 : 0
            spacing: list.spacing

            SectionTitle {
                visible: root.aurUpdates.length > 0
                text: qsTr("From the AUR")
            }

            Muted {
                visible: root.aurUpdates.length > 0
                width: parent.width
                wrapMode: Text.WordWrap
                text: filter.count > 0
                    ? qsTr("Built on your machine after the other updates. You review each PKGBUILD first.")
                    : qsTr("Built on your machine. You review each PKGBUILD first.")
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
                    // the AUR names no newer version, only its source has new commits
                    trailing: modelData.newSource ? qsTr("%1 → newest commit").arg(modelData.installedVersion)
                        : modelData.installedVersion + "  →  " + modelData.version
                    trailingColor: selected ? Look.accent : Look.textMuted
                    selectable: true
                    selected: !Backend.skippedAurUpdates.includes(modelData.name)
                    onToggleSelection: Backend.toggleAurUpdate(modelData.name)
                    onClicked: root.openAur(modelData)
                }
            }

            SectionTitle {
                visible: root.pythonUpdates.length > 0
                topPadding: root.aurUpdates.length > 0 ? 18 : 0
                text: qsTr("Python packages")
            }

            Muted {
                visible: root.pythonUpdates.length > 0
                width: parent.width
                wrapMode: Text.WordWrap
                text: qsTr("Apps from pipx and uv have an environment of their own. Packages from pip share what they need, so tick those only when you want them.")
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
                    trailing: modelData.latest.length === 0 ? qsTr("%1 → newest commit").arg(modelData.version)
                        : modelData.version + "  →  " + modelData.latest
                    trailingColor: selected ? Look.accent : Look.textMuted
                    selectable: true
                    selected: Backend.chosenPythonUpdates.includes(modelData.key)
                    onToggleSelection: Backend.choosePythonUpdates([modelData.key], !selected)
                    onClicked: root.openPython(modelData.key)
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
        anchors.bottomMargin: Backend.pendingCount > 0 ? Look.selectionBarInset : 18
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
