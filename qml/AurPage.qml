pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

Item {
    id: root

    property string query
    /// False while something else is being installed or reviewed.
    property bool canReview: true
    readonly property AurClient aur: Backend.aur
    readonly property bool searching: query.trim().length >= 2

    // those that wait some days between updates are left out of what updates everything
    readonly property list<aurPackage> dueUpdates: aur.updates.filter(item => !("pacman:" + item.name in Backend.pace.waiting))

    signal openAur(item: aurPackage)
    // Review several packages one after the other, then build them together.
    signal reviewAll(items: list<aurPackage>)
    signal openSettings

    onQueryChanged: debounce.restart()
    Component.onCompleted: if (Backend.aurEnabled) aur.search(query)

    Timer {
        id: debounce
        interval: 350
        onTriggered: if (Backend.aurEnabled) root.aur.search(root.query)
    }

    EmptyState {
        visible: !Backend.aurEnabled
        anchors.centerIn: root
        glyph: "M12 3 20 7.5v9L12 21l-8-4.5v-9zM4 7.5 12 12l8-4.5M12 12v9"
        title: qsTr("The AUR is turned off")
        text: qsTr("Turn it on in the settings to search and build community packages.")
        action: qsTr("Open settings")
        onTriggered: root.openSettings()
    }

    PageHeader {
        id: pageHeader
        visible: Backend.aurEnabled
        title: qsTr("AUR")
        subtitle: qsTr("Community packages, built on your machine. Not reviewed by CachyOS.")
        actions: [
            SortBox {
                id: sorting
                visible: packages.count > 1
                list: "aur"
                defaultOrder: AurClient.RelevanceOrder
                options: [
                    {"value": "name", "text": qsTr("Name"), "order": AurClient.NameOrder},
                    {"value": "votes", "text": qsTr("Votes"), "order": AurClient.VotesOrder},
                    {"value": "popularity", "text": qsTr("Popularity"), "order": AurClient.PopularityOrder},
                    {"value": "updated", "text": qsTr("Last updated"), "order": AurClient.UpdatedOrder}
                ]
            }
        ]

        UpdatesBanner {
            visible: !root.searching && count > 0
            width: pageHeader.width - Look.gutter
            count: root.dueUpdates.length
            action: count > 1 && root.canReview ? qsTr("Review and update all") : ""
            text: count > 1
                ? qsTr("Each update is built from a new PKGBUILD. Open a package to review it, or review all of them one after the other and build them together.")
                : qsTr("Each update is built from a new PKGBUILD. Open a package to review it before updating.")
            onTriggered: root.reviewAll(root.dueUpdates)
        }
    }

    PageList {
        id: packages
        visible: Backend.aurEnabled
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        anchors.bottom: root.bottom
        // without a search: the installed AUR packages, those with updates first
        model: root.aur.sorted(root.searching ? root.aur.results : root.aur.installed, sorting.order, sorting.reversed)

        delegate: AurRow {
            width: packages.rowWidth
            showVersion: !root.searching
            onClicked: root.openAur(modelData)
        }
    }

    EmptyState {
        visible: Backend.aurEnabled && packages.count === 0
        anchors.centerIn: packages
        busy: root.aur.searching
        title: !busy && root.aur.error.length === 0 && !root.searching && root.aur.checkingUpdates
            ? qsTr("Looking up your AUR packages…") : ""
        text: busy ? ""
            : root.aur.error.length > 0 ? root.aur.error
            : !root.searching ? qsTr("Type in the search field to find AUR packages.")
            : qsTr("No AUR packages match “%1”.").arg(root.query)
        textColor: root.aur.error.length > 0 ? Look.danger : Look.textMuted
    }
}
