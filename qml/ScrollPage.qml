import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

Flickable {
    id: root

    default property alias content: column.data
    property alias spacing: column.spacing
    /// distance of the first item from the top
    property real inset: Look.pagePadding
    /// on the left, on the right and below the last item
    property real sidePadding: Look.pagePadding
    /// The page is a part of a dialog, where no bar covers its end.
    property bool inDialog: false

    contentWidth: width
    contentHeight: column.height + inset + sidePadding + (inDialog ? 0 : Look.barSpace)
    boundsBehavior: Flickable.StopAtBounds

    ScrollBar.vertical: ScrollBar {}

    WheelScroll {}

    Column {
        id: column
        x: root.sidePadding
        y: root.inset
        width: root.width - 2 * root.sidePadding
        spacing: 22
    }
}
