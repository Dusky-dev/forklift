import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// What the AppImage client is doing, or what the last action came to
Column {
    id: status

    readonly property AppImageClient client: Backend.appImages

    // something else is looking for releases too
    property bool alsoChecking: false
    // follows the message that an app was added, to say where it is listed
    property string addedNote
    readonly property bool looking: status.client.checking || alsoChecking
    readonly property bool working: (status.client.busy && !status.client.undecided) || looking

    visible: working || status.client.undecided || status.client.error.length > 0 || status.client.added.length > 0
    spacing: 10

    Notice {
        width: status.width
        tone: Notice.Danger
        text: status.client.undecided ? qsTr("The malware scan recognised something in %1: %2. Do not add it unless you are sure that it is a false alarm.").arg(status.client.subject).arg(status.client.scan.hits.join(", ")) : ""

        PillButton {
            size: "small"
            tone: "primary"
            text: qsTr("Don't add")
            onClicked: status.client.decide(false)
        }

        PillButton {
            size: "small"
            tone: "soft"
            text: qsTr("Add anyway")
            onClicked: status.client.decide(true)
        }
    }

    VirusTotalLink {
        width: status.width
        file: status.client.undecided ? status.client.scan.file : ""
    }

    Row {
        width: parent.width
        visible: status.working || (!status.client.undecided && (status.client.error.length > 0 || status.client.added.length > 0))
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
                : status.client.scan.running ? qsTr("Scanning %1 for malware…").arg(status.client.subject)
                : status.client.busy ? qsTr("Adding %1…").arg(status.client.subject)
                : status.looking ? qsTr("Looking for newer releases…")
                : [status.client.error, status.client.added, status.client.added.length > 0 ? status.addedNote : ""].filter(part => part.length > 0).join("\n")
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
}
