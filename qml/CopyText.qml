pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic

// Text that can be selected and copied, for messages people search for or report. Never markup, as PlainText.
TextEdit {
    id: root

    readOnly: true
    selectByMouse: true
    textFormat: TextEdit.PlainText
    wrapMode: TextEdit.Wrap
    color: Look.text
    selectionColor: Look.accent
    selectedTextColor: Look.accentInk
    font.pixelSize: Look.fontBody
    Accessible.name: text
    ContextMenu.menu: TextMenu {
        editor: root
    }

    HoverHandler {
        cursorShape: Qt.IBeamCursor
    }
}
