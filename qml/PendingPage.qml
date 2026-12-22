pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

// Everything collected to install and remove. Nothing happens to it before Apply.
Item {
    id: root

    property bool canApply: true
    readonly property int aurCount: Backend.pendingAur.length

    signal openPackage(string name)
    signal openAur(item: aurPackage)
    signal apply

    PageHeader {
        id: pageHeader
        title: Backend.pendingCount > 0 ? qsTr("Pending changes: %1").arg(Backend.pendingCount) : qsTr("Pending")
        subtitle: aurOnly ? qsTr("You review each AUR package before it is built.")
            : root.aurCount > 0 ? qsTr("The AUR packages come last: you review each of them before it is built.")
            : Backend.pendingCount > 0 ? qsTr("You see everything that will change before it starts.") : ""
        readonly property bool aurOnly: root.aurCount > 0 && root.aurCount === Backend.pendingCount
        actions: [
            PillButton {
                visible: Backend.pendingCount > 0
                tone: "soft"
                text: qsTr("Clear")
                onClicked: Backend.clearPending()
            },
            PillButton {
                visible: Backend.pendingCount > 0
                enabled: root.canApply
                text: qsTr("Apply")
                onClicked: root.apply()
            }
        ]
    }

    PageList {
        id: list
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        anchors.bottom: root.bottom
        bottomMargin: 18
        // in the order it is done
        model: Backend.pendingInstall.map(name => ({"name": name, "kind": "install"}))
            .concat(Backend.pendingRemove.map(name => ({"name": name, "kind": "remove"})))
            .concat(Backend.pendingAur.map(item => ({"name": item.name, "kind": "aur", "item": item})))

        delegate: PackageRow {
            id: row

            required property var modelData
            readonly property bool fromAur: modelData.kind === "aur"
            readonly property packageInfo pkg: Backend.package(modelData.name)

            width: list.rowWidth
            pkgName: modelData.name
            title: pkg.title.length > 0 ? pkg.title : modelData.name
            summary: fromAur ? modelData.item.description : pkg.summary
            source: fromAur ? "aur" : pkg.source
            queueable: true
            queued: true
            forRemoval: modelData.kind === "remove"
            onToggleQueued: {
                if (fromAur)
                    Backend.toggleAurPending(modelData.item);
                else
                    Backend.togglePending(modelData.name);
            }
            onClicked: {
                if (fromAur)
                    root.openAur(modelData.item);
                else
                    root.openPackage(modelData.name);
            }
        }
    }

    EmptyState {
        anchors.centerIn: root
        visible: Backend.pendingCount === 0
        glyph: "M4 6h11M4 12h11M4 18h7M18 14v6M15 17h6"
        title: qsTr("Nothing is pending")
        text: qsTr("Click the install or remove icon of an app to collect it here, then apply everything in one go.")
    }
}
