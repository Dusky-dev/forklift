pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Takes the name of a package on PyPI, shows what it is and puts it in the queue: an app to
// install, or something to put into the environment of an installed one
Sheet {
    id: root

    /// The key and the name of the app whose environment it is for; empty for an app of its own.
    property string environment
    property string app
    /// It is the environment of a project, and not of an app.
    property bool ofProject: false
    readonly property bool adding: environment.length > 0
    readonly property pythonPart inside: Backend.python.part(environment, project.name)

    readonly property PythonIndex index: Backend.python.index
    readonly property pythonProject project: index.project
    readonly property bool found: project.name.length > 0
    // the same app from pip would be in the way of its commands
    readonly property pythonPackage present: Backend.python.installed(project.name)

    readonly property string unchecked: qsTr("Anyone can publish on PyPI, and some names are made to look like others. Check that this is the project you mean.")

    readonly property PythonChecks checks: Backend.python.checks
    readonly property var reports: found ? reportsOf(project, checks.revision) : []
    readonly property string age: found ? Backend.youngAge(project.published) : ""

    // `revision` only makes the binding ask again after an answer.
    function reportsOf(project: pythonProject, revision: int): list<string> {
        return checks.reports(project.name, project.version);
    }

    firstButton: nameField
    onOpened: nameField.selectAll()
    onClosed: root.index.clear()

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: root.adding ? qsTr("Add a package to %1").arg(root.app) : qsTr("Install a Python app")
        }

        Muted {
            width: body.width
            text: root.ofProject ? qsTr("Give the exact name of a package on PyPI. It goes into the environment of %1, and nothing else on the computer sees it.").arg(root.app)
                : root.adding ? qsTr("Give the exact name of a package on PyPI, such as a plugin of %1. It goes into the environment of the app, and nothing else on the computer sees it.").arg(root.app)
                : qsTr("Give the exact name of an app on PyPI, such as “ruff”. PyPI has no search for programs. uv installs it for you alone, in an environment of its own.")
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WordWrap
        }

        Notice {
            width: body.width
            tone: Notice.Warning
            text: (root.adding && !root.ofProject) || Backend.python.uvAvailable ? "" : qsTr("This needs the package “uv”, which is not installed.")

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
            tone: Notice.Danger
            text: root.reports.length > 0 ? qsTr("Version %1 is in the public list of malicious packages (%2). Don't install it, unless you know that the report is wrong.").arg(root.project.version).arg(root.reports[0]) : ""

            PillButton {
                size: "small"
                text: qsTr("Report")
                Accessible.name: qsTr("Read the report about %1").arg(root.project.name)
                onClicked: Qt.openUrlExternally(root.checks.page(root.reports[0]))
            }
        }

        Notice {
            width: body.width
            tone: Notice.Warning
            text: root.age.length > 0 && root.reports.length === 0 ? qsTr("The newest version is %1. Malicious versions are usually found and removed within days, so waiting is a little safer.").arg(root.age) : ""
        }

        Notice {
            width: body.width
            tone: !root.adding && root.present.name.length > 0 ? Notice.Warning : Notice.Info
            text: !root.found ? ""
                : root.adding && root.inside.name.length > 0 ? qsTr("Version %1 is in there already.").arg(root.inside.version)
                : root.adding ? root.unchecked
                : root.present.origin === "uv" ? qsTr("uv has installed it already.")
                : root.present.name.length > 0 ? qsTr("It is already installed with %1. Two copies would want the same commands.").arg(root.present.origin === "pipx" ? "pipx" : "pip")
                    + (Backend.python.canMove(root.present.key) ? " " + qsTr("You can move that one to uv on its page.") : "")
                : root.unchecked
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
                enabled: root.found && (root.adding ? root.inside.name.length === 0 : root.present.name.length === 0 && Backend.python.uvAvailable)
                tone: root.reports.length > 0 ? "danger" : "primary"
                text: root.adding ? qsTr("Add") : qsTr("Install")
                onClicked: {
                    if (root.adding)
                        Backend.addToPythonApp(root.environment, root.project);
                    else
                        Backend.queuePythonApp(root.project);
                    root.close();
                }
            }
        }
    }
}
