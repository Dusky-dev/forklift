import QtQuick
import CachyOS.PackageInstaller

// Asks before a clone is taken off the list, and whether its folder goes too
Sheet {
    id: root

    property cloneItem clone
    readonly property bool deletable: clone.made && !clone.missing

    function openFor(item: cloneItem): void {
        clone = item;
        trash.checked = false;
        open();
    }

    firstButton: removeCancel

    contentItem: Column {
        id: removeBody
        spacing: 14

        CopyLine {
            width: removeBody.width
            text: qsTr("Remove %1?").arg(root.clone.name)
            font.pixelSize: Look.fontHeading
            font.weight: Font.Bold
        }

        CopyProse {
            width: removeBody.width
            plain: root.clone.missing ? qsTr("It is taken off the list.")
                : qsTr("It is taken off the list and gets no more updates. The folder %1 stays where it is.").arg(root.clone.location)
            visible: !trash.checked
            font.pixelSize: Look.fontBody
            muted: true
        }

        CopyProse {
            width: removeBody.width
            plain: qsTr("The folder %1 goes to the trash, with everything you changed or added in it.").arg(root.clone.location)
            visible: trash.checked
            font.pixelSize: Look.fontBody
            muted: true
        }

        OptionRow {
            id: trash
            visible: root.deletable
            width: removeBody.width
            text: qsTr("Move the folder to the trash too")
        }

        Row {
            anchors.right: removeBody.right
            spacing: 10

            PillButton {
                id: removeCancel
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            PillButton {
                tone: "danger"
                text: qsTr("Remove")
                onClicked: {
                    root.close();
                    Backend.clones.remove(root.clone.path, root.deletable && trash.checked);
                }
            }
        }
    }
}
