pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// All tags, on the settings page. A click on one opens it.
Column {
    id: root

    readonly property TagStore store: Backend.tags
    property bool explained: true

    TagEditor {
        id: editor
    }

    function add(): void {
        if (store.isFree(nameField.text) && store.create(nameField.text))
            nameField.clear();
    }

    // `revision` only makes the binding count again after a change
    function isFree(name: string, revision: int): bool {
        return store.isFree(name);
    }

    spacing: 10

    Muted {
        visible: root.explained
        width: root.width
        text: qsTr("Tags are your own categories, such as “Work” or “Music”. The Installed page can be filtered by them.")
        wrapMode: Text.WordWrap
    }

    Notice {
        width: root.width
        tone: Notice.Danger
        text: root.store.error
    }

    Repeater {
        model: root.store.tags

        AbstractButton {
            id: row

            required property appTag modelData

            width: root.width
            height: 52
            Accessible.name: qsTr("Edit the tag %1").arg(modelData.name)
            onClicked: editor.edit(modelData.name)

            background: Card {
                hovered: row.hovered
                focused: row.visualFocus
            }

            contentItem: Item {
                TagMark {
                    id: mark
                    x: 18
                    anchors.verticalCenter: parent.verticalCenter
                    size: 20
                    dotSize: 14
                    color: row.modelData.color
                    icon: row.modelData.icon
                }

                PlainText {
                    anchors.left: parent.left
                    anchors.leftMargin: 50
                    anchors.right: hint.left
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.modelData.name
                    font.pixelSize: Look.fontLead
                    elide: Text.ElideRight
                }

                Muted {
                    id: hint
                    anchors.right: parent.right
                    anchors.rightMargin: 18
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Edit")
                }
            }

            HoverHandler {
                cursorShape: Qt.PointingHandCursor
            }
        }
    }

    Row {
        width: root.width
        spacing: 10

        TextInputField {
            id: nameField
            width: Math.min(320, root.width - addButton.width - 10)
            maximumLength: 40
            placeholderText: qsTr("New tag")
            Accessible.name: placeholderText
            onAccepted: root.add()
        }

        PillButton {
            id: addButton
            height: nameField.height
            tone: "soft"
            text: qsTr("Add")
            enabled: root.isFree(nameField.text, root.store.revision)
            onClicked: root.add()
        }
    }
}
