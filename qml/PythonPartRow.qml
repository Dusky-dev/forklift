import QtQuick

// One package inside a Python environment, with a button if something can be done to it
Item {
    id: part

    property string name
    property string version
    property string note
    /// How it compares with the project's requirements files, and its pythonStanding.state, which gives the color.
    property string verdict
    property string verdictState
    /// Said last, if there is room.
    property string extra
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

    Row {
        id: notes

        readonly property real room: buttons.x - x - 10

        anchors.left: partName.right
        anchors.leftMargin: 8
        anchors.verticalCenter: part.verticalCenter

        Muted {
            id: said
            width: Math.min(implicitWidth, notes.room)
            text: [part.version, part.note].filter(text => text.length > 0).join(" · ")
            color: part.marked ? Look.accent : Look.textMuted
            elide: Text.ElideRight
        }

        Muted {
            id: judged
            visible: part.verdict.length > 0
            width: Math.min(implicitWidth, Math.max(0, notes.room - said.width))
            text: " · " + part.verdict
            color: part.verdictState === "above" ? Look.danger : part.verdictState === "fits" ? Look.good : Look.warning
            elide: Text.ElideRight
        }

        Muted {
            visible: part.extra.length > 0
            width: Math.min(implicitWidth, Math.max(0, notes.room - said.width - (judged.visible ? judged.width : 0)))
            text: " · " + part.extra
            elide: Text.ElideRight
        }
    }

    Row {
        id: buttons
        anchors.right: part.right
        anchors.verticalCenter: part.verticalCenter
        spacing: 8

        PillButton {
            visible: part.update.length > 0
            size: "small"
            tone: part.verdict.length > 0 && part.verdictState !== "fits" ? "soft" : "primary"
            text: part.update
            Accessible.name: part.update + ": " + part.name + (part.verdict.length > 0 ? ", " + part.verdict : "")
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
