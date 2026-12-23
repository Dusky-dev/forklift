pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Dialogs
import CachyOS.PackageInstaller

// Asks which project to clone and which folder it goes to, or for a clone that is there already
Sheet {
    id: root

    readonly property CloneClient client: Backend.clones
    readonly property string target: client.target(linkField.text, folderField.text)

    function openFor(link: string): void {
        linkField.text = link;
        folderField.text = client.lastFolder;
        open();
    }

    firstButton: linkField.text.length > 0 ? folderField : linkField

    FolderDialog {
        id: parentDialog
        title: qsTr("Choose where the folder of the project goes")
        currentFolder: StandardPaths.writableLocation(StandardPaths.HomeLocation)
        onAccepted: folderField.text = root.client.folderText(selectedFolder)
    }

    FolderDialog {
        id: presentDialog
        title: qsTr("Choose the folder of a project you cloned")
        currentFolder: StandardPaths.writableLocation(StandardPaths.HomeLocation)
        onAccepted: {
            root.close();
            root.client.add(selectedFolder);
        }
    }

    contentItem: Column {
        id: cloneBody
        spacing: 14

        Heading {
            width: cloneBody.width
            text: qsTr("Clone a project")
        }

        Muted {
            width: cloneBody.width
            text: qsTr("The source code is copied into a folder with git, and new commits are offered on the Git page as updates. Nothing is built or run. Your own changes in the folder are never overwritten.")
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WordWrap
        }

        TextInputField {
            id: linkField
            width: cloneBody.width
            placeholderText: "https://github.com/owner/project"
            Accessible.name: qsTr("Link of the project")
            onAccepted: folderField.forceActiveFocus()
        }

        Row {
            width: cloneBody.width
            spacing: 10

            TextInputField {
                id: folderField
                width: cloneBody.width - choose.width - 10
                placeholderText: qsTr("Folder")
                Accessible.name: qsTr("Where the folder of the project goes")
                onAccepted: if (cloneButton.enabled) cloneButton.clicked()
            }

            PillButton {
                id: choose
                tone: "soft"
                text: qsTr("Choose…")
                Accessible.name: qsTr("Choose where the folder of the project goes")
                onClicked: parentDialog.open()
            }
        }

        Muted {
            visible: text.length > 0
            width: cloneBody.width
            text: root.target.length > 0 ? qsTr("Goes to %1").arg(root.target)
                : linkField.text.trim().length === 0 ? ""
                : !root.client.usable(linkField.text) ? qsTr("This is not a link to a project that can be cloned.")
                : qsTr("Give the full path of a folder.")
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }

        Item {
            width: cloneBody.width
            height: cloneButton.height

            PillButton {
                tone: "soft"
                text: qsTr("Add a folder I have…")
                onClicked: presentDialog.open()
            }

            Row {
                anchors.right: parent.right
                spacing: 10

                PillButton {
                    tone: "soft"
                    text: qsTr("Cancel")
                    onClicked: root.close()
                }

                PillButton {
                    id: cloneButton
                    enabled: root.target.length > 0
                    text: qsTr("Clone")
                    onClicked: {
                        root.client.clone(linkField.text, folderField.text);
                        root.close();
                    }
                }
            }
        }
    }
}
