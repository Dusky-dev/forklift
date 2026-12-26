import QtQuick

// One package inside a Python environment, with a button if something can be done to it
Item {
    id: part

    property string name
    property string version
    property string note
    /// The text of the button; empty for none.
    property string action
    /// Of a second one before it.
    property string update
    /// The note says what is about to happen.
    property bool marked: false

    signal triggered
    signal updateTriggered

    height: action.length > 0 || update.length > 0 ? 40 : 28

    PlainText {
        id: partName
        anchors.verticalCenter: part.verticalCenter
        width: Math.min(implicitWidth, part.width * 0.4)
        text: part.name
        font.weight: part.action.length > 0 ? Font.DemiBold : Font.Normal
        elide: Text.ElideRight
    }

    Muted {
        anchors.left: partName.right
        anchors.leftMargin: 8
        anchors.right: buttons.left
        anchors.rightMargin: 10
        anchors.verticalCenter: part.verticalCenter
        text: [part.version, part.note].filter(text => text.length > 0).join(" · ")
        color: part.marked ? Look.accent : Look.textMuted
        elide: Text.ElideRight
    }

    Row {
        id: buttons
        anchors.right: part.right
        anchors.verticalCenter: part.verticalCenter
        spacing: 8

        PillButton {
            visible: part.update.length > 0
            size: "small"
            text: part.update
            Accessible.name: part.update + ": " + part.name
            onClicked: part.updateTriggered()
        }

        PillButton {
            visible: part.action.length > 0
            size: "small"
            tone: "soft"
            text: part.action
            Accessible.name: part.action + ": " + part.name
            onClicked: part.triggered()
        }
    }
}
