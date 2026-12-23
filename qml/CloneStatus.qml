import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// What is being cloned or updated right now, and why the last one failed
Column {
    id: root

    readonly property CloneClient client: Backend.clones
    readonly property bool active: client.subject.length > 0

    visible: active || client.error.length > 0
    spacing: 8

    Row {
        id: line
        visible: root.active
        width: root.width
        spacing: 10

        BusyIndicator {
            width: 22
            height: 22
            running: line.visible
        }

        Muted {
            anchors.verticalCenter: parent.verticalCenter
            width: line.width - 32 - (stop.visible ? stop.width + 10 : 0)
            text: (root.client.updating ? qsTr("Updating %1…") : qsTr("Cloning %1…")).arg(root.client.subject)
                + (root.client.progress < 0 ? "" : qsTr(" %1 %").arg(root.client.progress))
            font.pixelSize: Look.fontBody
            elide: Text.ElideMiddle
        }

        PillButton {
            id: stop
            visible: root.client.stoppable
            size: "small"
            tone: "soft"
            text: qsTr("Stop")
            onClicked: root.client.stop()
        }
    }

    PlainText {
        visible: text.length > 0
        width: root.width
        text: root.client.error
        color: Look.danger
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
    }
}
