import QtQuick
import CachyOS.PackageInstaller

// One program of a bin folder in a list, with what can be done to it
Card {
    id: row

    readonly property BinaryClient client: Backend.binaries

    required property binaryItem modelData
    // something is being downloaded, one at a time
    property bool busy: false
    readonly property bool tracked: modelData.page.length > 0
    readonly property bool hasUpdate: modelData.update.length > 0
    // it is linked, but may be of any release
    readonly property bool unknown: tracked && modelData.release.length === 0
    // in a folder of the system: an update is a package that takes its place, and root deletes it
    readonly property bool system: modelData.system

    readonly property string about: tracked ? Backend.notes.descriptions[modelData.page] ?? "" : ""

    signal whatsNew
    signal link
    signal tune
    signal remove

    height: about.length > 0 ? 90 : tracked ? 72 : 60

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
                width: Math.min(implicitWidth, texts.width - (badge.visible ? badge.width + 8 : 0))
                text: row.modelData.name
                font.pixelSize: row.tracked ? Look.fontLead : Look.fontBody
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            SourceBadge {
                id: badge
                visible: row.tracked
                anchors.verticalCenter: parent.verticalCenter
                source: "program"
            }
        }

        Muted {
            visible: text.length > 0
            width: texts.width
            text: row.about
            elide: Text.ElideRight
        }

        Muted {
            width: texts.width
            text: row.unknown && row.hasUpdate ? qsTr("Version unknown, newest is %1 from %2").arg(row.modelData.update).arg(row.modelData.page)
                : row.hasUpdate ? qsTr("Release %1 is available from %2").arg(row.modelData.update).arg(row.modelData.page)
                : [row.modelData.release, row.modelData.target.length > 0 ? qsTr("%1, a link to %2").arg(row.modelData.location).arg(row.modelData.target) : row.modelData.location,
                    row.modelData.size, row.modelData.page].filter(part => part.length > 0).join(" · ")
            color: row.hasUpdate && !row.unknown ? Look.accent : Look.textMuted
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
            visible: row.hasUpdate
            size: "small"
            tone: "soft"
            text: qsTr("What’s new")
            Accessible.name: qsTr("What’s new in %1").arg(row.modelData.name)
            onClicked: row.whatsNew()
        }

        PillButton {
            visible: row.hasUpdate
            enabled: !row.busy
            size: "small"
            text: row.system ? qsTr("Replace by package") : row.unknown ? qsTr("Install newest") : qsTr("Update")
            Accessible.name: qsTr("Update %1").arg(row.modelData.name)
            onClicked: row.client.update(row.modelData.path)
        }

        PillButton {
            visible: row.unknown && row.hasUpdate
            size: "small"
            tone: "soft"
            text: qsTr("I have it")
            Accessible.name: qsTr("%1 is release %2 already").arg(row.modelData.name).arg(row.modelData.update)
            onClicked: row.client.markCurrent(row.modelData.path)
        }

        PillButton {
            // what a link leads to was put there by something else, and is no file of a release
            visible: !row.tracked && row.modelData.target.length === 0
            size: "small"
            tone: "soft"
            text: qsTr("Add link…")
            Accessible.name: qsTr("Link %1 to a project").arg(row.modelData.name)
            onClicked: row.link()
        }

        PillButton {
            visible: row.tracked && !row.unknown
            size: "small"
            tone: "soft"
            text: qsTr("Options")
            Accessible.name: qsTr("Update options of %1").arg(row.modelData.name)
            onClicked: row.tune()
        }

        PillButton {
            visible: row.tracked
            enabled: !row.busy
            size: "small"
            tone: "soft"
            text: qsTr("Unlink")
            Accessible.name: qsTr("Stop tracking %1").arg(row.modelData.name)
            onClicked: row.client.unlink(row.modelData.path)
        }

        PillButton {
            visible: row.tracked || row.system
            enabled: !row.busy
            size: "small"
            tone: "danger"
            text: qsTr("Remove")
            Accessible.name: qsTr("Remove %1").arg(row.modelData.name)
            onClicked: row.remove()
        }
    }
}
