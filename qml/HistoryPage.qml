pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtCore
import CachyOS.PackageInstaller

// What every run of the queue did, also those that failed. A click on one shows its apps, to put
// removed ones back.
Item {
    id: root

    property string query
    readonly property History history: Backend.history
    property list<historyRun> runs

    signal openRun(run: historyRun)

    function renew(): void {
        runs = history.find(query, remembered.show);
    }

    onQueryChanged: renew()
    Component.onCompleted: renew()

    Connections {
        target: root.history
        function onChanged(): void { root.renew(); }
    }

    Settings {
        id: remembered
        category: "history"
        /// "successful", "failed" or, when empty, all
        property string show: ""
        onShowChanged: root.renew()
    }

    PageHeader {
        id: pageHeader
        title: root.query.length > 0 ? qsTr("Results for “%1”").arg(root.query) : qsTr("History")
        subtitle: qsTr("What Forklift installed, updated and removed. Open a change to put removed apps back.")
        actions: [
            PillButton {
                visible: root.history.count > 0
                tone: "soft"
                text: qsTr("Clear history")
                onClicked: clearDialog.open()
            }
        ]
    }

    Row {
        id: filters
        x: Look.pagePadding
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        visible: root.history.count > 0
        height: visible ? implicitHeight : 0
        spacing: 8

        Repeater {
            model: ListModel {
                ListElement { show: ""; label: qsTr("All") }
                ListElement { show: "successful"; label: qsTr("Successful") }
                ListElement { show: "failed"; label: qsTr("Failed") }
            }

            PillButton {
                required property string show
                required property string label
                readonly property bool current: remembered.show === show

                size: "small"
                text: label
                tone: current ? "primary" : "soft"
                Accessible.checkable: true
                Accessible.checked: current
                onClicked: remembered.show = show
            }
        }
    }

    component Entry: Rectangle {
        id: entry

        required property historyItem modelData
        property bool gone: false
        /// it was updated
        property bool newer: false
        /// it did not happen
        property bool missed: false

        implicitHeight: 30
        implicitWidth: line.implicitWidth + 22
        radius: height / 2
        color: missed ? "transparent" : gone ? Look.dangerSoft : newer ? Look.surfaceAlt : Look.accentSoft
        border.width: missed ? 1 : 0
        border.color: Look.danger

        Row {
            id: line
            anchors.centerIn: parent
            spacing: 7

            PlainText {
                anchors.verticalCenter: line.verticalCenter
                text: entry.missed ? "✕" : entry.gone ? "−" : entry.newer ? "↑" : "+"
                color: Look.selectionInk(entry.gone || entry.missed)
                font.weight: Font.Bold
            }

            AppIcon {
                anchors.verticalCenter: line.verticalCenter
                pkgName: entry.modelData.icon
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
        anchors.top: filters.bottom
        anchors.topMargin: 14
        anchors.bottom: root.bottom
        model: root.runs

        delegate: AbstractButton {
            id: run

            required property historyRun modelData
            readonly property list<historyItem> removed: modelData.removed.filter(item => item.requested)
            readonly property list<historyItem> added: modelData.added.filter(item => item.requested)
            readonly property list<historyItem> updated: modelData.updated.filter(item => item.requested)
            readonly property list<historyItem> missed: modelData.missed.filter(item => item.requested)
            /// the page of the run shows all of them
            readonly property int limit: 12
            readonly property int leftOut: [removed, added, updated, missed].reduce((sum, items) => sum + Math.max(0, items.length - limit), 0)
            readonly property int shown: removed.length + added.length + updated.length + missed.length
            /// why it failed, in one line
            readonly property string reason: {
                const failure = modelData.failures.find(failure => failure.reason.length > 0) ?? modelData.failures[0];
                return failure === undefined ? "" : failure.reason.length > 0 ? failure.reason : qsTr("This did not work out: %1. Open it to see why.").arg(failure.title);
            }

            width: list.rowWidth
            height: body.height + 32
            Accessible.name: time.text
            Accessible.description: (verdict.visible ? verdict.text + ". " : "") + counts.text
            onClicked: root.openRun(modelData)

            background: Card {
                hovered: run.hovered
                focused: run.visualFocus
                border.color: run.hovered || run.visualFocus ? Look.accent : run.modelData.failed ? Look.danger : Look.border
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

                        Pill {
                            id: verdict
                            visible: run.modelData.failed
                            anchors.left: time.right
                            anchors.leftMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: run.modelData.effective ? qsTr("Partly failed") : qsTr("Failed")
                            ink: Look.danger
                            color: Look.dangerSoft
                        }

                        Muted {
                            id: counts
                            anchors.left: verdict.visible ? verdict.right : time.right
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
                                if (run.modelData.updated.length > 0)
                                    parts.push(qsTr("Updated: %1").arg(run.modelData.updated.length));
                                if (run.modelData.missed.length > 0)
                                    parts.push(qsTr("Not done: %1").arg(run.modelData.missed.length));
                                if (parts.length === 0 && !run.modelData.failed)
                                    parts.push(qsTr("Nothing had to change"));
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

                    PlainText {
                        visible: run.modelData.failed && text.length > 0
                        width: body.width
                        text: run.reason
                        color: Look.danger
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }

                    Muted {
                        visible: run.shown === 0 && !run.modelData.failed && text.length > 0
                        width: body.width
                        text: run.modelData.actions.join("  ·  ")
                        elide: Text.ElideRight
                    }

                    Flow {
                        visible: run.shown > 0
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

                        Repeater {
                            model: run.updated.slice(0, run.limit)

                            Entry {
                                newer: true
                            }
                        }

                        Repeater {
                            model: run.missed.slice(0, run.limit)

                            Entry {
                                missed: true
                            }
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
        plain: root.query.length > 0 || filtered
        readonly property bool filtered: root.history.count > 0 && root.query.length === 0
        glyph: plain ? "" : "M4.5 8a9 9 0 1 1-1.4 5.5M4 3.5V8h4.5M12 7.5V12l3.5 2"
        title: root.query.length > 0 ? qsTr("Nothing in the history matches “%1”.").arg(root.query)
            : filtered ? (remembered.show === "failed" ? qsTr("Nothing has failed.") : qsTr("Nothing has worked out yet.")) : qsTr("Nothing has changed yet")
        text: plain ? "" : qsTr("What you install, update and remove from now on is listed here, so that you can put removed apps back.")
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
