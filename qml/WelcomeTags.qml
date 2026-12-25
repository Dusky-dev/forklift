pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// The tags in the walkthrough: some to start with, how they look on an app, and the list of the
// settings.
Column {
    id: root

    readonly property TagStore store: Backend.tags

    // `revision` only makes the binding look again after a change
    function isFree(name: string, revision: int): bool {
        return store.isFree(name);
    }

    spacing: 22

    Flow {
        width: root.width
        spacing: 8

        Repeater {
            model: ListModel {
                ListElement { label: qsTr("Work"); mark: "work" }
                ListElement { label: qsTr("Games"); mark: "game" }
                ListElement { label: qsTr("Music"); mark: "music" }
                ListElement { label: qsTr("Design"); mark: "brush" }
                ListElement { label: qsTr("Coding"); mark: "code" }
                ListElement { label: qsTr("Favourites"); mark: "star" }
            }

            PillButton {
                required property string label
                required property string mark

                tone: "soft"
                text: "+ " + label
                Accessible.name: qsTr("Add the tag %1").arg(label)
                enabled: root.isFree(label, root.store.revision)
                onClicked: {
                    if (root.store.create(label))
                        root.store.setIcon(label, mark);
                }
            }
        }
    }

    Card {
        id: example
        width: root.width
        height: 72

        Image {
            id: exampleIcon
            x: 16
            anchors.verticalCenter: example.verticalCenter
            width: 40
            height: 40
            source: "icons/forklift.png"
            sourceSize: Qt.size(80, 80)
        }

        Column {
            anchors.left: exampleIcon.right
            anchors.leftMargin: 14
            anchors.right: example.right
            anchors.rightMargin: 16
            anchors.verticalCenter: example.verticalCenter
            spacing: 5

            PlainText {
                text: "Forklift"
                font.pixelSize: Look.fontLead
                font.weight: Font.DemiBold
            }

            Muted {
                visible: root.store.tags.length === 0
                text: qsTr("Your tags will show up here, under the name of the app.")
            }

            Row {
                visible: root.store.tags.length > 0
                spacing: 6

                Repeater {
                    model: root.store.tags.slice(0, 3)

                    TagPill {
                        required property appTag modelData

                        text: modelData.name
                        dotColor: modelData.color
                        icon: modelData.icon
                        maxWidth: 130
                    }
                }
            }
        }
    }

    SettingsTags {
        explained: false
        width: root.width
    }
}
