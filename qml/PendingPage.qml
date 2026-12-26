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
    signal openFlatpak(string appId, string copy)
    signal openPython(string key)
    signal openEnvironment(string key)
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
            .concat(Backend.pendingFlatpak.map(app => ({"name": app.title, "kind": "flatpak", "app": app})))
            .concat(Backend.pendingPython.map(item => ({"name": item.name, "kind": "python", "item": item})))
            .concat(Backend.pendingAur.map(item => ({"name": item.name, "kind": "aur", "item": item})))

        delegate: PackageRow {
            id: row

            required property var modelData
            readonly property bool fromAur: modelData.kind === "aur"
            readonly property bool fromFlatpak: modelData.kind === "flatpak"
            readonly property bool fromPython: modelData.kind === "python"
            readonly property packageInfo pkg: Backend.package(fromFlatpak || fromPython ? "" : modelData.name)

            width: list.rowWidth
            pkgName: fromFlatpak ? "flatpak/" + modelData.app.id : fromPython ? "python/" + modelData.name : modelData.name
            title: pkg.title.length > 0 ? pkg.title : modelData.name
            summary: fromAur ? modelData.item.description : fromPython ? modelData.item.summary : fromFlatpak ? modelData.app.id : pkg.summary
            source: fromAur ? "aur" : fromFlatpak ? "flatpak" : fromPython ? modelData.item.origin : pkg.source
            queuedText: !fromPython ? "" : modelData.item.action === "move" ? qsTr("Will move to uv") : modelData.item.action === "repair" ? qsTr("Will be installed again")
                : modelData.item.action === "add" ? qsTr("Will be added to %1").arg(modelData.item.app) : modelData.item.action === "update" ? qsTr("Will be updated in %1").arg(modelData.item.app) : modelData.item.action === "take" ? qsTr("Will be taken out of %1").arg(modelData.item.app) : ""
            queueable: true
            queued: true
            forRemoval: modelData.kind === "remove" || (fromPython && ["remove", "take"].includes(modelData.item.action)) || (fromFlatpak && modelData.app.removal)
            onToggleQueued: {
                if (fromAur)
                    Backend.toggleAurPending(modelData.item);
                else if (fromFlatpak)
                    Backend.toggleFlatpakPending(modelData.app.id, modelData.app.key);
                else if (fromPython)
                    Backend.setPythonPending([modelData.item.key], "");
                else
                    Backend.togglePending(modelData.name);
            }
            onClicked: {
                if (fromAur)
                    root.openAur(modelData.item);
                else if (fromFlatpak)
                    root.openFlatpak(modelData.app.id, modelData.app.key);
                else if (fromPython && modelData.item.action === "install")
                    ; // it has no page
                else if (fromPython && modelData.item.origin === "project")
                    root.openEnvironment(modelData.item.environment);
                else if (fromPython)
                    root.openPython(modelData.item.environment.length > 0 ? modelData.item.environment : modelData.item.key);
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
        text: qsTr("Press Install or Remove on an app to collect it here, then apply everything in one go.")
    }
}
