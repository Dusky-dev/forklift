import QtQuick
import QtQuick.Controls.Basic

// A list inside a sheet that scrolls once it gets long
Flickable {
    default property alias rows: column.data
    property alias spacing: column.spacing

    height: Math.min(column.height, 184)
    contentHeight: column.height
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    ScrollBar.vertical: ScrollBar {}

    WheelScroll {}

    Column {
        id: column
        width: parent.width
    }
}
