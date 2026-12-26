pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import CachyOS.PackageInstaller

// The Python environments of the user's projects: those that are managed here, and others that were found
Item {
    id: root

    readonly property PythonEnvironments client: Backend.python.environments
    readonly property var managed: client.list.filter(item => item.managed)
    readonly property var found: sorted(client.list.filter(item => !item.managed), order)
    property string order: "used"

    signal back
    signal openEnvironment(string key)

    function sorted(items: var, order: string): var {
        return order === "size" ? items.sort((a, b) => b.size - a.size) : order === "used" ? items.sort((a, b) => a.used - b.used) : items;
    }

    function total(items: var): string {
        return Look.formatSize(items.reduce((sum, item) => sum + item.size, 0));
    }

    FolderDialog {
        id: picker
        title: qsTr("Choose a project, or the environment in it")
        currentFolder: StandardPaths.writableLocation(StandardPaths.HomeLocation)
        onAccepted: root.client.addFolder(selectedFolder)
    }

    PythonTrashDialog {
        id: trashDialog
    }

    PythonFoldersDialog {
        id: foldersDialog
    }

    PageHeader {
        id: pageHeader
        title: qsTr("Projects")
        subtitle: qsTr("Environments that belong to your own code, such as .venv.")
        actions: [
            PillButton {
                tone: "soft"
                implicitHeight: 30
                text: qsTr("‹  Back")
                onClicked: root.back()
            },
            PillButton {
                tone: "soft"
                implicitHeight: 30
                text: qsTr("Add one…")
                onClicked: picker.open()
            },
            PillButton {
                implicitHeight: 30
                tone: root.client.searching ? "soft" : "primary"
                text: root.client.searching ? qsTr("Stop") : qsTr("Search my home folder")
                onClicked: root.client.searching ? root.client.stop() : root.client.searchHome()
            }
        ]

        Notice {
            visible: root.client.searching
            width: pageHeader.width - Look.gutter
            text: qsTr("Searching your home folder. Folders looked at: %1").arg(root.client.looked)
        }

        Muted {
            visible: !root.client.searching
            width: pageHeader.width - Look.gutter
            text: Backend.python.codeFolders.length > 0
                ? qsTr("Forklift finds those in the folders with your code by itself, and changes nothing until you press Manage. The search looks everywhere in your home folder, for old ones too.")
                : qsTr("Choose the folders with your code to have those in there found by themselves, or search your whole home folder. Nothing is changed until you press Manage.")
            wrapMode: Text.WordWrap
        }

        PillButton {
            visible: Backend.python.codeFolders.length === 0 && !root.client.searching
            size: "small"
            tone: "soft"
            text: qsTr("Choose folders…")
            onClicked: foldersDialog.open()
        }
    }

    PageList {
        id: list
        anchors.top: pageHeader.bottom
        anchors.topMargin: 14
        anchors.bottom: root.bottom
        model: [...(root.managed.length > 0 ? [{"title": qsTr("Managed"), "found": false}] : []), ...root.managed,
            ...(root.found.length > 0 ? [{"title": qsTr("Found: %1, %2 together").arg(root.found.length).arg(root.total(root.found)), "found": true}] : []), ...root.found]

        delegate: Loader {
            id: entry

            required property var modelData

            width: list.rowWidth
            sourceComponent: modelData.title !== undefined ? heading : row

            Component {
                id: heading

                Item {
                    height: 44

                    SectionTitle {
                        anchors.left: parent.left
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 8
                        text: entry.modelData.title
                    }

                    Row {
                        visible: entry.modelData.found
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 4
                        spacing: 6

                        Repeater {
                            model: [{"value": "used", "text": qsTr("Longest unused")}, {"value": "size", "text": qsTr("Largest")}, {"value": "name", "text": qsTr("Name")}]

                            Chip {
                                required property var modelData

                                small: true
                                text: modelData.text
                                current: root.order === modelData.value
                                onClicked: root.order = modelData.value
                            }
                        }
                    }
                }
            }

            Component {
                id: row

                AbstractButton {
                    id: card

                    readonly property pythonEnvironment item: entry.modelData

                    implicitHeight: 64
                    hoverEnabled: true
                    Accessible.name: item.name
                    onClicked: root.openEnvironment(item.key)

                    background: Card {
                        hovered: card.hovered
                        focused: card.visualFocus
                    }

                    contentItem: Item {
                        id: body

                        Column {
                            id: texts
                            anchors.left: body.left
                            anchors.leftMargin: 16
                            anchors.right: buttons.left
                            anchors.rightMargin: 14
                            anchors.verticalCenter: body.verticalCenter
                            spacing: 3

                            Row {
                                width: texts.width
                                spacing: 8

                                PlainText {
                                    width: Math.min(implicitWidth, texts.width - about.width - 8)
                                    text: card.item.name
                                    font.pixelSize: Look.fontLead
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                }

                                Muted {
                                    id: about
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: card.item.gone ? qsTr("The environment is gone")
                                        : !card.item.working ? qsTr("Doesn't work: Python %1 is gone").arg(card.item.python)
                                        : [Look.formatSize(card.item.size), qsTr("Packages: %1").arg(card.item.count), card.item.used > 0 ? qsTr("Last used: %1").arg(Look.formatDay(card.item.used)) : ""].filter(part => part.length > 0).join(" · ")
                                    color: card.item.gone || !card.item.working ? Look.warning : Look.textMuted
                                }
                            }

                            Muted {
                                width: texts.width
                                text: Backend.python.shortPaths([card.item.key])[0] + (card.item.gone || card.item.working ? "" : " · " + Look.formatSize(card.item.size) + " · " + qsTr("Last used: %1").arg(Look.formatDay(card.item.used)))
                                elide: Text.ElideMiddle
                            }
                        }

                        Row {
                            id: buttons
                            anchors.right: body.right
                            anchors.rightMargin: 12
                            anchors.verticalCenter: body.verticalCenter
                            spacing: 8

                            PillButton {
                                visible: !card.item.managed && card.item.working
                                size: "small"
                                tone: "soft"
                                text: qsTr("Manage")
                                Accessible.name: qsTr("Manage %1").arg(card.item.name)
                                onClicked: root.client.manage(card.item.key, true)
                            }

                            PillButton {
                                visible: card.item.gone
                                size: "small"
                                tone: "soft"
                                text: qsTr("Take off")
                                Accessible.name: qsTr("Take %1 off the list").arg(card.item.name)
                                onClicked: root.client.manage(card.item.key, false)
                            }

                            PillButton {
                                visible: !card.item.managed && card.item.foreign.length === 0
                                size: "small"
                                tone: "danger"
                                text: qsTr("Delete…")
                                Accessible.name: qsTr("Move the environment of %1 to the trash").arg(card.item.name)
                                onClicked: trashDialog.openFor(card.item)
                            }
                        }
                    }

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                }
            }
        }
    }

    EmptyState {
        visible: root.client.list.length === 0
        anchors.centerIn: list
        plain: true
        busy: root.client.loading
        text: busy ? qsTr("Looking for environments…") : root.client.searched ? qsTr("There are no environments in your home folder.") : qsTr("No environments found yet.")
    }
}
