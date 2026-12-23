import QtQuick
import CachyOS.PackageInstaller

// What the malware scan of a file that waits to be installed came to
Column {
    id: root

    required property FileScanner scan

    visible: result.visible || remark.visible
    spacing: 10

    Notice {
        id: result
        width: root.width
        tone: root.scan.hits.length > 0 ? Notice.Danger : Notice.Info
        text: root.scan.running ? qsTr("Scanning for known malware…")
            : root.scan.hits.length > 0 ? qsTr("The malware scan recognised: %1. Do not install this unless you are sure that it is a false alarm.").arg(root.scan.hits.join(", "))
            : root.scan.scanned ? qsTr("The scan found no known malware. It cannot recognise malware that is new.") : ""
    }

    Notice {
        id: remark
        width: root.width
        tone: Notice.Warning
        text: root.scan.running ? "" : root.scan.note

        PillButton {
            visible: !Backend.scannerAvailable
            size: "small"
            tone: "soft"
            text: qsTr("Install ClamAV")
            onClicked: Backend.install("clamav")
        }
    }
}
