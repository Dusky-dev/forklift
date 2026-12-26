pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

ScrollPage {
    id: root

    inset: Look.pagePadding - 8

    required property string key

    signal back
    signal openPackage(string key)

    readonly property pythonPackage pkg: lookup(key, Backend.python.revision)
    readonly property bool known: pkg.name.length > 0
    readonly property pythonRemoval removal: consider(key, Backend.python.revision)
    readonly property bool canRemove: known && Backend.python.canRemove(pkg.key)
    readonly property string action: Backend.pendingPython.find(item => item.key === key)?.action ?? ""
    readonly property bool pending: isPending([key], Backend.pendingPython)
    readonly property bool leftoversPending: isPending(removal.leftovers, Backend.pendingPython)
    readonly property var unmet: pkg.needs.filter(link => !link.fits && !link.optional)
    readonly property bool canExtend: extendable(key, Backend.python.revision)
    readonly property string app: pkg.name
    readonly property bool ownEnvironment: pkg.origin === "pipx" || pkg.origin === "uv"

    // `revision` only makes the binding look the package up again after a change.
    function lookup(key: string, revision: int): pythonPackage {
        return Backend.python.package(key)
    }

    function consider(key: string, revision: int): pythonRemoval {
        return Backend.python.removal([key])
    }

    function extendable(key: string, revision: int): bool {
        return Backend.python.canExtend(key)
    }

    function isPending(keys: list<string>, pending: var): bool {
        return keys.length > 0 && keys.every(key => pending.some(item => item.key === key && item.action === "remove"))
    }

    component Links: Column {
        id: links

        property alias title: heading.text
        property alias note: hint.text
        property var model: []
        property bool showWanted: false

        visible: model.length > 0
        width: root.width - 2 * Look.pagePadding
        spacing: 10

        SectionTitle {
            id: heading
        }

        Muted {
            id: hint
            visible: text.length > 0
            width: Math.min(links.width, Look.textMaxWidth)
            wrapMode: Text.WordWrap
        }

        Flow {
            width: links.width
            spacing: 8

            Repeater {
                model: links.model

                Chip {
                    required property pythonLink modelData

                    small: true
                    // pacman's have their place on the Installed page
                    enabled: modelData.key.length > 0
                    text: [modelData.name + (links.showWanted && modelData.wanted.length > 0 ? " " + modelData.wanted : ""),
                        modelData.packaged ? qsTr("from pacman") : "",
                        modelData.optional ? qsTr("optional") : "",
                        !links.showWanted || modelData.fits ? "" : modelData.version.length > 0 ? qsTr("%1 is installed").arg(modelData.version) : qsTr("missing")
                    ].filter(part => part.length > 0).join(" · ")
                    onClicked: root.openPackage(modelData.key)
                }
            }
        }
    }

    Row {
        spacing: 14

        PillButton {
            tone: "soft"
            size: "small"
            text: qsTr("‹  Back")
            onClicked: root.back()
        }
    }

    Muted {
        visible: !root.known
        text: qsTr("This package is not installed any more.")
        font.pixelSize: Look.fontTitle
    }

    Column {
        visible: root.known
        width: parent.width
        spacing: 6

        PlainText {
            width: parent.width
            text: root.pkg.name
            font.pixelSize: Look.fontHero
            font.weight: Font.Bold
            elide: Text.ElideRight
        }

        Muted {
            visible: text.length > 0
            width: parent.width
            text: root.pkg.summary
            font.pixelSize: Look.fontLead
            wrapMode: Text.WordWrap
        }

        SourceBadge {
            source: root.pkg.origin
        }
    }

    Row {
        visible: root.canRemove
        spacing: 10

        PillButton {
            id: replaceButton
            readonly property string offer: Backend.python.canRepair(root.pkg.key) ? "repair" : Backend.python.canMove(root.pkg.key) ? "move" : ""
            visible: root.known && offer.length > 0
            implicitWidth: 200
            tone: root.action !== offer && offer === "repair" ? "primary" : "soft"
            text: offer === "repair" ? (root.action === offer ? qsTr("Will be installed again") : qsTr("Install again"))
                : root.action === offer ? qsTr("Will move to uv") : qsTr("Move to uv")
            onClicked: Backend.setPythonPending([root.key], root.action === offer ? "" : offer)
        }

        PillButton {
            implicitWidth: 180
            tone: "danger"
            text: root.pending ? qsTr("Will be removed") : qsTr("Remove")
            // what nothing else needs stays only when it is asked to
            onClicked: Backend.setPythonPending(root.pending ? [root.key, ...root.removal.leftovers] : [root.key], root.pending ? "" : "remove")
        }
    }

    Muted {
        visible: root.known && replaceButton.offer === "move"
        width: Math.min(parent.width, Look.textMaxWidth)
        text: qsTr("In uv it gets an environment of its own, so it no longer shares packages with others. Do that for apps, and not for what your own scripts import.")
        wrapMode: Text.WordWrap
    }

    Notice {
        visible: text.length > 0
        width: parent.width
        text: root.known ? Backend.python.obstacle(root.pkg.key) : ""
    }

    Notice {
        visible: root.known
        width: parent.width
        tone: root.pkg.status === "stranded" || root.pkg.status === "leftover" ? Notice.Warning : Notice.Info
        text: {
            switch (root.pkg.status) {
            case "wanted": return root.ownEnvironment ? qsTr("You installed it. It has an environment of its own, so nothing else depends on it.")
                : root.pkg.neededBy.length > 0 ? qsTr("You installed it, and other packages use it.") : qsTr("You installed it, and it has commands.");
            case "needed": return qsTr("It came along with another package that still needs it.");
            case "used": return qsTr("Your own code imports it.");
            case "optional": return qsTr("It came along with something, and is an optional part of %1. pip does not note whether you asked for that part.").arg(root.pkg.neededBy[0]?.name ?? "");
            case "unclear": return qsTr("Only you know if it is still needed. It was asked for by name, but has no commands and no installed package uses it. Scripts of your own might.");
            case "leftover": return qsTr("Leftover: it came along with something, and no installed package needs it now. Scripts of your own still might.");
            case "stranded": return qsTr("It does not work, because it was installed for Python %1, which is gone.").arg(root.pkg.python);
            }
            return "";
        }
    }

    Notice {
        visible: root.unmet.length > 0 && root.pkg.status !== "stranded"
        width: parent.width
        tone: Notice.Warning
        text: qsTr("It may not work, because these are missing or have another version than it asks for: %1").arg(root.unmet.map(link => link.name).join(", "))
    }

    Notice {
        visible: root.pkg.hidden.length > 0
        width: parent.width
        tone: Notice.Warning
        text: qsTr("Programs you start use this copy instead of version %1 from pacman. Programs of the system can break on that.").arg(root.pkg.hidden)
    }

    Notice {
        visible: root.pkg.origin === "sudo"
        width: parent.width
        tone: Notice.Warning
        text: qsTr("It was installed with sudo into a folder that belongs to pacman, and can get in the way of system updates. To remove it: %1").arg("sudo pip uninstall --break-system-packages " + root.pkg.name)
    }

    FactsCard {
        visible: root.known
        width: parent.width

        InfoItem {
            label: qsTr("Version")
            value: root.pkg.version
        }
        InfoItem {
            label: qsTr("Installed by")
            value: root.pkg.installer
        }
        InfoItem {
            label: root.pkg.editable ? qsTr("Runs from") : qsTr("Installed from")
            value: root.pkg.address
        }
        InfoItem {
            label: qsTr("Commit")
            value: root.pkg.commit.slice(0, 12)
        }
        InfoItem {
            label: root.ownEnvironment ? qsTr("Size with everything it needs") : qsTr("Size")
            value: Look.formatSize(root.pkg.size)
        }
        InfoItem {
            label: qsTr("Python")
            value: root.pkg.python
        }
        InfoItem {
            label: qsTr("Folder")
            value: root.pkg.location
        }
        InfoItem {
            label: qsTr("Website")
            value: root.pkg.homepage
            link: true
        }
    }

    Column {
        visible: root.pkg.commands.length > 0
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Commands")
        }

        Flow {
            width: parent.width
            spacing: 8

            Repeater {
                model: root.pkg.commands

                Pill {
                    required property string modelData

                    text: modelData
                }
            }
        }
    }

    Column {
        id: environment

        readonly property var changes: Backend.pendingPython.filter(item => item.environment === root.key)
        readonly property var added: root.pkg.inside.filter(part => part.role === "added")
        readonly property var others: root.pkg.inside.filter(part => part.role === "needed" || part.role === "stray")
        readonly property int shown: 8
        property bool all: false

        visible: root.ownEnvironment && root.pkg.inside.length > 0
        width: parent.width
        spacing: 10

        component Part: Item {
            id: part

            property string name
            property string version
            property string note
            property string action
            property bool marked: false
            signal triggered

            width: environment.width
            height: action.length > 0 ? 40 : 28

            PlainText {
                id: partName
                anchors.verticalCenter: part.verticalCenter
                width: Math.min(implicitWidth, part.width * 0.4)
                text: part.name
                font.weight: part.action.length > 0 ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
            }
            Muted {
                anchors.left: partName.right
                anchors.leftMargin: 8
                anchors.right: partButton.visible ? partButton.left : part.right
                anchors.rightMargin: 10
                anchors.verticalCenter: part.verticalCenter
                text: [part.version, part.note].filter(text => text.length > 0).join(" · ")
                color: part.marked ? Look.accent : Look.textMuted
                elide: Text.ElideRight
            }
            PillButton {
                id: partButton
                visible: part.action.length > 0
                anchors.right: part.right
                anchors.verticalCenter: part.verticalCenter
                size: "small"
                tone: "soft"
                text: part.action
                Accessible.name: part.action + ": " + part.name
                onClicked: part.triggered()
            }
        }

        SectionTitle {
            text: qsTr("In its environment")
        }

        Muted {
            width: Math.min(parent.width, Look.textMaxWidth)
            text: environment.added.length > 0 ? qsTr("Added by you:")
                : qsTr("You can add more packages, such as plugins. They go only to %1, and stay when it is updated.").arg(root.app)
            wrapMode: Text.WordWrap
        }

        Repeater {
            model: environment.added

            Part {
                required property pythonPart modelData
                readonly property bool leaving: environment.changes.some(item => item.action === "take" && item.key === root.key + ":" + modelData.id)

                name: modelData.name
                version: modelData.version
                note: leaving ? (modelData.neededBy.length > 0 ? qsTr("no longer added by you, but %1 needs it").arg(modelData.neededBy[0]) : qsTr("will be taken out"))
                    : modelData.summary
                marked: leaving
                action: !root.canExtend || root.action.length > 0 ? "" : leaving ? qsTr("Keep") : qsTr("Take out")
                onTriggered: {
                    if (leaving)
                        Backend.setPythonPending([root.key + ":" + modelData.id], "");
                    else
                        Backend.takeFromPythonApp(root.key, modelData.id);
                }
            }
        }

        Repeater {
            model: environment.changes.filter(item => item.action === "add")

            Part {
                required property pendingPython modelData

                name: modelData.name
                note: qsTr("will be added")
                marked: true
                action: qsTr("Undo")
                onTriggered: Backend.setPythonPending([modelData.key], "")
            }
        }

        PillButton {
            visible: root.canExtend && root.action.length === 0
            size: "small"
            text: qsTr("Add a package…")
            onClicked: addDialog.open()
        }

        Notice {
            width: parent.width
            text: root.known ? Backend.python.fixedReason(root.pkg.key) : ""
        }

        Muted {
            visible: environment.others.length > 0
            topPadding: 6
            width: Math.min(parent.width, Look.textMaxWidth)
            text: qsTr("Came along with these (%1), and can't be taken out on their own:").arg(environment.others.length)
            wrapMode: Text.WordWrap
        }

        Repeater {
            model: environment.all ? environment.others : environment.others.slice(0, environment.shown)

            Part {
                required property pythonPart modelData

                name: modelData.name
                version: modelData.version
                note: modelData.role === "stray" ? qsTr("nothing in there needs it") : qsTr("for %1").arg(modelData.neededBy.join(", "))
            }
        }

        PillButton {
            visible: environment.others.length > environment.shown
            size: "small"
            tone: "soft"
            text: environment.all ? qsTr("Show fewer") : qsTr("Show all %1").arg(environment.others.length)
            onClicked: environment.all = !environment.all
        }
    }

    PythonInstallDialog {
        id: addDialog
        environment: root.key
        app: root.app
    }

    Column {
        visible: root.canRemove
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("If you remove it")
        }

        component Effect: PlainText {
            visible: text.length > 0
            width: Math.min(parent.width, Look.textMaxWidth)
            wrapMode: Text.WordWrap
        }

        Effect {
            readonly property list<string> names: root.removal.breaks.map(link => link.packaged ? qsTr("%1 (from pacman)").arg(link.name) : link.name).concat(root.removal.alsoBreaks)
            color: names.length > 0 ? Look.danger : Look.text
            text: root.pkg.status === "stranded" ? qsTr("Nothing changes, because it does not work anyway.")
                : names.length > 0 ? qsTr("These stop working, or lose a part: %1").arg(names.join(", "))
                : qsTr("No installed package stops working.")
        }
        Effect {
            text: root.removal.commands.length > 0 ? qsTr("These commands disappear: %1").arg(root.removal.commands.join(", ")) : ""
        }
        Effect {
            color: Look.danger
            text: root.removal.usedBy.length > 0 ? qsTr("%n file(s) of your own can't import it any more.", "", root.removal.usedBy.length) : ""
        }
        Effect {
            text: root.pkg.fallback.length > 0 ? qsTr("Version %1 in the system's folder is used from then on.").arg(root.pkg.fallback) : ""
        }
        Effect {
            text: root.removal.leftoverNames.length > 0 ? qsTr("%n package(s) came along with it and nothing needs them afterwards (%1): %2", "", root.removal.leftoverNames.length)
                .arg(Look.formatSize(root.removal.leftoverSize)).arg(root.removal.leftoverNames.join(", ")) : ""
        }

        PillButton {
            visible: root.removal.leftovers.length > 0
            size: "small"
            tone: "soft"
            text: !root.leftoversPending ? qsTr("Remove those too") : qsTr("Keep those")
            onClicked: {
                const all = !root.leftoversPending;
                // a package that moves to uv leaves the same behind
                Backend.setPythonPending(all && root.action.length === 0 ? [root.key, ...root.removal.leftovers] : root.removal.leftovers, all ? "remove" : "");
            }
        }
    }

    component Files: Column {
        id: files

        property alias title: filesHeading.text
        property alias note: filesNote.text
        property list<string> paths
        readonly property int shown: 12

        visible: paths.length > 0
        width: root.width - 2 * Look.pagePadding
        spacing: 10

        SectionTitle {
            id: filesHeading
        }

        Muted {
            id: filesNote
            visible: text.length > 0
            width: Math.min(files.width, Look.textMaxWidth)
            wrapMode: Text.WordWrap
        }

        PlainText {
            width: files.width
            text: Backend.python.shortPaths(files.paths.slice(0, files.shown)).join("\n")
                + (files.paths.length > files.shown ? "\n" + qsTr("and %n more", "", files.paths.length - files.shown) : "")
            lineHeight: 1.25
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }
    }

    Files {
        title: qsTr("Used by your code")
        paths: root.pkg.usedBy
    }

    Files {
        title: qsTr("Also imported by")
        note: qsTr("These belong to projects with an environment of their own, so they probably use another copy.")
        paths: root.pkg.usedApart
    }

    Links {
        title: qsTr("Needed by")
        model: root.pkg.neededBy
    }

    Column {
        visible: root.pkg.alsoAffected.length > 0
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Needed by way of those")
        }

        Muted {
            width: Math.min(parent.width, Look.textMaxWidth)
            text: root.pkg.alsoAffected.join(", ")
            wrapMode: Text.WordWrap
        }
    }

    Links {
        title: qsTr("Needs")
        showWanted: true
        model: root.pkg.needs
    }
}
