import QtQuick
import QtQuick.Controls.Basic

// A single line to type a name or address into.
TextField {
    id: root

    implicitHeight: 40
    leftPadding: 14
    rightPadding: 14
    font.pixelSize: Look.fontBody
    color: Look.text
    placeholderTextColor: Look.textMuted
    selectionColor: Look.accent
    selectedTextColor: Look.accentInk
    selectByMouse: true
    ContextMenu.menu: TextMenu {
        editor: root
    }

    background: Rectangle {
        radius: height / 2
        color: Look.surface
        border.width: root.activeFocus ? 2 : 1
        border.color: root.activeFocus ? Look.accent : Look.border
    }
}
