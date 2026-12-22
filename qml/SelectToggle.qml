import QtQuick
import QtQuick.Controls.Basic

// The tick box of a card or row: an empty ring, or a filled one with a check once selected.
AbstractButton {
    id: root

    property bool selected: false
    /// What the item is called, for screen readers.
    property string itemName

    width: 28
    height: 28
    focusPolicy: Qt.NoFocus
    Accessible.name: selected ? qsTr("Deselect %1").arg(itemName) : qsTr("Select %1").arg(itemName)
    Accessible.checkable: true
    Accessible.checked: selected

    ToolTip.visible: hovered
    ToolTip.delay: 500
    ToolTip.text: selected ? qsTr("Remove from selection") : qsTr("Select")

    background: Rectangle {
        width: 24
        height: 24
        anchors.centerIn: parent
        radius: 12
        color: root.selected ? Look.accent : Look.surface
        border.width: root.selected ? 0 : 1.5
        border.color: root.hovered ? Look.accent : Look.textMuted
    }

    contentItem: Item {
        Glyph {
            visible: root.selected
            anchors.centerIn: parent
            size: 14
            strokeWidth: 2.4
            path: "M5 12.5l4.5 4.5L19 7"
            color: Look.accentInk
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
