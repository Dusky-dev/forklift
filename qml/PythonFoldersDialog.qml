pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Dialogs
import CachyOS.PackageInstaller

// The folders with the user's own code, which is looked through for the packages it imports
Sheet {
    id: root

    readonly property PythonClient client: Backend.python

    firstButton: closeButton

    FolderDialog {
        id: picker
        title: qsTr("Choose a folder with your own code")
        currentFolder: StandardPaths.writableLocation(StandardPaths.HomeLocation)
        onAccepted: root.client.addCodeFolder(selectedFolder)
    }

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: qsTr("Check your own code")
        }

        Muted {
            width: body.width
            text: qsTr("Choose where you keep your scripts, notebooks and projects. Forklift reads which packages they import and shows the files next to each package. It runs none of them, and nothing leaves your computer. Imports that a script puts together while it runs can't be seen.")
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WordWrap
        }

        Repeater {
            model: root.client.codeFolders

            Item {
                id: folder
                required property string modelData

                width: body.width
                height: removeButton.height

                PlainText {
                    anchors.left: folder.left
                    anchors.right: removeButton.left
                    anchors.rightMargin: 10
                    anchors.verticalCenter: folder.verticalCenter
                    text: root.client.shortPaths([folder.modelData])[0]
                    elide: Text.ElideMiddle
                }

                PillButton {
                    id: removeButton
                    anchors.right: folder.right
                    size: "small"
                    tone: "soft"
                    text: qsTr("Take off")
                    Accessible.name: qsTr("Take %1 off the list").arg(folder.modelData)
                    onClicked: root.client.removeCodeFolder(folder.modelData)
                }
            }
        }

        Muted {
            visible: root.client.codeFolders.length > 0
            width: body.width
            text: root.client.loading ? qsTr("Reading…") : qsTr("%n file(s) with Python code found.", "", root.client.codeCount)
        }

        Notice {
            width: body.width
            tone: Notice.Warning
            text: root.client.codeComplete ? "" : qsTr("There is too much in these folders to look through all of it. Choose smaller ones.")
        }

        Item {
            width: body.width
            height: closeButton.height

            PillButton {
                tone: root.client.codeFolders.length > 0 ? "soft" : "primary"
                text: qsTr("Add a folder…")
                onClicked: picker.open()
            }

            PillButton {
                id: closeButton
                anchors.right: parent.right
                tone: "soft"
                text: qsTr("Close")
                onClicked: root.close()
            }
        }
    }
}
