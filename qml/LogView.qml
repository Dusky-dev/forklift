pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// The output of a transaction as one text, so that a selection can span lines.
Rectangle {
    id: root

    required property Transaction source
    readonly property bool empty: edit.length === 0
    /// New lines are followed until the user scrolls up or selects something.
    property bool following: true

    property bool scrolling: false

    function toEnd() {
        if (following) {
            scrolling = true
            flick.contentY = Math.max(0, flick.contentHeight - flick.height)
            scrolling = false
        }
    }

    onVisibleChanged: if (visible) Qt.callLater(toEnd)
    radius: Look.radiusSmall
    color: Look.window
    border.width: 1
    border.color: Look.border

    Connections {
        target: root.source

        function onLogChanged(added: string, dropped: int) {
            edit.insert(edit.length, edit.length > 0 ? "\n" + added : added)
            if (dropped > 0) {
                edit.remove(0, dropped)
            }
        }

        function onLogCleared() {
            edit.clear()
            root.following = true
        }
    }

    Flickable {
        id: flick

        anchors.fill: parent
        anchors.margins: 1
        clip: true
        contentWidth: width
        contentHeight: edit.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        onContentHeightChanged: Qt.callLater(root.toEnd)
        onHeightChanged: Qt.callLater(root.toEnd)
        onContentYChanged: if (!root.scrolling) root.following = atEnd()

        function atEnd(): bool {
            return edit.selectedText.length === 0 && contentY >= contentHeight - height - 4
        }

        ScrollBar.vertical: ScrollBar {}
        WheelScroll {}

        CopyText {
            id: edit

            function follow() {
                // keep the end of a selection in view while it is dragged past the edge
                if (activeFocus && selectedText.length > 0) {
                    const top = cursorRectangle.y
                    const bottom = top + cursorRectangle.height
                    if (top < flick.contentY) {
                        flick.contentY = Math.max(0, top)
                    } else if (bottom > flick.contentY + flick.height) {
                        flick.contentY = Math.min(bottom, flick.contentHeight) - flick.height
                    }
                }
            }

            width: flick.width
            padding: 10
            rightPadding: 14
            wrapMode: TextEdit.WrapAnywhere
            font.family: "monospace"
            font.pixelSize: Look.fontSmall
            Accessible.name: qsTr("Details")
            onSelectedTextChanged: root.following = flick.atEnd()
            onCursorRectangleChanged: follow()
        }
    }
}
