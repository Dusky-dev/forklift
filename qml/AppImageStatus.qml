import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// What the AppImage client is doing, or what the last action came to
Row {
    id: status

    readonly property AppImageClient client: Backend.appImages

    // something else is looking for releases too
    property bool alsoChecking: false
    readonly property bool looking: status.client.checking || alsoChecking
    readonly property bool working: status.client.busy || looking

    visible: working || status.client.error.length > 0 || status.client.added.length > 0
    spacing: 10

    BusyIndicator {
        width: 22
        height: 22
        visible: status.working
        running: visible
    }

    PlainText {
        anchors.verticalCenter: parent.verticalCenter
        width: status.width - (status.working ? 32 : 0) - (stop.visible ? stop.width + 10 : 0)
        text: status.client.downloading && status.client.progress < 0 ? qsTr("Downloading %1…").arg(status.client.subject)
            : status.client.downloading ? qsTr("Downloading %1… %2 %").arg(status.client.subject).arg(status.client.progress)
            : status.client.busy ? qsTr("Adding %1…").arg(status.client.subject)
            : status.looking ? qsTr("Looking for newer releases…")
            : [status.client.error, status.client.added].filter(part => part.length > 0).join("\n")
        color: status.working ? Look.textMuted : status.client.error.length > 0 ? Look.danger : Look.accent
        wrapMode: Text.WordWrap
    }

    PillButton {
        id: stop
        visible: status.client.downloading
        size: "small"
        tone: "soft"
        text: qsTr("Stop")
        onClicked: status.client.cancelDownload()
    }
}
