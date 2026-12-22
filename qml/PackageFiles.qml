pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

/// The files an installed package owns, with a filter.
Column {
    id: root

    required property bool installed
    required property bool loading
    required property list<string> files

    readonly property var shown: {
        const needle = filter.text.toLowerCase()
        return needle.length > 0 ? files.filter(file => file.toLowerCase().includes(needle)) : files
    }

    spacing: 10

    Muted {
        visible: !root.installed || root.files.length === 0
        text: !root.installed ? qsTr("The files are listed once the package is installed.")
            : root.loading ? qsTr("Reading the file list…") : qsTr("This package has no files.")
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
