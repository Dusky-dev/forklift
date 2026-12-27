import QtQuick
import QtQuick.Layouts

// The bar that floats over a page while packages are collected: what they are on the left,
// what can be done with all of them on the right.
Rectangle {
    id: root

    property alias text: countLabel.text
    property alias names: nameList.text
    /// what the frame and the first line are drawn in
    property color ink: Look.accent
    /// Something is being done: a line along the bottom moves.
    property bool busy: false
    default property alias actions: actionRow.data

    implicitHeight: Look.selectionBarHeight
    radius: Look.radiusLarge
    color: Look.surface
    border.width: 1.5
    border.color: root.ink

    // The summary and the gaps between buttons cover clickable package cards.
    MouseArea {
        anchors.fill: parent
    }

    RunningLine {
        visible: root.busy
        x: Look.radiusLarge
        y: root.height - height - 5
        width: root.width - 2 * x
        height: 3
    }

    Column {
        id: summary
        anchors.left: root.left
        anchors.leftMargin: 20
        anchors.right: actionRow.left
        anchors.rightMargin: 16
        anchors.verticalCenter: root.verticalCenter
        spacing: 2

        PlainText {
            id: countLabel
            width: parent.width
            font.pixelSize: Look.fontLead
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }

        Muted {
            id: nameList
            visible: text.length > 0
            width: parent.width
            font.pixelSize: Look.fontSmall
            elide: Text.ElideRight
        }
    }

    RowLayout {
        id: actionRow
        anchors.right: root.right
        anchors.rightMargin: 14
        anchors.verticalCenter: root.verticalCenter
        spacing: 8
    }
}
