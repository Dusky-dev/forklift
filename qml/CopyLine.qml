import QtQuick
import QtQuick.Controls.Basic

// One line of text that can be selected and copied. If it is cut off, it ends in "…" until it is clicked; then a
// drag scrolls through all of it.
Item {
    id: root

    property alias text: edit.text
    property alias color: edit.color
    property alias font: edit.font
    property alias elide: short.elide
    property bool muted: false
    /// for one that does something when it is clicked
    property int cursorShape: Qt.IBeamCursor
    readonly property bool whole: edit.implicitWidth <= width || edit.activeFocus

    // as in CopyText
    signal tapped

    implicitWidth: Math.ceil(edit.implicitWidth)
    implicitHeight: edit.implicitHeight
    baselineOffset: edit.baselineOffset

    TextInput {
        id: edit
        width: root.width
        anchors.verticalCenter: root.verticalCenter
        opacity: root.whole ? 1 : 0
        readOnly: true
        selectByMouse: true
        clip: true
        color: root.muted ? Look.textMuted : Look.text
        selectionColor: Look.accent
        selectedTextColor: Look.accentInk
        font.pixelSize: root.muted ? Look.fontLabel : Look.fontBody
        Accessible.role: Accessible.StaticText
        Accessible.name: text
        ContextMenu.menu: TextMenu {
            editor: edit
        }
        // from the start again once it is cut off
        onActiveFocusChanged: if (!activeFocus) cursorPosition = 0

        TapHandler {
            onTapped: root.tapped()
        }

        HoverHandler {
            cursorShape: root.cursorShape
        }
    }

    PlainText {
        id: short
        anchors.fill: edit
        visible: !root.whole
        text: edit.text
        color: edit.color
        font: edit.font
        elide: Text.ElideRight
        Accessible.ignored: true
    }
}
