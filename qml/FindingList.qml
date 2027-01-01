pragma ComponentBehavior: Bound
import QtQuick

// What the automatic check of a script wants a reviewer to look at. One that is about a line
// can be clicked to go there.
Column {
    id: findingList

    property list<finding> findings

    signal reveal(string file, int line)

    Repeater {
        model: findingList.findings

        Rectangle {
            id: finding

            required property finding modelData
            required property int index
            readonly property string severity: modelData.severity
            readonly property bool located: modelData.line > 0
            readonly property color ink: Look.severityColor(severity, false)

            function show(): void {
                if (located)
                    findingList.reveal(modelData.file, modelData.line);
            }

            width: findingList.width
            height: findingBody.height + 24
            color: findingHover.hovered && located ? Look.surfaceHover : "transparent"
            Accessible.role: located ? Accessible.Button : Accessible.StaticText
            Accessible.name: severityPill.text + ": " + (modelData.fresh ? qsTr("New in this update") + ": " : "") + modelData.title + ". " + modelData.detail
            Accessible.onPressAction: show()

            Rectangle {
                visible: finding.index > 0
                x: 16
                width: finding.width - 32
                height: 1
                color: Look.border
            }

            Pill {
                id: severityPill
                x: 16
                y: 13
                width: 84
                implicitHeight: 22
                text: Look.severityLabel(finding.severity)
                ink: finding.ink
                color: Look.severityColor(finding.severity, true)
                font.pixelSize: Look.fontSmall
            }

            Column {
                id: findingBody
                anchors.left: severityPill.right
                anchors.leftMargin: 14
                anchors.right: finding.right
                anchors.rightMargin: 16
                y: 12
                spacing: 4

                Pill {
                    visible: finding.modelData.fresh
                    text: qsTr("New in this update")
                    ink: finding.ink
                    color: Look.severityColor(finding.severity, true)
                }

                CopyText {
                    width: findingBody.width
                    text: finding.modelData.title
                    onTapped: finding.show()
                    font.weight: Font.DemiBold
                }

                CopyText {
                    font.pixelSize: Look.fontBody
                    width: findingBody.width
                    text: finding.modelData.detail
                    onTapped: finding.show()
                    muted: true
                }

                CopyLine {
                    visible: finding.located
                    width: findingBody.width
                    text: qsTr("%1, line %2").arg(finding.modelData.file).arg(finding.modelData.line) + "   " + finding.modelData.excerpt
                    onTapped: finding.show()
                    color: finding.ink
                    font.family: "monospace"
                    font.pixelSize: Look.fontSmall
                }
            }

            HoverHandler {
                id: findingHover
                enabled: finding.located
                cursorShape: Qt.PointingHandCursor
            }

            TapHandler {
                enabled: finding.located
                onTapped: finding.show()
            }
        }
    }
}
