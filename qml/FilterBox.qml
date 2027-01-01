pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic

// A drop-down that narrows a list down by one property, e.g. "Repository: Any".
ComboBox {
    id: root

    required property string label
    /// what an empty `value` is called
    property string anyText: qsTr("Any")
    /// the choices after "Any": { value, text, color?, icon? }
    property var options: []
    property string value

    signal picked(value: string)

    readonly property bool active: value.length > 0
    readonly property var entries: [{"value": "", "text": anyText}].concat(options)

    function textOf(value: string): string {
        const entry = entries.find(entry => entry.value === value);
        return entry !== undefined ? entry.text : value;
    }

    implicitHeight: 30
    implicitWidth: Math.min(caption.implicitWidth + 50, 260)
    model: entries
    textRole: "text"
    valueRole: "value"
    currentIndex: Math.max(0, entries.findIndex(entry => entry.value === value))
    displayText: root.label + ": " + textOf(value)
    Accessible.name: label
    Accessible.description: textOf(value)
    onActivated: index => root.picked(entries[index].value)

    background: Rectangle {
        radius: height / 2
        color: root.active ? Look.accentSoft : root.hovered ? Look.surfaceAlt : Look.surface
        border.width: 1
        border.color: root.active || root.visualFocus || root.popup.visible ? Look.accent : Look.border
    }

    contentItem: PlainText {
        id: caption
        leftPadding: 14
        text: root.displayText
        color: root.active ? Look.accent : Look.text
        font.pixelSize: Look.fontLabel
        font.weight: Font.DemiBold
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    indicator: Glyph {
        x: root.width - width - 12
        anchors.verticalCenter: root.verticalCenter
        size: 14
        strokeWidth: 2.2
        path: "M6 9l6 6 6-6"
        color: root.active ? Look.accent : Look.textMuted
    }

    delegate: ItemDelegate {
        id: entry

        required property int index
        required property var modelData

        width: ListView.view.width
        height: 34
        highlighted: root.highlightedIndex === index
        text: modelData.text

        background: Rectangle {
            radius: Look.radiusSmall
            color: entry.highlighted ? Look.surfaceAlt : "transparent"
        }

        contentItem: Item {
            TagMark {
                id: dot
                visible: entry.modelData.color !== undefined
                width: visible ? 14 : 0
                height: 14
                dotSize: 10
                anchors.verticalCenter: parent.verticalCenter
                color: entry.modelData.color ?? "transparent"
                icon: entry.modelData.icon ?? ""
            }

            PlainText {
                anchors.left: dot.right
                anchors.leftMargin: dot.visible ? 8 : 0
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: entry.text
                color: entry.modelData.value === root.value ? Look.accent : Look.text
                font.pixelSize: Look.fontLabel
                font.weight: entry.modelData.value === root.value ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
            }
        }
    }

    popup: Popup {
        y: root.height + 4
        width: Math.max(root.width, 220)
        height: Math.min(contentItem.implicitHeight + 2 * padding, 340)
        margins: 8
        padding: 6

        background: Rectangle {
            radius: Look.radius
            color: Look.surface
            border.width: 1
            border.color: Look.border
        }

        contentItem: ListView {
            implicitHeight: contentHeight
            clip: true
            model: root.popup.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {}
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
