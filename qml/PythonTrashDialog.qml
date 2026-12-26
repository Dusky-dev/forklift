import QtQuick
import CachyOS.PackageInstaller

// Asks before the environment of a project goes to the trash
Sheet {
    id: root

    property pythonEnvironment environment

    signal moved

    function openFor(item: pythonEnvironment): void {
        environment = item;
        open();
    }

    firstButton: cancel

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: qsTr("Move the environment of %1 to the trash?").arg(root.environment.name)
            wrapMode: Text.WordWrap
        }

        Muted {
            width: body.width
            text: qsTr("Only this folder goes, with the packages in it: %1").arg(root.environment.key)
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }

        Muted {
            width: body.width
            text: (root.environment.manager === "uv" ? qsTr("Your code stays. The project doesn't run without an environment; “uv sync” makes it again.")
                : root.environment.lists.length > 0 ? qsTr("Your code stays. The project doesn't run without an environment. To make it again you need what is listed in %1.").arg(root.environment.lists.join(", "))
                : qsTr("Your code stays. No file that lists the packages was found, so take a note of them if you want to make it again."))
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WordWrap
        }

        Muted {
            width: body.width
            text: qsTr("%1 are free once you empty the trash.").arg(Look.formatSize(root.environment.size - root.environment.shared))
                + (root.environment.shared > 0 ? " " + qsTr("Another %1 are shared, probably with uv's cache, and stay in use there.").arg(Look.formatSize(root.environment.shared)) : "")
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WordWrap
        }

        Row {
            anchors.right: body.right
            spacing: 10

            PillButton {
                id: cancel
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            PillButton {
                tone: "danger"
                text: qsTr("Move to trash")
                onClicked: {
                    root.close();
                    Backend.python.environments.moveToTrash(root.environment.key);
                    root.moved();
                }
            }
        }
    }
}
