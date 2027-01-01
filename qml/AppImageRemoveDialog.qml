import QtQuick
import CachyOS.PackageInstaller

// Asks before an AppImage is deleted
Sheet {
    id: root

    readonly property AppImageClient client: Backend.appImages
    // the app that is waiting to be removed
    property appImageItem app

    function openFor(item: appImageItem): void {
        app = item;
        open();
    }

    firstButton: removeCancel

    contentItem: Column {
        id: removeBody
        spacing: 14

        CopyLine {
            width: removeBody.width
            text: qsTr("Remove %1?").arg(root.app.name)
            font.pixelSize: Look.fontHeading
            font.weight: Font.Bold
        }

        CopyProse {
            width: removeBody.width
            plain: !root.app.owned
                ? qsTr("Only the menu entry is deleted. It points to %1, which is not a file this app added, so that file is left alone.").arg(root.app.path)
                : qsTr("The file %1 and its menu entry are deleted. Settings the app saved in your home directory are kept.").arg(root.app.path)
            font.pixelSize: Look.fontBody
            muted: true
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
                    root.client.remove(root.app.id, root.app.path);
                }
            }
        }
    }
}
