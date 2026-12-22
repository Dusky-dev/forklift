pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

/// The files a package owns, or for one that is not installed, those pacman's file lists
/// name for it. With a filter.
Column {
    id: root

    required property bool installed
    required property bool loading
    required property list<string> files
    required property bool listsDownloaded
    required property string listedVersion
    required property string repoVersion

    readonly property bool outdated: !installed && files.length > 0 && listedVersion !== repoVersion

    readonly property var shown: {
        const needle = filter.text.toLowerCase()
        return needle.length > 0 ? files.filter(file => file.toLowerCase().includes(needle)) : files
    }

    spacing: 10

    Muted {
        id: status
        visible: root.files.length === 0 || root.outdated
        width: parent.width
        wrapMode: Text.WordWrap
        text: root.outdated ? qsTr("These are the files of version %1.").arg(root.listedVersion)
            : root.loading ? qsTr("Reading the file list…")
            : root.installed || root.listedVersion.length > 0 ? qsTr("This package has no files.")
            : root.listsDownloaded ? qsTr("The downloaded file lists do not have this package yet.")
            : qsTr("To see what this package would install, download pacman’s file lists.")
    }

    PillButton {
        id: download
        visible: !root.installed && !root.loading
        tone: "soft"
        text: root.listsDownloaded ? qsTr("Update file lists") : qsTr("Download file lists")
        onClicked: Backend.refreshFileLists()
    }

    SearchField {
        id: filter
        visible: root.files.length > 0
        width: parent.width
        placeholderText: qsTr("Filter files")
    }

    Muted {
        id: count
        visible: root.files.length > 0
        text: qsTr("%1 of %2").arg(root.shown.length).arg(root.files.length)
    }

    ListView {
        visible: root.files.length > 0
        width: parent.width
        height: root.height - filter.height - count.height - 2 * root.spacing
            - (status.visible ? status.height + root.spacing : 0)
            - (download.visible ? download.height + root.spacing : 0)
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        model: root.shown

        ScrollBar.vertical: ScrollBar {}

        WheelScroll {}

        delegate: PlainText {
            required property string modelData

            width: ListView.view.width - Look.gutter
            height: 24
            text: modelData
            elide: Text.ElideMiddle
            verticalAlignment: Text.AlignVCenter
        }
    }
}
