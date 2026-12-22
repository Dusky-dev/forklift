pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Puts tags on one or many packages. Every click is saved at once.
Dialog {
    id: root

    /// the packages that are tagged
    property list<string> names
    readonly property TagStore store: Backend.tags

    maxWidth: 440

    function edit(packages: list<string>): void {
        names = packages;
        nameField.clear();
        open();
    }

    function addTag(): void {
        const name = nameField.text;
        if (store.isFree(name) && store.create(name) && store.assign(name, names, true))
            nameField.clear();
    }

    TagManager {
        id: manager
    }

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: root.names.length === 1 ? qsTr("Tags for %1").arg(root.names[0]) : qsTr("Edit tags")
            elide: Text.ElideRight
        }

        Muted {
            visible: root.names.length > 1
            width: body.width
            text: root.names.join(", ")
            elide: Text.ElideRight
        }

        Muted {
            visible: tagList.count === 0
            width: body.width
            text: qsTr("Tags are your own categories, such as “Work” or “Music”. The Installed page can be filtered by them.")
            font.pixelSize: Look.fontBody
            wrapMode: Text.WordWrap
        }

        Notice {
            width: body.width
            tone: Notice.Danger
            text: root.store.error
        }

        ListView {
            id: tagList
            width: body.width
            height: Math.min(contentHeight, 260)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.store.tags

            ScrollBar.vertical: ScrollBar {}

            delegate: AbstractButton {
                id: row

                required property appTag modelData
                // `revision` only makes the binding count again after a change
                readonly property int count: root.countOf(modelData.name, root.store.revision)
                readonly property bool all: count > 0 && count === root.names.length

                width: ListView.view.width - Look.gutter
                height: 40
                Accessible.role: Accessible.CheckBox
                Accessible.name: modelData.name
                Accessible.checkable: true
                Accessible.checked: all
                // some of them: a click completes the set
                onClicked: root.store.assign(modelData.name, root.names, !all)

                background: Rectangle {
                    radius: Look.radiusSmall
                    color: row.hovered ? Look.surfaceAlt : "transparent"
                    border.width: row.visualFocus ? 1 : 0
                    border.color: Look.accent
                }

                contentItem: Item {
                    Rectangle {
                        id: box
                        x: 8
                        width: 20
                        height: 20
                        radius: 6
                        anchors.verticalCenter: parent.verticalCenter
                        color: row.count > 0 ? Look.accent : Look.surface
                        border.width: row.count > 0 ? 0 : 1.5
                        border.color: Look.textMuted

                        Glyph {
                            visible: row.count > 0
                            anchors.centerIn: parent
                            size: 14
                            strokeWidth: 2.6
                            path: row.all ? "M5 12.5l4.5 4.5L19 7" : "M6 12h12"
                            color: Look.accentInk
                        }
                    }

                    Rectangle {
                        id: dot
                        anchors.left: box.right
                        anchors.leftMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        width: 10
                        height: 10
                        radius: 5
                        color: row.modelData.color
                    }

                    PlainText {
                        anchors.left: dot.right
                        anchors.leftMargin: 8
                        anchors.right: some.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.modelData.name
                        elide: Text.ElideRight
                    }

                    Muted {
                        id: some
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.count > 0 && !row.all ? qsTr("%1 of %2").arg(row.count).arg(root.names.length) : ""
                    }
                }

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                }
            }
        }

        Row {
            width: body.width
            spacing: 10

            TextInputField {
                id: nameField
                width: body.width - addButton.width - 10
                focus: true
                maximumLength: 40
                placeholderText: qsTr("New tag")
                Accessible.name: placeholderText
                onAccepted: root.addTag()
            }

            PillButton {
                id: addButton
                height: nameField.height
                tone: "soft"
                text: qsTr("Add")
                enabled: root.isFree(nameField.text, root.store.revision)
                onClicked: root.addTag()
            }
        }

        Row {
            anchors.right: body.right
            spacing: 10

            PillButton {
                visible: tagList.count > 0
                tone: "soft"
                text: qsTr("Manage tags")
                onClicked: manager.open()
            }

            PillButton {
                text: qsTr("Done")
                onClicked: root.close()
            }
        }
    }

    function countOf(tag: string, revision: int): int {
        return store.countOf(tag, names)
    }

    function isFree(name: string, revision: int): bool {
        return store.isFree(name)
    }
}
