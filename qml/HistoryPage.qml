pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// What every run of the queue changed. A click on one shows its apps, to put removed ones back.
Item {
    id: root

    property string query
    readonly property History history: Backend.history
    readonly property list<historyRun> runs: query.length === 0 ? history.runs
        : history.runs.filter(run => run.removed.some(item => matches(item)) || run.added.some(item => matches(item)))

    signal openRun(run: historyRun)

    function matches(item: historyItem): bool {
        const wanted = query.trim().toLowerCase();
        return wanted.length === 0 || [item.name, item.title, item.summary].some(text => text.toLowerCase().includes(wanted));
    }

    PageHeader {
        id: pageHeader
        title: root.query.length > 0 ? qsTr("Results for “%1”").arg(root.query) : qsTr("History")
        subtitle: qsTr("What Forklift installed and removed. Open a change to put removed apps back.")
        actions: [
            PillButton {
                visible: root.history.runs.length > 0
                tone: "soft"
                text: qsTr("Clear history")
                onClicked: clearDialog.open()
            }
        ]
    }

    component Entry: Rectangle {
        id: entry

        required property historyItem modelData
        property bool gone: false

        implicitHeight: 30
        implicitWidth: line.implicitWidth + 22
        radius: height / 2
        color: gone ? Look.dangerSoft : Look.accentSoft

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

    PageList {
        id: list
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        anchors.bottom: root.bottom
        model: root.runs

        delegate: AbstractButton {
            id: run

            required property historyRun modelData
            readonly property list<historyItem> removed: modelData.removed.filter(item => item.requested)
            readonly property list<historyItem> added: modelData.added.filter(item => item.requested)
            /// the page of the run shows all of them
            readonly property int limit: 12
            readonly property int leftOut: Math.max(0, removed.length - limit) + Math.max(0, added.length - limit)

            width: list.rowWidth
            height: body.height + 32
            Accessible.name: time.text
            Accessible.description: counts.text
            onClicked: root.openRun(modelData)

            background: Card {
                hovered: run.hovered
                focused: run.visualFocus
            }

            contentItem: Item {
                Column {
                    id: body
                    x: 18
                    y: 16
                    width: run.width - 36
                    spacing: 12

                    Item {
                        width: body.width
                        height: 24

                        SectionTitle {
                            id: time
                            anchors.verticalCenter: parent.verticalCenter
                            text: Look.formatMoment(run.modelData.time)
                        }

                        Muted {
                            id: counts
                            anchors.left: time.right
                            anchors.leftMargin: 14
                            anchors.right: arrow.left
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

                        Glyph {
                            id: arrow
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            size: 18
                            path: "M9 5l7 7l-7 7"
                            color: run.hovered ? Look.accent : Look.textMuted
                        }
                    }

                    Flow {
                        visible: run.removed.length + run.added.length > 0
                        width: body.width
                        spacing: 8

                        Repeater {
                            model: run.removed.slice(0, run.limit)

                            Entry {
                                gone: true
                            }
                        }

                        Repeater {
                            model: run.added.slice(0, run.limit)

                            Entry {}
                        }

                        Muted {
                            visible: run.leftOut > 0
                            height: 30
                            verticalAlignment: Text.AlignVCenter
                            text: qsTr("and %1 more").arg(run.leftOut)
                        }
                    }
                }
            }

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }
        }
    }

    EmptyState {
        anchors.centerIn: root
        visible: root.runs.length === 0
        plain: root.query.length > 0
        glyph: root.query.length > 0 ? "" : "M4.5 8a9 9 0 1 1-1.4 5.5M4 3.5V8h4.5M12 7.5V12l3.5 2"
        title: root.query.length > 0 ? qsTr("Nothing in the history matches “%1”.").arg(root.query) : qsTr("Nothing has changed yet")
        text: root.query.length > 0 ? "" : qsTr("What you install and remove from now on is listed here, so that you can put removed apps back.")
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
                text: qsTr("Removed apps can no longer be put back from here. Nothing is installed or removed.")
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
