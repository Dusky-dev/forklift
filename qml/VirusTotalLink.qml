import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Opens what the scanners of VirusTotal said about a file, which is found by its checksum
Column {
    id: root

    /// Either the checksum, or a file whose checksum is worked out when it is asked for.
    property string sha256
    property string file

    visible: sha256.length > 0 || file.length > 0
    spacing: 4

    AbstractButton {
        id: link
        padding: 0
        text: qsTr("See what VirusTotal knows about this file")
        Accessible.role: Accessible.Link
        Accessible.name: text
        onClicked: root.sha256.length > 0 ? Backend.openVirusTotal(root.sha256) : Backend.openVirusTotalFor(root.file)

        contentItem: PlainText {
            text: link.text
            color: Look.accent
            font.underline: link.visualFocus || link.hovered
            elide: Text.ElideRight
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }

    Muted {
        width: root.width
        text: qsTr("Opens virustotal.com with the checksum of the file. The file itself is not sent, so there is no result if nobody has uploaded it there.")
        wrapMode: Text.WordWrap
    }
}
