pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Takes the name of an app on PyPI, shows what it is and puts it in the queue
Sheet {
    id: root

    readonly property PythonIndex index: Backend.python.index
    readonly property pythonProject project: index.project
    readonly property bool found: project.name.length > 0
    // the same app from pip would be in the way of its commands
    readonly property pythonPackage present: Backend.python.installed(project.name)

    firstButton: nameField
    onOpened: nameField.selectAll()
    onClosed: root.index.clear()

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: qsTr("Install a Python app")
        }

        Muted {
            width: body.width
            text: qsTr("Give the exact name of an app on PyPI, such as “ruff”. PyPI has no search for programs. uv installs it for you alone, in an environment of its own.")
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WordWrap
        }

        Notice {
            width: body.width
            tone: Notice.Warning
            text: Backend.python.uvAvailable ? "" : qsTr("This needs the package “uv”, which is not installed.")

            PillButton {
                size: "small"
                text: qsTr("Install uv")
                onClicked: {
                    root.close();
                    Backend.install("uv");
                }
            }
        }

        Row {
            width: body.width
            spacing: 10

            TextInputField {
                id: nameField
                width: body.width - lookUp.width - 10
                placeholderText: qsTr("Name on PyPI")
                Accessible.name: placeholderText
                onAccepted: if (lookUp.enabled) lookUp.clicked()
            }

            PillButton {
                id: lookUp
                enabled: nameField.text.trim().length > 0 && !root.index.busy
                tone: "soft"
                text: root.index.busy ? qsTr("Looking…") : qsTr("Look up")
                onClicked: root.index.lookUp(nameField.text)
            }
        }

        PlainText {
            visible: text.length > 0
            width: body.width
            text: root.index.error
            color: Look.danger
            wrapMode: Text.WordWrap
        }

        Column {
            visible: root.found
            width: body.width
            spacing: 6

            PlainText {
                width: body.width
                text: root.project.request + "  " + root.project.version
                font.pixelSize: Look.fontLead
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            PlainText {
                visible: text.length > 0
                width: body.width
                text: root.project.summary
                wrapMode: Text.WordWrap
            }

            Muted {
                visible: text.length > 0
                width: body.width
                text: [root.project.author, root.project.released.length > 0 ? qsTr("newest version from %1").arg(root.project.released) : ""].filter(part => part.length > 0).join(" · ")
                elide: Text.ElideRight
            }

            WebLink {
                visible: root.project.homepage.length > 0
                width: Math.min(implicitWidth, body.width)
                url: root.project.homepage
            }
        }

        Notice {
            width: body.width
            tone: root.present.name.length > 0 ? Notice.Warning : Notice.Info
            text: !root.found ? ""
                : root.present.origin === "uv" ? qsTr("uv has installed it already.")
                : root.present.name.length > 0 ? qsTr("It is already installed with %1. Two copies would want the same commands.").arg(root.present.origin === "pipx" ? "pipx" : "pip")
                    + (Backend.python.canMove(root.present.key) ? " " + qsTr("You can move that one to uv on its page.") : "")
                : qsTr("Anyone can publish on PyPI, and some names are made to look like others. Check that this is the project you mean.")
        }

        Row {
            anchors.right: body.right
            spacing: 10

            PillButton {
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            PillButton {
                enabled: root.found && root.present.name.length === 0 && Backend.python.uvAvailable
                text: qsTr("Install")
                onClicked: {
                    Backend.queuePythonApp(root.project);
                    root.close();
                }
            }
        }
    }
}
