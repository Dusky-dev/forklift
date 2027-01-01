import QtQuick
import CachyOS.PackageInstaller

// One clone of a project in a list, with how it stands and what can be done to it
Card {
    id: row

    readonly property CloneClient client: Backend.clones

    required property cloneItem modelData
    readonly property bool hasUpdate: modelData.behind > 0 && modelData.ahead === 0
    // the user has to bring the two together
    readonly property bool apart: modelData.behind > 0 && modelData.ahead > 0
    readonly property bool wrong: modelData.missing || modelData.problem.length > 0 || apart

    readonly property string about: Backend.notes.descriptions[modelData.page] ?? ""

    signal tune
    signal remove

    height: about.length > 0 ? 90 : 72

    Column {
        id: texts
        anchors.left: row.left
        anchors.leftMargin: 16
        anchors.right: buttons.left
        anchors.rightMargin: 14
        anchors.verticalCenter: row.verticalCenter
        spacing: 2

        Row {
            width: texts.width
            spacing: 8

            PlainText {
                width: Math.min(implicitWidth, texts.width - badge.width - 8)
                text: row.modelData.name
                font.pixelSize: Look.fontLead
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            SourceBadge {
                id: badge
                anchors.verticalCenter: parent.verticalCenter
                source: "clone"
            }
        }

        Muted {
            visible: text.length > 0
            width: texts.width
            text: row.about
            elide: Text.ElideRight
        }

        Muted {
            id: status
            width: texts.width
            text: row.modelData.missing ? qsTr("There is no clone in %1 any more").arg(row.modelData.location)
                : row.modelData.problem.length > 0 ? qsTr("Could not be checked: %1").arg(row.modelData.problem)
                : row.apart ? qsTr("New commits: %1, but also %2 of your own. Bring them together with git.").arg(row.modelData.behind).arg(row.modelData.ahead)
                : [row.hasUpdate ? qsTr("New commits: %1").arg(row.modelData.behind) : "",
                    row.modelData.location,
                    !row.modelData.known ? "" : row.modelData.branch.length === 0 ? qsTr("no branch, so no updates")
                        : row.modelData.follows ? row.modelData.branch : qsTr("%1, which follows no branch of the project").arg(row.modelData.branch),
                    row.modelData.changed > 0 ? qsTr("changed files: %1").arg(row.modelData.changed) : "",
                    row.modelData.page].filter(part => part.length > 0).join(" · ")
            color: row.wrong ? Look.warning : row.hasUpdate ? Look.accent : Look.textMuted
            elide: Text.ElideRight
        }
    }

    Row {
        id: buttons
        anchors.right: row.right
        anchors.rightMargin: 12
        anchors.verticalCenter: row.verticalCenter
        spacing: 8

        PillButton {
            visible: row.hasUpdate || row.modelData.busy
            enabled: !row.modelData.busy
            size: "small"
            text: row.modelData.busy ? qsTr("Updating…") : qsTr("Update")
            Accessible.name: qsTr("Update %1").arg(row.modelData.name)
            onClicked: row.client.update(row.modelData.path)
        }

        PillButton {
            visible: !row.modelData.missing && row.modelData.follows
            size: "small"
            tone: "soft"
            text: qsTr("Options")
            Accessible.name: qsTr("Update options of %1").arg(row.modelData.name)
            onClicked: row.tune()
        }

        PillButton {
            visible: !row.modelData.missing
            size: "small"
            tone: "soft"
            text: qsTr("Open folder")
            Accessible.name: qsTr("Open the folder of %1").arg(row.modelData.name)
            onClicked: Qt.openUrlExternally(row.modelData.folder)
        }

        PillButton {
            enabled: !row.modelData.busy
            size: "small"
            tone: "danger"
            text: qsTr("Remove")
            Accessible.name: qsTr("Remove %1").arg(row.modelData.name)
            onClicked: row.remove()
        }
    }
}
