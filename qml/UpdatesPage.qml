pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

Item {
    id: root

    signal openPackage(string name)
    signal openGit

    readonly property int skippedCount: Backend.skippedUpdates.length
    readonly property int chosenCount: filter.count - skippedCount

    PackageFilter {
        id: filter
        sourceModel: Backend.packages
        mode: PackageFilter.Updates
    }

    PageHeader {
        id: pageHeader
        title: filter.count > 0 ? qsTr("%n update(s) available", "", filter.count) : qsTr("Updates")
        subtitle: Backend.checkingUpdates ? qsTr("Checking the repositories…")
            : qsTr("Untick what should stay as it is.")
        actions: [
            PillButton {
                tone: "soft"
                text: qsTr("Check again")
                enabled: !Backend.loading && !Backend.checkingUpdates
                onClicked: Backend.reload()
            },
            PillButton {
                visible: filter.count > 1
                tone: "soft"
                text: root.skippedCount > 0 ? qsTr("Select all") : qsTr("Select none")
                onClicked: Backend.skipUpdates(root.skippedCount > 0 ? [] : filter.shownNames())
            },
            PillButton {
                text: root.skippedCount > 0 ? qsTr("Update %1 of %2").arg(root.chosenCount).arg(filter.count) : qsTr("Update all")
                enabled: root.chosenCount > 0
                onClicked: Backend.upgradeAll()
            }
        ]

        UpdateNoticeBox {
            width: pageHeader.width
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
            selectedByDefault: true
            selected: !Backend.skippedUpdates.includes(row.name)
            onToggleSelection: Backend.toggleUpdate(row.name)
            onClicked: root.openPackage(row.name)
        }
    }

    // Below the list, so that the rows stay where they are while they are unticked.
    Notice {
        id: partial
        // with nothing chosen there is nothing to warn about yet
        visible: root.skippedCount > 0 && root.chosenCount > 0
        x: Look.pagePadding
        anchors.bottom: root.bottom
        anchors.bottomMargin: Backend.selectedCount > 0 ? Look.selectionBarInset : 18
        width: list.rowWidth
        tone: Notice.Warning
        text: qsTr("Leaving out updates is not supported by Arch or CachyOS. Programs can stop working when only some packages are new, so update the rest soon.")
    }

    EmptyState {
        anchors.centerIn: list
        visible: filter.count === 0
        busy: Backend.loading || Backend.checkingUpdates
        plain: true
        title: busy ? "" : qsTr("Your system is up to date.")
    }
}
