pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// What was removed, to put it back, and everything the queue did. Only what was removed can
// be undone here: undoing an installation could take away something that is needed by now.
Item {
    id: root

    property string query
    /// Every change is listed, not only the removed apps.
    property bool everything: false
    readonly property History history: Backend.history

    readonly property list<historyItem> removed: missing(history.removed).filter(item => matches(item))
    readonly property list<historyRun> runs: query.length === 0 ? history.runs
        : history.runs.filter(run => run.removed.some(item => matches(item)) || run.added.some(item => matches(item)))

    signal openPackage(string name)
    signal openFlatpak(string appId)
    signal openProject(string page)

    function matches(item: historyItem): bool {
        const wanted = query.trim().toLowerCase();
        return wanted.length === 0 || [item.name, item.title, item.summary].some(text => text.toLowerCase().includes(wanted));
    }

    // Those that are not installed again.
    function missing(items: list<historyItem>): list<historyItem> {
        const packages = Backend.revision;
        const flatpaks = Backend.flatpak.revision;
        const python = Backend.python.revision;
        return items.filter(item => !Backend.isBack(item, packages, flatpaks, python));
    }

    // `count` only makes the binding ask again when the pending changes do.
    function returning(item: historyItem, count: int): bool {
        return count > 0 && Backend.isReturning(item);
    }

    function toggle(item: historyItem): void {
        if (Backend.isReturning(item))
            Backend.keepRemoved(item);
        else if (item.page.length > 0 && Backend.package(item.name).name.length === 0)
            root.openProject(item.page); // which has the packages to choose from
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

    function when(seconds: real): string {
        const date = new Date(seconds * 1000);
        const day = new Date(date.getFullYear(), date.getMonth(), date.getDate());
        const now = new Date();
        const days = Math.round((new Date(now.getFullYear(), now.getMonth(), now.getDate()).getTime() - day.getTime()) / 86400000);
        const time = date.toLocaleTimeString(Qt.locale(), Locale.ShortFormat);
        return days === 0 ? qsTr("Today, %1").arg(time) : days === 1 ? qsTr("Yesterday, %1").arg(time)
            : qsTr("%1, %2").arg(date.toLocaleDateString(Qt.locale(), Locale.ShortFormat)).arg(time);
    }

    PageHeader {
        id: pageHeader
        title: root.query.length > 0 ? qsTr("Results for “%1”").arg(root.query) : qsTr("History")
        subtitle: root.everything ? qsTr("What Forklift installed and removed, the newest first.")
            : qsTr("Apps you removed with Forklift. Putting one back installs its current version.")
        actions: [
            PillButton {
                visible: root.history.runs.length > 0
                tone: "soft"
                text: qsTr("Clear history")
                onClicked: clearDialog.open()
            }
        ]

        Row {
            spacing: 8

            Chip {
                text: qsTr("Removed apps")
                current: !root.everything
                onClicked: root.everything = false
            }

            Chip {
                text: qsTr("All changes")
                current: root.everything
                onClicked: root.everything = true
            }
        }
    }

    GridView {
        id: grid

        readonly property int columns: Math.max(1, Math.floor(width / 330))

        visible: !root.everything
        anchors.top: pageHeader.bottom
        anchors.topMargin: 18
        anchors.bottom: root.bottom
        x: Look.pagePadding
        // every card keeps a gap on its right, so the grid is one gutter wider to end flush with the header
        width: root.width - 2 * Look.pagePadding + Look.gutter
        cellWidth: Math.floor(width / columns)
        cellHeight: 126
        bottomMargin: Backend.pendingCount > 0 ? Look.selectionBarInset : 0
        boundsBehavior: Flickable.StopAtBounds
        model: root.removed
        clip: true

        ScrollBar.vertical: ScrollBar {}

        WheelScroll {}

        delegate: HistoryCard {
            id: card

            required property historyItem modelData

            item: modelData
            width: grid.cellWidth - Look.gutter
            height: grid.cellHeight - Look.gutter
            note: qsTr("Removed: %1").arg(root.when(modelData.time))
            queued: root.returning(modelData, Backend.pendingCount)
            onToggled: root.toggle(card.modelData)
            onClicked: root.show(card.modelData)
        }
    }

    component Entry: AbstractButton {
        id: entry

        required property historyItem modelData
        property bool gone: false

        implicitHeight: 30
        implicitWidth: line.implicitWidth + 22
        Accessible.name: gone ? qsTr("%1, removed").arg(modelData.title) : qsTr("%1, installed").arg(modelData.title)
        onClicked: root.show(modelData)

        background: Rectangle {
            radius: height / 2
            color: entry.gone ? Look.dangerSoft : Look.accentSoft
            border.width: entry.hovered || entry.visualFocus ? 1 : 0
            border.color: Look.selectionInk(entry.gone)
        }

        contentItem: Item {
            Row {
                id: line
                anchors.centerIn: parent
                spacing: 7

                PlainText {
                    anchors.verticalCenter: line.verticalCenter
                    text: entry.gone ? "−" : "+"
                    color: Look.selectionInk(entry.gone)
                    font.weight: Font.Bold
                }

                AppIcon {
                    anchors.verticalCenter: line.verticalCenter
                    pkgName: entry.modelData.kind === "package" ? entry.modelData.name : entry.modelData.kind + "/" + entry.modelData.name
                    size: 18
                }

                PlainText {
                    anchors.verticalCenter: line.verticalCenter
                    text: entry.modelData.title
                    font.pixelSize: Look.fontLabel
                }
            }
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }

    PageList {
        id: list
        visible: root.everything
        anchors.top: pageHeader.bottom
        anchors.topMargin: 18
        anchors.bottom: root.bottom
        // an opened list of dependencies must not turn up in another entry
        reuseItems: false
        model: root.runs

        delegate: Card {
            id: run

            required property historyRun modelData
            readonly property list<historyItem> removed: modelData.removed.filter(item => item.requested)
            readonly property list<historyItem> added: modelData.added.filter(item => item.requested)
            /// what the button puts back; a package of a project has to be picked from its releases
            readonly property list<historyItem> missing: root.missing(removed).filter(item => item.returnable && item.page.length === 0)
            readonly property list<historyItem> waiting: missing.filter(item => !root.returning(item, Backend.pendingCount))
            readonly property string along: names(modelData.removed)
            readonly property string alongAdded: names(modelData.added)
            property bool opened: false

            function names(items: list<historyItem>): string {
                return items.filter(item => !item.requested).map(item => item.name).join(", ");
            }

            width: list.rowWidth
            height: body.height + 32

            Column {
                id: body
                x: 18
                y: 16
                width: run.width - 36
                spacing: 12

                Item {
                    width: body.width
                    height: 32

                    SectionTitle {
                        id: time
                        anchors.verticalCenter: parent.verticalCenter
                        text: root.when(run.modelData.time)
                    }

                    Muted {
                        anchors.left: time.right
                        anchors.leftMargin: 14
                        anchors.right: putBack.left
                        anchors.rightMargin: 12
                        anchors.baseline: time.baseline
                        elide: Text.ElideRight
                        text: {
                            const parts = [];
                            if (run.modelData.removed.length > 0)
                                parts.push(qsTr("Removed: %1").arg(run.modelData.removed.length));
                            if (run.modelData.added.length > 0)
                                parts.push(qsTr("Installed: %1").arg(run.modelData.added.length));
                            return parts.join("  ·  ");
                        }
                    }

                    PillButton {
                        id: putBack
                        visible: run.missing.length > 0
                        enabled: run.waiting.length > 0
                        anchors.right: parent.right
                        size: "small"
                        tone: "soft"
                        text: run.waiting.length === 0 ? qsTr("Will be installed") : qsTr("Put back what was removed")
                        onClicked: Backend.putBack(run.waiting)
                    }
                }

                Flow {
                    visible: run.removed.length + run.added.length > 0
                    width: body.width
                    spacing: 8

                    Repeater {
                        model: run.removed

                        Entry {
                            gone: true
                        }
                    }

                    Repeater {
                        model: run.added

                        Entry {}
                    }
                }

                Muted {
                    visible: text.length > 0
                    width: body.width
                    text: [run.along.length > 0 ? qsTr("Removed with them: %1").arg(run.along) : "",
                        run.alongAdded.length > 0 ? qsTr("Installed with them: %1").arg(run.alongAdded) : ""].filter(line => line.length > 0).join("\n")
                    wrapMode: Text.WordWrap
                    elide: Text.ElideRight
                    maximumLineCount: run.opened ? 1000 : 2

                    TapHandler {
                        onTapped: run.opened = !run.opened
                    }
                }
            }
        }
    }

    EmptyState {
        anchors.centerIn: root
        visible: root.everything ? root.runs.length === 0 : root.removed.length === 0
        plain: root.query.length > 0
        glyph: root.query.length > 0 ? "" : "M4.5 8a9 9 0 1 1-1.4 5.5M4 3.5V8h4.5M12 7.5V12l3.5 2"
        title: root.query.length > 0 ? qsTr("Nothing in the history matches “%1”.").arg(root.query)
            : root.everything ? qsTr("Nothing has changed yet") : qsTr("No removed apps")
        text: root.query.length > 0 ? "" : root.everything ? qsTr("What you install and remove from now on is listed here.")
            : qsTr("Apps you remove from now on are listed here, so that you can put them back.")
    }

    Dialog {
        id: clearDialog

        contentItem: Column {
            id: clearBody
            spacing: 16

            Heading {
                width: clearBody.width
                text: qsTr("Clear the history?")
                wrapMode: Text.WordWrap
            }

            Muted {
                width: clearBody.width
                text: qsTr("The list of removed apps goes with it. Nothing is installed or removed.")
                font.pixelSize: Look.fontBody
                wrapMode: Text.WordWrap
            }

            Row {
                anchors.right: clearBody.right
                spacing: 10

                PillButton {
                    tone: "soft"
                    text: qsTr("Cancel")
                    onClicked: clearDialog.close()
                }

                PillButton {
                    tone: "danger"
                    text: qsTr("Clear history")
                    onClicked: {
                        root.history.clear();
                        clearDialog.close();
                    }
                }
            }
        }
    }
}
