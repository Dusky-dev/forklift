import QtCore
import QtQuick
import QtQuick.Controls.Basic

// Picks what a list is sorted by and which way round. The choice is remembered for each list.
Row {
    id: root

    /// What the choice is stored under.
    required property string list
    /// The choices besides the default order: { value, text, order }
    required property var options
    /// The order of the list without a choice, and what it is called.
    property int defaultOrder: 0
    property alias defaultText: box.anyText

    readonly property var choice: options.find(option => option.value === remembered.by)
    readonly property int order: choice !== undefined ? choice.order : defaultOrder
    readonly property bool reversed: choice !== undefined && remembered.reversed

    spacing: 6

    Settings {
        id: remembered
        category: "sort-" + root.list
        property string by: ""
        property bool reversed: false
    }

    FilterBox {
        id: box
        label: qsTr("Sort")
        anyText: qsTr("Relevance")
        value: root.choice !== undefined ? root.choice.value : ""
        options: root.options
        onPicked: value => {
            remembered.by = value;
            remembered.reversed = false;
        }
    }

    AbstractButton {
        id: direction
        visible: root.choice !== undefined
        width: 30
        height: 30
        Accessible.name: qsTr("Reverse the order")
        Accessible.checkable: true
        Accessible.checked: root.reversed
        ToolTip.visible: hovered
        ToolTip.delay: 500
        ToolTip.text: qsTr("Reverse the order")
        onClicked: remembered.reversed = !remembered.reversed

        background: Rectangle {
            radius: height / 2
            color: root.reversed ? Look.accentSoft : direction.hovered ? Look.surfaceAlt : Look.surface
            border.width: 1
            border.color: root.reversed || direction.visualFocus ? Look.accent : Look.border
        }

        contentItem: Item {
            Glyph {
                anchors.centerIn: parent
                size: 15
                strokeWidth: 2
                path: "M8 5v14M4.5 15.5L8 19l3.5-3.5M16 19V5M12.5 8.5L16 5l3.5 3.5"
                color: root.reversed ? Look.accent : Look.textMuted
            }
        }

        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }
}
