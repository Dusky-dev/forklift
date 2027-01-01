pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// The apps of one run of the queue, like in Browse, and why something of it failed. Only what was
// removed can be undone: undoing an installation could take away something that is needed by now,
// and pacman has no way back from an update.
ScrollPage {
    id: root

    inset: Look.pagePadding - 8

    required property historyRun run

    readonly property list<historyItem> removed: run.removed.filter(item => item.requested)
    readonly property list<historyItem> added: run.added.filter(item => item.requested)
    /// What the button puts back. A package of a project has to be picked from its releases.
    readonly property list<historyItem> waiting: removed.filter(item => item.returnable && !comesFromProject(item)
        && !present(item, Backend.revision + Backend.appImages.apps.length + Backend.clones.clones.length + Backend.binaries.tracked.length, Backend.flatpak.revision, Backend.python.revision + Backend.python.environments.revision)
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
        return item.page.length > 0 && (isFile(item) || Backend.package(item.name).name.length === 0);
    }

    // It is no package of any kind, and only its project knows it.
    function isFile(item: historyItem): bool {
        return ["appimage", "program", "clone"].includes(item.kind);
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
        else if (isFile(item)) {
            if (item.page.length > 0)
                root.openProject(item.page);
        }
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
                    present: root.present(modelData, Backend.revision + Backend.appImages.apps.length + Backend.clones.clones.length + Backend.binaries.tracked.length, Backend.flatpak.revision, Backend.python.revision + Backend.python.environments.revision)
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

    // One line for each, as an update of the system can have hundreds.
    component Lines: Column {
        id: lines

        property alias title: heading.text
        property list<historyItem> items
        property string along

        width: parent?.width ?? 0
        visible: items.length > 0 || along.length > 0
        spacing: 12

        SectionTitle {
            id: heading
        }

        Card {
            visible: lines.items.length > 0
            width: lines.width
            height: rows.height + 16

            Column {
                id: rows
                x: 8
                y: 8
                width: parent.width - 16

                Repeater {
                    model: lines.items

                    AbstractButton {
                        id: row

                        required property historyItem modelData

                        width: rows.width
                        height: 34
                        Accessible.name: modelData.title
                        Accessible.description: modelData.change
                        onClicked: root.show(modelData)

                        background: Rectangle {
                            radius: Look.radiusSmall
                            color: row.hovered || row.visualFocus ? Look.surfaceAlt : "transparent"
                        }

                        contentItem: Item {
                            AppIcon {
                                id: icon
                                x: 8
                                anchors.verticalCenter: parent.verticalCenter
                                pkgName: row.modelData.icon
                                size: 20
                            }

                            PlainText {
                                anchors.left: icon.right
                                anchors.leftMargin: 10
                                anchors.right: badge.left
                                anchors.rightMargin: 10
                                anchors.verticalCenter: parent.verticalCenter
                                text: row.modelData.title
                                elide: Text.ElideRight
                            }

                            SourceBadge {
                                id: badge
                                anchors.right: change.left
                                anchors.rightMargin: 14
                                anchors.verticalCenter: parent.verticalCenter
                                source: row.modelData.source
                            }

                            Muted {
                                id: change
                                anchors.right: parent.right
                                anchors.rightMargin: 8
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.min(implicitWidth, row.width / 2)
                                text: row.modelData.change
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                }
            }
        }

        Muted {
            visible: lines.along.length > 0
            width: lines.width
            text: qsTr("Also updated, because it was needed: %1").arg(lines.along)
            wrapMode: Text.WordWrap
        }
    }

    component Failure: Rectangle {
        id: failure

        required property historyFailure modelData

        width: parent?.width ?? 0
        height: told.height + 32
        radius: Look.radius
        color: Look.dangerSoft

        Column {
            id: told
            x: 16
            y: 16
            width: failure.width - 32
            spacing: 10

            SectionTitle {
                width: told.width
                text: failure.modelData.title
                color: Look.danger
                elide: Text.ElideRight
            }

            CopyText {
                visible: text.length > 0
                width: told.width
                text: failure.modelData.reason
            }

            Rectangle {
                visible: output.length > 0
                width: told.width
                height: Math.min(output.implicitHeight, 260)
                radius: Look.radiusSmall
                color: Look.window

                Flickable {
                    id: flick
                    anchors.fill: parent
                    clip: true
                    contentHeight: output.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    // the end says why
                    Component.onCompleted: Qt.callLater(() => contentY = Math.max(0, contentHeight - height))

                    ScrollBar.vertical: ScrollBar {}
                    WheelScroll {}

                    CopyText {
                        id: output
                        width: flick.width
                        padding: 10
                        rightPadding: 14
                        text: failure.modelData.output
                        wrapMode: TextEdit.WrapAnywhere
                        font.family: "monospace"
                        font.pixelSize: Look.fontSmall
                        Accessible.name: qsTr("Details")
                    }
                }
            }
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

    Repeater {
        model: root.run.failures

        Failure {}
    }

    Muted {
        visible: !root.run.failed && !root.run.effective
        width: parent.width
        text: [qsTr("Nothing had to change")].concat(root.run.actions).join("  ·  ")
        wrapMode: Text.WordWrap
    }

    Lines {
        title: qsTr("Not done")
        items: root.run.missed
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

    Lines {
        title: qsTr("Updated")
        items: root.run.updated.filter(item => item.requested)
        along: root.run.updated.filter(item => !item.requested).map(item => item.title + " " + item.change).join(", ")
    }
}
