import QtQuick
import CachyOS.PackageInstaller

// Asks before a program is deleted from a bin folder
Sheet {
    id: root

    property binaryItem program

    function openFor(item: binaryItem): void {
        program = item;
        open();
    }

    firstButton: removeCancel

    contentItem: Column {
        id: removeBody
        spacing: 14

        Heading {
            width: removeBody.width
            text: qsTr("Remove %1?").arg(root.program.name)
            elide: Text.ElideRight
        }

        Muted {
            width: removeBody.width
            text: qsTr("The file %1 is deleted. Settings the program saved in your home directory are kept.").arg(root.program.location)
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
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
                    Backend.binaries.remove(root.program.path);
                }
            }
        }
    }
}
