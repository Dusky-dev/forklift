import QtQuick
import QtQuick.Controls.Basic

// Says that something was read, before it can be built
CheckBox {
    id: root

    contentItem: PlainText {
        leftPadding: root.indicator.width + 10
        text: root.text
        verticalAlignment: Text.AlignVCenter
    }

    indicator: Rectangle {
        implicitWidth: 20
        implicitHeight: 20
        y: (root.height - height) / 2
        radius: 5
        color: root.checked ? Look.accent : Look.surface
        border.width: root.checked ? 0 : (root.visualFocus ? 2 : 1)
        border.color: root.visualFocus ? Look.accent : Look.textMuted

        Glyph {
            anchors.centerIn: parent
            visible: root.checked
            size: 16
            strokeWidth: 2.6
            color: Look.accentInk
            path: "M5 12.5l4.5 4.5L19 7"
        }
    }
}
