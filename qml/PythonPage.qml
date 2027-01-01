pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

Item {
    id: root

    property string query
    /// one of the kinds of PythonClient.list
    property string kind: ""

    readonly property PythonClient client: Backend.python
    readonly property int stranded: countOf("stranded", client.revision)
    readonly property int used: countOf("used", client.revision)
    readonly property int hiding: countOf("hiding", client.revision)

    signal openPackage(string key)
    signal openSettings
    signal openEnvironments
    signal openEnvironment(string key)
    signal openUpdates

    // pip leaves no message when it is run in a terminal
    Component.onCompleted: if (Backend.pythonEnabled) client.refresh()

    // `revision` only makes the bindings ask again after a change.
    function countOf(kind: string, revision: int): int {
        return client.countOf(kind)
    }

    function listed(kind: string, query: string, revision: int): list<pythonPackage> {
        return client.list(kind, query)
    }

    // Those of the list that can be removed here.
    readonly property bool ticking: kind === "leftover" || kind === "stranded"
    readonly property var tickable: ticking ? list.model.filter(item => client.canRemove(item.key)).map(item => item.key) : []
    readonly property bool allTicked: tickable.length > 0 && tickable.every(key => actionFor(key, Backend.pendingPython) === "remove")
    readonly property var repairable: kind === "stranded" ? list.model.filter(item => client.canRepair(item.key)).map(item => item.key) : []

    /// What is to be done with a package; empty for nothing.
    function actionFor(key: string, pending: var): string {
        return pending.find(item => item.key === key)?.action ?? ""
    }

    function leftoverSize(revision: int): string {
        return Look.formatSize(client.sizeOf("leftover"))
    }

    // the last one of a kind that has its own chip is gone
    onStrandedChanged: if (stranded === 0 && kind === "stranded") kind = ""
    onUsedChanged: if (used === 0 && kind === "used") kind = ""
    onHidingChanged: if (hiding === 0 && kind === "hiding") kind = ""

    EmptyState {
        visible: !Backend.pythonEnabled
        anchors.centerIn: root
        title: qsTr("Python packages are turned off")
        text: qsTr("Turn them on in the settings to see what pip, pipx and uv installed.")
        action: qsTr("Open settings")
        onTriggered: root.openSettings()
    }

    PageHeader {
        id: pageHeader
        visible: Backend.pythonEnabled
        title: qsTr("Python")
        subtitle: qsTr("What pip, pipx and uv installed. Experimental.")
        actions: [
            Muted {
                anchors.verticalCenter: parent?.verticalCenter
                text: qsTr("%n package(s)", "", list.count)
            },
            PillButton {
                visible: root.tickable.length > 0
                tone: "soft"
                implicitHeight: 30
                text: root.allTicked ? qsTr("Untick all") : qsTr("Tick all")
                onClicked: Backend.setPythonPending(root.tickable, root.allTicked ? "" : "remove")
            },
            PillButton {
                visible: root.kind !== "leftover" && root.kind !== "stranded"
                implicitHeight: 30
                text: qsTr("Install an app")
                onClicked: installDialog.open()
            },
            PillButton {
                tone: "soft"
                implicitHeight: 30
                text: qsTr("Projects")
                Accessible.name: qsTr("Show the Python environments of your projects")
                onClicked: root.openEnvironments()
            },
            PillButton {
                tone: "soft"
                implicitHeight: 30
                text: qsTr("Your code…")
                Accessible.name: qsTr("Check your own code for the packages it uses")
                onClicked: foldersDialog.open()
            },
            PillButton {
                tone: "soft"
                implicitHeight: 30
                enabled: !root.client.loading
                text: root.client.loading ? qsTr("Reading…") : qsTr("Read again")
                onClicked: root.client.refresh()
            }
        ]

        Notice {
            visible: !root.client.checks.decided
            width: pageHeader.width - Look.gutter
            text: qsTr("Forklift can look up your Python packages in a public list of malware. That sends their names and versions, those in your projects too, to osv.dev, a service run by Google. You can change this under Settings, Sources, Safety.")

            PillButton {
                size: "small"
                text: qsTr("Turn on")
                Accessible.name: qsTr("Look up Python packages in the public list of malware")
                onClicked: root.client.checks.enabled = true
            }

            PillButton {
                size: "small"
                tone: "soft"
                text: qsTr("No thanks")
                onClicked: root.client.checks.enabled = false
            }
        }

        MalwareNotices {
            width: pageHeader.width - Look.gutter
            recognised: []
            onOpenPython: key => root.openPackage(key)
            onOpenEnvironment: key => root.openEnvironment(key)
        }

        Notice {
            visible: root.stranded > 0 && root.kind !== "stranded"
            width: pageHeader.width - Look.gutter
            tone: Notice.Warning
            text: qsTr("%n package(s) no longer work, because the Python they were installed for is gone.", "", root.stranded)

            PillButton {
                size: "small"
                tone: "soft"
                text: qsTr("Show")
                onClicked: root.kind = "stranded"
            }
        }

        Notice {
            visible: root.hiding > 0 && root.kind !== "hiding"
            width: pageHeader.width - Look.gutter
            tone: Notice.Warning
            text: qsTr("%n package(s) are used instead of the copy from pacman. Programs of the system can break on that.", "", root.hiding)

            PillButton {
                size: "small"
                tone: "soft"
                text: qsTr("Show")
                onClicked: root.kind = "hiding"
            }
        }

        Notice {
            visible: root.client.updateCount > 0
            width: pageHeader.width - Look.gutter
            text: qsTr("%n update(s) on the Updates page.", "", root.client.updateCount)

            PillButton {
                size: "small"
                tone: "soft"
                text: qsTr("Show")
                Accessible.name: qsTr("Show the Updates page")
                onClicked: root.openUpdates()
            }
        }

        Flow {
            width: pageHeader.width
            spacing: 8

            Repeater {
                model: ListModel {
                    ListElement { name: ""; label: qsTr("All"); always: true }
                    ListElement { name: "apps"; label: qsTr("Apps"); always: true }
                    ListElement { name: "libraries"; label: qsTr("Libraries"); always: true }
                    ListElement { name: "used"; label: qsTr("Used by your code"); always: false }
                    ListElement { name: "leftover"; label: qsTr("Leftovers"); always: true }
                    ListElement { name: "stranded"; label: qsTr("Not working"); always: false }
                    ListElement { name: "hiding"; label: qsTr("In place of pacman's"); always: false }
                }

                Chip {
                    required property string name
                    required property string label
                    required property bool always
                    readonly property int total: name.length > 0 ? root.countOf(name, root.client.revision) : 0

                    visible: always || total > 0
                    text: total > 0 ? label + "  " + total : label
                    current: root.kind === name
                    onClicked: root.kind = name
                }
            }
        }

        Muted {
            visible: root.kind === "leftover" && list.count > 0
            width: pageHeader.width - Look.gutter
            text: qsTr("These take up %1. They came along with something, and no installed package needs them now. %2 Tick what you want to remove.").arg(root.leftoverSize(root.client.revision))
                .arg(root.client.codeFolders.length > 0 ? qsTr("The code in your folders doesn't import them.") : qsTr("Scripts of your own still might."))
            wrapMode: Text.WordWrap
        }

        Notice {
            visible: root.repairable.length > 0
            width: pageHeader.width - Look.gutter
            text: qsTr("What you installed yourself can be installed again for the current Python. Apps from pip go to uv then, and what is left here can be removed.")

            PillButton {
                size: "small"
                text: qsTr("Install again")
                onClicked: Backend.setPythonPending(root.repairable, "repair")
            }
        }
    }

    PageList {
        id: list
        visible: Backend.pythonEnabled
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        anchors.bottom: root.bottom
        model: root.listed(root.kind, root.query, root.client.revision)

        delegate: PythonRow {
            width: list.rowWidth
            change: root.actionFor(modelData.key, Backend.pendingPython)
            tickable: root.tickable.includes(modelData.key)
            onOpen: root.openPackage(modelData.key)
            onTick: Backend.setPythonPending([modelData.key], change === "remove" ? "" : "remove")
        }
    }

    EmptyState {
        visible: Backend.pythonEnabled && list.count === 0
        anchors.centerIn: list
        plain: true
        busy: root.client.loading && root.client.count === 0
        text: busy ? qsTr("Reading the installed packages…")
            : root.client.count === 0 ? qsTr("Nothing here was installed with pip, pipx or uv.")
            : root.query.trim().length > 0 ? qsTr("No Python packages match “%1”.").arg(root.query)
            : root.kind === "leftover" ? qsTr("No leftovers.") : qsTr("None.")
    }

    PythonFoldersDialog {
        id: foldersDialog
    }

    PythonInstallDialog {
        id: installDialog
    }
}
