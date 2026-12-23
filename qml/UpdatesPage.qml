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
    signal updateSelected(repositories: bool, items: list<aurPackage>)

    readonly property list<aurPackage> aurUpdates: Backend.aur.updates
    readonly property int totalCount: filter.count + aurUpdates.length
    readonly property int skippedCount: Backend.skippedUpdates.length
    readonly property int skippedTotal: skippedCount + Backend.skippedAurUpdates.length
    readonly property int chosenCount: filter.count - skippedCount
    readonly property int chosenTotal: totalCount - skippedTotal
    readonly property bool checking: Backend.checkingUpdates || Backend.aur.checkingUpdates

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
            : qsTr("Untick what should stay as it is.")
        actions: [
            PillButton {
                tone: "soft"
                text: qsTr("Check again")
                enabled: !Backend.loading && !root.checking
                onClicked: Backend.reload()
            },
            PillButton {
                visible: root.totalCount > 1
                tone: "soft"
                text: root.skippedTotal > 0 ? qsTr("Select all") : qsTr("Select none")
                onClicked: {
                    const all = root.skippedTotal > 0;
                    Backend.skipUpdates(all ? [] : filter.shownNames());
                    Backend.skipAurUpdates(all ? [] : root.aurUpdates.map(item => item.name));
                }
            },
            PillButton {
                text: root.skippedTotal > 0 ? qsTr("Update %1 of %2").arg(root.chosenTotal).arg(root.totalCount) : qsTr("Update all")
                enabled: root.chosenCount > 0 || (root.canReviewAur && root.chosenTotal > 0)
                onClicked: root.updateSelected(root.chosenCount > 0, root.chosenAur())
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

        // these are not part of a system update
        Notice {
            width: pageHeader.width
            text: Backend.gitUpdateCount > 0 ? qsTr("%n project(s) on the Git page have a newer release.", "", Backend.gitUpdateCount) : ""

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
            visible: root.aurUpdates.length > 0
            height: visible ? implicitHeight : 0
            topPadding: filter.count > 0 ? 18 : 0
            spacing: list.spacing

            SectionTitle {
                text: qsTr("From the AUR")
            }

            Muted {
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
