import QtQuick
import CachyOS.PackageInstaller

// One AppImage in a list, with what can be done to it
Card {
    id: row

    readonly property AppImageClient client: Backend.appImages

    required property appImageItem modelData
    // where newer releases come from
    readonly property string origin: modelData.source
    readonly property bool hasUpdate: modelData.update.length > 0

    readonly property string about: modelData.summary.length > 0 ? modelData.summary : origin.length > 0 ? Backend.notes.descriptions[origin] ?? "" : ""

    signal whatsNew
    signal tune
    signal remove

    height: about.length > 0 ? 90 : 72

    AppIcon {
        id: icon
        x: 14
        anchors.verticalCenter: row.verticalCenter
        pkgName: "appimage/" + row.modelData.id
        size: 44
    }

    Column {
        id: texts
        anchors.left: icon.right
        anchors.leftMargin: 14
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
                source: "appimage"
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
            text: row.modelData.missing ? qsTr("The file is gone: %1").arg(row.modelData.path)
                : row.hasUpdate ? qsTr("Release %1 is available from %2").arg(row.modelData.update).arg(row.origin)
                : [row.modelData.skipped.length > 0 ? qsTr("Release %1 skipped").arg(row.modelData.skipped) : "",
                    row.modelData.version, row.modelData.size, row.origin].filter(part => part.length > 0).join(" · ")
            color: row.modelData.missing ? Look.warning : row.hasUpdate ? Look.accent : Look.textMuted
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
            enabled: !row.client.busy
            size: "small"
            text: qsTr("Update")
            Accessible.name: qsTr("Update %1").arg(row.modelData.name)
            onClicked: row.client.update(row.modelData.id)
        }

        PillButton {
            visible: row.origin.length > 0
            enabled: !row.client.busy
            size: "small"
            tone: "soft"
            text: qsTr("Options")
            Accessible.name: qsTr("Update options of %1").arg(row.modelData.name)
            onClicked: row.tune()
        }

        PillButton {
            visible: !row.modelData.missing && !row.modelData.terminal && row.modelData.owned
            size: "small"
            tone: "soft"
            text: qsTr("Open")
            Accessible.name: qsTr("Open %1").arg(row.modelData.name)
            onClicked: row.client.launch(row.modelData.id)
        }

        PillButton {
            size: "small"
            enabled: !row.client.busy
            tone: "danger"
            text: qsTr("Remove")
            Accessible.name: qsTr("Remove %1").arg(row.modelData.name)
            onClicked: row.remove()
        }
    }
}
