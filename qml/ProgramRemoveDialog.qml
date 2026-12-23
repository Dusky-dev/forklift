import QtQuick
import CachyOS.PackageInstaller

// Asks before a program is deleted from a bin folder
Sheet {
    id: root

    property binaryItem program
    // root has to delete it, and other things may count on it
    readonly property bool system: program.system
    property strayFacts facts

    function openFor(item: binaryItem): void {
        program = item;
        if (system) facts = Backend.binaries.strayFacts(item.path);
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
            text: root.system ? (root.facts.target.length > 0 ? qsTr("The link %1 is deleted. What it leads to, %2, stays.").arg(root.program.path).arg(root.facts.target)
                    : qsTr("The file %1 is deleted. No package owns it, so it cannot be brought back by installing one again.").arg(root.program.path))
                : qsTr("The file %1 is deleted. Settings the program saved in your home directory are kept.").arg(root.program.location)
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }

        Notice {
            width: removeBody.width
            tone: Notice.Danger
            text: root.system && root.facts.usedBy.length > 0
                ? qsTr("This is still in use. These name it, and may stop working without it:") + "\n" + root.facts.usedBy.slice(0, 8).join("\n")
                    + (root.facts.usedBy.length > 8 ? "\n" + qsTr("and %1 more").arg(root.facts.usedBy.length - 8) : "") : ""
        }

        Notice {
            width: removeBody.width
            tone: Notice.Warning
            text: root.system && root.facts.rootRights ? qsTr("It runs as root, whoever starts it. Such a program usually came with an installer of its own. If it is the uninstaller of something, run that first.") : ""
        }

        Muted {
            visible: root.system && root.facts.usedBy.length === 0
            width: removeBody.width
            text: qsTr("No service, pacman hook, menu entry or link was found that uses it. Scripts of your own were not searched.")
            wrapMode: Text.WordWrap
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
                    root.system ? Backend.removeStray(root.program.path) : Backend.binaries.remove(root.program.path);
                }
            }
        }
    }
}
