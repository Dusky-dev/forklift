pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

// The apps of one run of the queue, like in Browse. Only what was removed can be undone:
// undoing an installation could take away something that is needed by now.
ScrollPage {
    id: root

    inset: Look.pagePadding - 8

    required property historyRun run

    readonly property list<historyItem> removed: run.removed.filter(item => item.requested)
    readonly property list<historyItem> added: run.added.filter(item => item.requested)
    /// What the button puts back. A package of a project has to be picked from its releases.
    readonly property list<historyItem> waiting: removed.filter(item => item.returnable && !comesFromProject(item)
        && !present(item, Backend.revision, Backend.flatpak.revision, Backend.python.revision + Backend.python.environments.revision)
        && !returning(item, Backend.pendingCount))

    signal back
    signal openPackage(string name)
    signal openFlatpak(string appId)
    signal openProject(string page)

    function present(item: historyItem, packages: int, flatpaks: int, python: int): bool {
        return Backend.isBack(item, packages, flatpaks, python);
    }

    // `count` only makes the binding ask again when the pending changes do.
    function returning(item: historyItem, count: int): bool {
        return count > 0 && Backend.isReturning(item);
    }

    function comesFromProject(item: historyItem): bool {
        return item.page.length > 0 && Backend.package(item.name).name.length === 0;
    }

    function toggle(item: historyItem): void {
        if (Backend.isReturning(item))
            Backend.keepRemoved(item);
        else if (comesFromProject(item))
            root.openProject(item.page);
        else
            Backend.putBack([item]);
    }

    function show(item: historyItem): void {
        if (item.kind === "flatpak")
            root.openFlatpak(item.name);
        else if (item.kind === "python")
            ; // without the package there is no page
        else if (Backend.package(item.name).name.length > 0)
            root.openPackage(item.name);
        else if (item.page.length > 0)
            root.openProject(item.page);
        else
            Backend.findInAur(item.name);
    }

    function alongNames(items: list<historyItem>): string {
        return items.filter(item => !item.requested).map(item => item.name).join(", ");
    }

    component Apps: Column {
        id: apps

        property alias title: heading.text
        property list<historyItem> items
        property bool gone: false
        /// what came along with them
        property string along

        readonly property int columns: Math.max(1, Math.floor((width + Look.gutter) / 330))

        width: parent?.width ?? 0
        visible: items.length > 0 || along.length > 0
        spacing: 12

        SectionTitle {
            id: heading
        }

        Flow {
            visible: apps.items.length > 0
            width: apps.width
            spacing: Look.gutter

            Repeater {
                model: apps.items

                HistoryCard {
                    id: card

                    required property historyItem modelData

                    width: Math.floor((apps.width - (apps.columns - 1) * Look.gutter) / apps.columns)
                    height: 104
                    item: modelData
                    gone: apps.gone
                    present: root.present(modelData, Backend.revision, Backend.flatpak.revision, Backend.python.revision + Backend.python.environments.revision)
                    otherCopy: apps.gone ? Backend.otherCopy(modelData, Backend.python.revision) : ""
                    queued: apps.gone && root.returning(modelData, Backend.pendingCount)
                    onReturnToggled: root.toggle(card.modelData)
                    onClicked: root.show(card.modelData)
                }
            }
        }

        Muted {
            visible: apps.along.length > 0
            width: apps.width
            text: (apps.gone ? qsTr("Also removed, because nothing else needed it: %1") : qsTr("Also installed, because it was needed: %1")).arg(apps.along)
            wrapMode: Text.WordWrap
        }
    }

    PillButton {
        tone: "soft"
        size: "small"
        text: qsTr("‹  Back")
        onClicked: root.back()
    }

    Item {
        width: parent.width
        height: 40

        Heading {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - putBack.width - 12
            text: Look.formatMoment(root.run.time)
            elide: Text.ElideRight
        }

        PillButton {
            id: putBack
            visible: root.waiting.length > 0
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Put all back")
            onClicked: Backend.putBack(root.waiting)
        }
    }

    Apps {
        title: qsTr("Removed")
        items: root.removed
        gone: true
        along: root.alongNames(root.run.removed)
    }

    Apps {
        title: qsTr("Installed")
        items: root.added
        along: root.alongNames(root.run.added)
    }
}
