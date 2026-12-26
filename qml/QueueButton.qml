import QtQuick
import QtQuick.Controls.Basic

// The install or remove icon of an app. A click puts it on the pending list or takes it off.
AbstractButton {
    id: root

    /// The app is installed, so the button removes it.
    property bool forRemoval: false
    property bool queued: false
    /// The app was removed, and installing it puts it back.
    property bool returning: false
    /// What the app is called, for screen readers.
    property string itemName
    readonly property color ink: Look.selectionInk(forRemoval)

    width: 32
    height: 32
    focusPolicy: Qt.NoFocus
    Accessible.name: queued ? qsTr("Take %1 off the pending changes").arg(itemName)
        : forRemoval ? qsTr("Remove %1").arg(itemName) : returning ? qsTr("Put back %1").arg(itemName) : qsTr("Install %1").arg(itemName)

    ToolTip.visible: hovered
    ToolTip.delay: 500
    ToolTip.text: queued ? qsTr("Take off the pending changes")
        : forRemoval ? qsTr("Remove") : returning ? qsTr("Put back") : qsTr("Install")

    background: Rectangle {
        radius: height / 2
        color: root.queued ? root.ink : root.hovered ? (root.forRemoval ? Look.dangerSoft : Look.accentSoft) : "transparent"
        border.width: root.queued ? 0 : 1.5
        border.color: root.hovered ? root.ink : Look.border
    }

    contentItem: Item {
        Glyph {
            anchors.centerIn: parent
            size: 17
            strokeWidth: 2
            path: root.forRemoval ? "M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 11v5M14 11v5"
                : root.returning ? "M9 5L4 10l5 5M4 10h10a5 5 0 0 1 0 10h-3" : "M12 4v11M7 10.5l5 5l5-5M5 20h14"
            color: root.queued ? (root.forRemoval ? Look.surface : Look.accentInk)
                : root.forRemoval && !root.hovered ? Look.textMuted : root.ink
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
