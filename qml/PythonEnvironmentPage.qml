pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

// The Python environment of a project: what is in there, and what can be done to it
ScrollPage {
    id: root

    inset: Look.pagePadding - 8

    required property string key

    signal back

    readonly property PythonEnvironments client: Backend.python.environments
    readonly property pythonEnvironment item: lookup(key, client.revision)
    readonly property bool known: item.key.length > 0 && !item.gone
    readonly property bool changeable: known && item.managed && item.working && (item.manager === "uv" || item.manager === "pip")
    readonly property var changes: Backend.pendingPython.filter(change => change.environment === key)
    readonly property var added: item.inside.filter(part => part.role === "added")
    readonly property var others: item.inside.filter(part => part.role === "needed" || part.role === "stray" || part.role === "app")
        // what can be updated must not hide behind "Show all"
        .sort((a, b) => (hasUpdate(b, client.revision) || misfit(b.id)) - (hasUpdate(a, client.revision) || misfit(a.id)))
    readonly property var newer: item.inside.filter(part => hasUpdate(part, client.revision))
    // what the project's requirements files ask for, and is not there like that
    readonly property var misfits: item.listed.filter(entry => !entry.fits)
    readonly property int shown: 8
    property bool all: false

    Component.onCompleted: client.open(key)

    // `revision` only makes the bindings ask again after a change.
    function lookup(key: string, revision: int): pythonEnvironment {
        return client.environment(key)
    }

    function newest(id: string, revision: int): string {
        return client.latest(key, id)
    }

    function hasUpdate(part: pythonPart, revision: int): bool {
        return client.latest(key, part.id).length > 0 && client.heldBackBy(key, part.id).length === 0 && (part.role !== "stray" || item.manager === "pip")
    }

    function misfit(id: string): bool {
        return misfits.some(entry => entry.id === id)
    }

    function standing(id: string, revision: int): pythonStanding {
        return client.standing(key, id)
    }

    function fits(id: string, revision: int): bool {
        return ["", "fits"].includes(client.standing(key, id).state)
    }

    /// What is known against the installed version or its update; empty for nothing.
    function reported(name: string, version: string, newest: string, revision: int): string {
        const checks = Backend.python.checks;
        return checks.reports(name, version).length > 0 ? qsTr("reported as malware")
            : newest.length > 0 && checks.reports(name, newest).length > 0 ? qsTr("%1 is reported as malware").arg(newest) : "";
    }

    function youngAge(name: string, newest: string, revision: int): string {
        return newest.length > 0 ? Backend.youngAge(Backend.python.checks.published(name, newest)) : "";
    }

    function takeable(id: string, revision: int): bool {
        return client.canTake(key, id)
    }

    function pendingFor(id: string): string {
        return changes.find(change => change.key === key + ":" + id)?.action ?? ""
    }

    component Part: PythonPartRow {
        id: row

        required property pythonPart modelData
        readonly property string change: root.pendingFor(modelData.id)
        readonly property string newest: root.newest(modelData.id, root.client.revision)
        readonly property string held: newest.length > 0 ? root.client.heldBackBy(root.key, modelData.id) : ""
        readonly property pythonStanding standing: root.standing(modelData.id, root.client.revision)
        readonly property string reported: root.reported(modelData.name, modelData.version, newest, Backend.python.checks.revision)
        readonly property string age: root.youngAge(modelData.name, newest, Backend.python.checks.revision)
        property string about

        width: root.width - 2 * Look.pagePadding
        name: modelData.name
        version: modelData.version
        marked: change.length > 0
        verdict: reported.length > 0 ? reported : change === "take" || held.length > 0 ? "" : standing.text
        verdictState: reported.length > 0 ? "above" : standing.state
        note: change === "take" ? qsTr("will be taken out")
            : change === "update" ? qsTr("will be updated to %1").arg(newest)
            : held.length > 0 ? qsTr("%1 is out, but held back by %2").arg(newest).arg(held)
            : newest.length > 0 && age.length > 0 ? qsTr("%1 is out (%2)").arg(newest).arg(age)
            : newest.length > 0 ? qsTr("%1 is out").arg(newest) : ""
        extra: change.length > 0 ? "" : about
        action: change.length > 0 ? qsTr("Undo") : root.changeable && root.takeable(modelData.id, root.client.revision) ? qsTr("Take out") : ""
        update: root.changeable && change.length === 0 && root.newer.some(part => part.id === modelData.id) ? qsTr("Update") : ""
        onTriggered: {
            if (change.length > 0)
                Backend.setPythonPending([root.key + ":" + modelData.id], "");
            else
                Backend.takeFromPythonApp(root.key, modelData.id);
        }
        onUpdateTriggered: Backend.updateInPythonProject(root.key, modelData.id)
    }

    PillButton {
        tone: "soft"
        size: "small"
        text: qsTr("‹  Back")
        onClicked: root.back()
    }

    Muted {
        visible: !root.known
        text: qsTr("There is no environment in this folder any more.")
        font.pixelSize: Look.fontTitle
    }

    Column {
        visible: root.known
        width: parent.width
        spacing: 6

        PlainText {
            width: parent.width
            text: root.item.name
            font.pixelSize: Look.fontHero
            font.weight: Font.Bold
            elide: Text.ElideRight
        }

        Muted {
            width: parent.width
            text: Backend.python.shortPaths([root.item.key])[0]
            font.pixelSize: Look.fontLead
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }
    }

    Row {
        visible: root.known
        spacing: 10

        PillButton {
            tone: root.item.managed ? "soft" : "primary"
            visible: root.item.managed || root.item.working
            text: root.item.managed ? qsTr("Stop managing") : qsTr("Manage")
            onClicked: {
                Backend.setPythonPending(root.changes.map(change => change.key), "");
                root.client.manage(root.key, !root.item.managed);
            }
        }

        PillButton {
            tone: "soft"
            visible: root.item.project.length > 0
            text: qsTr("Open folder")
            onClicked: Qt.openUrlExternally("file://" + root.item.project.split("/").map(encodeURIComponent).join("/"))
        }

        PillButton {
            visible: root.item.foreign.length === 0
            tone: "danger"
            text: qsTr("Delete…")
            Accessible.name: qsTr("Move the environment to the trash")
            onClicked: trashDialog.openFor(root.item)
        }
    }

    Notice {
        visible: root.known && text.length > 0
        width: parent.width
        tone: root.item.working ? Notice.Info : Notice.Warning
        text: !root.item.working ? qsTr("It does not work, because it was made for Python %1, which is gone. Make it again, or delete it.").arg(root.item.python)
            : root.item.manager !== "uv" && root.item.manager !== "pip" ? qsTr("%1 looks after this environment, so change it with that. Forklift only shows what is in it.").arg(root.item.manager)
            : !root.item.managed ? qsTr("Press Manage to add, update and take out packages here.")
            : root.item.manager === "uv" ? qsTr("This is a project of uv. What you add or take out here is changed in its pyproject.toml and uv.lock too.")
            : root.item.lists.length > 0 ? qsTr("Changes only go into the environment. If the project needs them, note them in %1 yourself.").arg(root.item.lists.join(", "))
            : ""
    }

    Notice {
        visible: root.item.foreign.length > 0
        width: parent.width
        text: qsTr("It can't be deleted from here, because there is more in its folder: %1").arg(root.item.foreign.slice(0, 6).join(", ") + (root.item.foreign.length > 6 ? "…" : ""))
    }

    Notice {
        visible: root.item.unmet.length > 0 && root.item.working
        width: parent.width
        tone: Notice.Warning
        text: qsTr("Something in there may not work, because these are missing or have another version than is asked for: %1").arg([...new Set(root.item.unmet.map(link => link.name))].join(", "))
    }

    Notice {
        readonly property int most: 6
        readonly property var lines: root.misfits.map(entry => entry.version.length === 0
            ? qsTr("%1 is missing (%2)").arg(entry.name + (entry.wanted.length > 0 ? " " + entry.wanted : "")).arg(entry.file)
            : qsTr("%1 is %2, but %3 asks for %4").arg(entry.name).arg(entry.version).arg(entry.file).arg(entry.wanted))

        visible: root.item.listed.length > 0 && root.item.working
        width: parent.width
        tone: lines.length > 0 ? Notice.Warning : Notice.Info
        text: lines.length === 0 ? qsTr("Everything in there fits what is asked for in %1.").arg([...new Set(root.item.listed.map(entry => entry.file))].join(", "))
            : qsTr("Not everything in there is what the project asks for:") + "\n" + lines.slice(0, most).join("\n") + (lines.length > most ? "\n" + qsTr("and %1 more").arg(lines.length - most) : "")
    }

    FactsCard {
        visible: root.known
        width: parent.width

        InfoItem {
            label: qsTr("Python")
            value: root.item.python
        }
        InfoItem {
            label: qsTr("Size")
            value: Look.formatSize(root.item.size)
        }
        InfoItem {
            label: qsTr("Packages")
            value: root.item.count
        }
        InfoItem {
            label: qsTr("Last used")
            value: root.item.used > 0 ? Look.formatDay(root.item.used) : ""
        }
        InfoItem {
            label: qsTr("Managed with")
            value: root.item.manager
        }
        InfoItem {
            label: qsTr("Project")
            value: root.item.project
        }
    }

    Column {
        visible: root.known
        width: parent.width
        spacing: 10

        SectionTitle {
            text: qsTr("Packages")
        }

        Row {
            visible: root.item.working
            spacing: 10

            PillButton {
                visible: root.changeable
                size: "small"
                text: qsTr("Add a package…")
                onClicked: addDialog.open()
            }

            PillButton {
                size: "small"
                tone: "soft"
                enabled: root.client.checking.length === 0
                text: root.client.checking === root.key ? qsTr("Looking…") : qsTr("Look for updates")
                onClicked: root.client.checkUpdates(root.key)
            }

            PillButton {
                // what goes against the requirements files is only updated when asked for by itself
                readonly property var open: root.newer.filter(part => root.pendingFor(part.id).length === 0 && root.reported(part.name, part.version, root.newest(part.id, root.client.revision), Backend.python.checks.revision).length === 0)
                readonly property var waiting: open.filter(part => root.fits(part.id, root.client.revision))
                visible: root.changeable && waiting.length > 1
                size: "small"
                tone: "soft"
                text: waiting.length < open.length ? qsTr("Update all that fit: %1").arg(waiting.length) : qsTr("Update all: %1").arg(waiting.length)
                onClicked: waiting.forEach(part => Backend.updateInPythonProject(root.key, part.id))
            }
        }

        Muted {
            visible: root.client.revision >= 0 && root.client.checked(root.key) && !root.item.inside.some(part => root.newest(part.id, root.client.revision).length > 0)
            text: qsTr("Everything in there is up to date.")
        }

        Muted {
            visible: root.item.inside.length === 0
            text: root.client.loading ? qsTr("Reading…") : qsTr("It is empty.")
        }

        Repeater {
            model: root.added

            Part {
                about: modelData.neededBy.length > 0 && root.item.manager !== "uv" ? qsTr("for %1 too").arg(modelData.neededBy.join(", ")) : modelData.summary
            }
        }

        Repeater {
            model: root.changes.filter(change => change.action === "add")

            PythonPartRow {
                required property pendingPython modelData

                width: root.width - 2 * Look.pagePadding
                name: modelData.name
                note: qsTr("will be added")
                marked: true
                action: qsTr("Undo")
                onTriggered: Backend.setPythonPending([modelData.key], "")
            }
        }

        Muted {
            visible: root.others.length > 0 && root.added.length > 0
            topPadding: 6
            text: qsTr("Came along with these: %1").arg(root.others.length)
        }

        Repeater {
            model: root.all ? root.others : root.others.slice(0, root.shown)

            Part {
                about: modelData.role === "stray" ? qsTr("nothing in there needs it") : modelData.role === "app" ? (modelData.name === root.item.name ? qsTr("the project itself") : modelData.summary)
                    : qsTr("for %1").arg(modelData.neededBy.join(", "))
            }
        }

        PillButton {
            visible: root.others.length > root.shown
            size: "small"
            tone: "soft"
            text: root.all ? qsTr("Show fewer") : qsTr("Show all %1").arg(root.others.length)
            onClicked: root.all = !root.all
        }
    }

    PythonInstallDialog {
        id: addDialog
        environment: root.key
        app: root.item.name
        ofProject: true
    }

    PythonTrashDialog {
        id: trashDialog
        onMoved: root.back()
    }
}
