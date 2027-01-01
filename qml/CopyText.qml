pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic

// Text that can be selected and copied, for messages people search for or report. Never markup, as PlainText.
TextEdit {
    id: root

    property bool muted: false

    /// Clicked rather than dragged over. The click does not reach what the text is in.
    signal tapped

    readOnly: true
    selectByMouse: true
    textFormat: TextEdit.PlainText
    wrapMode: TextEdit.Wrap
    color: muted ? Look.textMuted : Look.text
    selectionColor: Look.accent
    selectedTextColor: Look.accentInk
    font.pixelSize: muted ? Look.fontLabel : Look.fontBody
    Accessible.name: text
    ContextMenu.menu: TextMenu {
        editor: root
    }

    TapHandler {
        onTapped: root.tapped()
    }

    HoverHandler {
        cursorShape: root.hoveredLink.length > 0 ? Qt.PointingHandCursor : Qt.IBeamCursor
    }
}
