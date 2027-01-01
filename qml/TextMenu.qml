pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic

// The right-click menu of a text field, or of text that can only be copied, in the theme's colours. Qt's own takes the desktop's palette.
// To be set as `ContextMenu.menu: TextMenu { editor: ... }`.
Menu {
    id: root

    /// a TextInput or a TextEdit
    required property var editor
    readonly property bool hasSelection: editor.selectedText.length > 0

    // a window of its own could not have rounded corners everywhere
    popupType: Popup.Item
    padding: 6
    margins: 8

    background: Rectangle {
        implicitWidth: 200
        radius: Look.radius
        color: Look.surface
        border.width: 1
        border.color: Look.border
    }

    component Entry: MenuItem {
        id: entry

        implicitHeight: visible ? 34 : 0
        leftPadding: 10
        rightPadding: 10
        spacing: 10
        font.pixelSize: Look.fontBody
        icon.width: 16
        icon.height: 16
        icon.color: enabled ? Look.text : Look.textMuted
        palette.windowText: enabled ? Look.text : Look.textMuted
        opacity: enabled ? 1 : 0.6

        background: Rectangle {
            radius: Look.radiusSmall
            color: entry.highlighted ? Look.surfaceAlt : "transparent"
        }
    }

    component Line: MenuSeparator {
        padding: visible ? 4 : 0
        contentItem: Rectangle {
            implicitHeight: 1
            color: Look.border
        }
    }

    Entry {
        text: qsTr("Undo")
        visible: !root.editor.readOnly
        icon.name: "edit-undo"
        enabled: root.editor.canUndo
        onTriggered: root.editor.undo()
    }

    Entry {
        text: qsTr("Redo")
        visible: !root.editor.readOnly
        icon.name: "edit-redo"
        enabled: root.editor.canRedo
        onTriggered: root.editor.redo()
    }

    Line {
        visible: !root.editor.readOnly
        height: visible ? implicitHeight : 0
    }

    Entry {
        text: qsTr("Cut")
        visible: !root.editor.readOnly
        icon.name: "edit-cut"
        enabled: !root.editor.readOnly && root.hasSelection
        onTriggered: root.editor.cut()
    }

    Entry {
        text: qsTr("Copy")
        icon.name: "edit-copy"
        enabled: root.hasSelection
        onTriggered: root.editor.copy()
    }

    Entry {
        text: qsTr("Paste")
        visible: !root.editor.readOnly
        icon.name: "edit-paste"
        enabled: root.editor.canPaste
        onTriggered: root.editor.paste()
    }

    Entry {
        text: qsTr("Delete")
        visible: !root.editor.readOnly
        icon.name: "edit-delete"
        enabled: !root.editor.readOnly && root.hasSelection
        onTriggered: root.editor.remove(root.editor.selectionStart, root.editor.selectionEnd)
    }

    Line {
        visible: !root.editor.readOnly
        height: visible ? implicitHeight : 0
    }

    Entry {
        text: qsTr("Select All")
        icon.name: "edit-select-all"
        enabled: root.editor.length > 0
        onTriggered: root.editor.selectAll()
    }
}
