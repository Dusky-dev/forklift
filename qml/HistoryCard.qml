import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// An app of a run of the queue. One that was removed has a button that puts it back.
AbstractButton {
    id: root

    required property historyItem item
    /// It was removed, and not installed.
    property bool gone: false
    /// It is installed now.
    property bool present: false
    /// What to say of another copy that is installed, while this one is not.
    property string otherCopy
    /// It is among the pending changes.
    property bool queued: false

    signal returnToggled

    Accessible.name: item.title
    Accessible.description: item.summary

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Space && (event.modifiers & Qt.ControlModifier)) {
            if (queueButton.visible)
                root.returnToggled();
            event.accepted = true;
        }
    }

    // On top of the button, for clicks with Ctrl only; every other press passes through.
    MouseArea {
        width: root.width
        height: root.height
        z: 1
        enabled: queueButton.visible
        onPressed: mouse => mouse.accepted = mouse.modifiers === Qt.ControlModifier
        onClicked: root.returnToggled()
    }

    background: Card {
        hovered: root.hovered || queueButton.hovered
        focused: root.visualFocus
        selected: root.queued
        marking: queueButton.hovered
    }

    contentItem: Item {
        id: content

        AppIcon {
            id: icon
            x: 14
            anchors.verticalCenter: content.verticalCenter
            pkgName: root.item.kind === "package" ? root.item.name : root.item.kind + "/" + root.item.name
            size: 60
        }

        Column {
            id: texts
            anchors.left: icon.right
            anchors.leftMargin: 14
            anchors.right: queueButton.visible ? queueButton.left : content.right
            anchors.rightMargin: queueButton.visible ? 10 : 14
            anchors.verticalCenter: content.verticalCenter
            spacing: 4

            SectionTitle {
                width: texts.width
                text: root.item.title
                elide: Text.ElideRight
            }

            Muted {
                width: texts.width
                text: root.item.summary
                wrapMode: Text.WordWrap
                maximumLineCount: 2
                lineHeight: 1.1
                elide: Text.ElideRight
            }

            Row {
                spacing: 6
                topPadding: 2

                SourceBadge {
                    source: root.item.source
                }

                Pill {
                    visible: root.present && !root.queued
                    text: qsTr("Installed")
                    glyph: "M5 12.5l4.5 4.5L19 7"
                    ink: Look.text
                    glyphInk: Look.accent
                }

                Pill {
                    visible: root.otherCopy.length > 0 && !root.queued
                    text: root.otherCopy
                    ink: Look.text
                }

                Pill {
                    visible: root.queued
                    text: qsTr("Will be installed")
                    glyph: "M12 6v12M6 12h12"
                    ink: queueButton.ink
                    color: Look.surface
                }
            }
        }

        QueueButton {
            id: queueButton
            visible: root.gone && !root.present && root.item.returnable
            anchors.verticalCenter: content.verticalCenter
            anchors.right: content.right
            anchors.rightMargin: 12
            returning: true
            queued: root.queued
            itemName: root.item.title
            onClicked: root.returnToggled()
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
