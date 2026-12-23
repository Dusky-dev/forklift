import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// One Python package in a list: what it is, where it came from and whether it is of use
AbstractButton {
    id: row

    required property pythonPackage modelData
    readonly property var unmet: modelData.needs.filter(link => !link.fits && !link.optional)

    signal open

    implicitHeight: 64
    hoverEnabled: true
    Accessible.name: [modelData.name, badge.text, verdict.text].join(", ")
    onClicked: open()

    background: Card {
        hovered: row.hovered
        focused: row.visualFocus
    }

    contentItem: Item {
        id: body

        Column {
            id: texts
            anchors.left: body.left
            anchors.leftMargin: 16
            anchors.right: verdict.left
            anchors.rightMargin: 14
            anchors.verticalCenter: body.verticalCenter
            spacing: 3

            Row {
                width: texts.width
                spacing: 8

                PlainText {
                    width: Math.min(implicitWidth, texts.width - badge.width - version.width - 16)
                    text: row.modelData.name
                    font.pixelSize: Look.fontLead
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }

                Muted {
                    id: version
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.modelData.version
                }

                SourceBadge {
                    id: badge
                    anchors.verticalCenter: parent.verticalCenter
                    source: row.modelData.origin
                }
            }

            Muted {
                width: texts.width
                text: [row.modelData.commands.length === 1 && row.modelData.commands[0] === row.modelData.name ? ""
                        : row.modelData.commands.length > 0 && row.modelData.commands.length <= 3 ? row.modelData.commands.join(", ")
                        : row.modelData.commands.length > 3 ? qsTr("%n command(s)", "", row.modelData.commands.length) : "",
                    row.modelData.summary].filter(part => part.length > 0).join(" · ")
                elide: Text.ElideRight
            }
        }

        PlainText {
            id: verdict
            anchors.right: body.right
            anchors.rightMargin: 16
            anchors.verticalCenter: body.verticalCenter
            width: Math.min(implicitWidth, body.width * 0.4)
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideRight
            text: {
                const first = row.modelData.neededBy.length > 0 ? row.modelData.neededBy[0].name : "";
                if (row.modelData.status === "stranded")
                    return qsTr("Python %1 is gone").arg(row.modelData.python);
                if (row.unmet.length > 0)
                    return row.unmet[0].version.length > 0 ? qsTr("Needs another %1").arg(row.unmet[0].name) : qsTr("%1 is missing").arg(row.unmet[0].name);
                switch (row.modelData.status) {
                case "wanted": return qsTr("You installed it");
                case "needed": return row.modelData.neededBy.length > 1
                    ? qsTr("Needed by %1 and %2 more").arg(first).arg(row.modelData.neededBy.length - 1) : qsTr("Needed by %1").arg(first);
                case "optional": return qsTr("Optional for %1").arg(first);
                case "unclear": return qsTr("Only you know");
                }
                return qsTr("Leftover");
            }
            color: row.modelData.status === "stranded" || row.unmet.length > 0 || row.modelData.status === "leftover" ? Look.warning : Look.textMuted
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
