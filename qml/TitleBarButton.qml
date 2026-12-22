import QtQuick
import QtQuick.Controls.Basic

// A window button with Breeze's shapes: the symbol alone, on a filled circle under the pointer.
AbstractButton {
    id: root

    property string glyph
    property bool closes: false
    property color ink
    /// what the circle is filled with, and the symbol on it
    property color backdrop
    property color hoveredInk

    width: 30
    // like the buttons of any title bar, not a stop for Tab
    focusPolicy: Qt.NoFocus
    Accessible.name: text

    background: Item {
        Rectangle {
            anchors.centerIn: parent
            width: 20
            height: 20
            radius: 10
            visible: root.hovered || root.down
            color: root.backdrop
            opacity: root.down ? 0.7 : 1
        }
    }

    contentItem: Item {
        Glyph {
            anchors.centerIn: parent
            size: 20
            strokeWidth: 1.5
            path: root.glyph
            color: root.hovered || root.down ? root.hoveredInk : root.ink
        }
    }
}
