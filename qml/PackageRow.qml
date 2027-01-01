import QtQuick
import QtQuick.Controls.Basic

// A dense single-line entry, used for updates, AUR results and Flatpak apps.
AbstractButton {
    id: root

    required property string pkgName
    property string title
    property string summary
    property string source
    property string trailing
    property color trailingColor: Look.textMuted
    /// How old the version is, while it is new enough to matter. See Backend.youngAge().
    property string age
    /// A word of warning, such as that it is reported as malware.
    property string alarm
    /// Shows a tick box at the end of the row.
    property bool selectable: false
    property bool selected: false
    /// Shows the install or remove icon at the end of the row.
    property bool queueable: false
    /// It is one of the pending changes.
    property bool queued: false
    /// Said while it is queued, instead of that it will be installed or removed.
    property string queuedText
    /// The entry is installed, so its icon removes it.
    property bool forRemoval: false

    /// Offers to show what is new in the update.
    property bool whatsNew: false

    /// The day its update is due, while it waits for that; see Backend.pace.
    property string waitsUntil
    readonly property bool dimmed: waitsUntil.length > 0 && !selected

    signal whatsNewClicked
    signal toggleSelection
    signal toggleQueued

    implicitHeight: 64
    Accessible.name: [title, alarm, age].filter(part => part.length > 0).join(", ")
    Accessible.description: waitsUntil.length > 0 ? qsTr("Waits until %1").arg(waitsUntil) : ""

    Keys.onPressed: event => {
        if ((root.selectable || root.queueable) && event.key === Qt.Key_Space && (event.modifiers & Qt.ControlModifier)) {
            if (root.selectable)
                root.toggleSelection();
            else
                root.toggleQueued();
            event.accepted = true;
        }
    }

    background: Card {
        radius: Look.radiusSmall + 2
        hovered: root.hovered || selectButton.hovered || queueButton.hovered
        focused: root.visualFocus
        selected: root.queued
        forRemoval: root.forRemoval
        marking: queueButton.hovered
    }

    contentItem: Item {
        id: content

        AppIcon {
            id: icon
            x: 12
            anchors.verticalCenter: content.verticalCenter
            pkgName: root.pkgName
            size: 40
            opacity: root.dimmed ? 0.45 : 1
        }

        Column {
            id: texts
            anchors.left: icon.right
            anchors.leftMargin: 12
            anchors.right: notesButton.visible ? notesButton.left : trailingText.left
            anchors.rightMargin: 12
            anchors.verticalCenter: content.verticalCenter
            spacing: 2

            Row {
                id: titleRow
                opacity: root.dimmed ? 0.55 : 1
                width: texts.width
                spacing: 8

                PlainText {
                    width: Math.min(implicitWidth, texts.width - badge.width - 8 - (alarmPill.visible ? alarmPill.width + 8 : 0) - (agePill.visible ? agePill.width + 8 : 0))
                    text: root.title
                    font.pixelSize: Look.fontLead
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }

                SourceBadge {
                    id: badge
                    anchors.verticalCenter: titleRow.verticalCenter
                    source: root.source
                }

                Pill {
                    id: alarmPill
                    visible: text.length > 0
                    anchors.verticalCenter: titleRow.verticalCenter
                    text: root.alarm
                    color: Look.dangerSoft
                    ink: Look.danger
                }

                Pill {
                    id: agePill
                    visible: text.length > 0
                    anchors.verticalCenter: titleRow.verticalCenter
                    text: root.age
                    color: Look.warningSoft
                    ink: Look.warning
                }
            }

            Muted {
                width: texts.width
                text: root.waitsUntil.length > 0 ? qsTr("Waits until %1").arg(root.waitsUntil) : root.summary
                elide: Text.ElideRight
            }
        }

        PillButton {
            id: notesButton
            visible: root.whatsNew
            anchors.right: trailingText.left
            anchors.rightMargin: 12
            anchors.verticalCenter: content.verticalCenter
            size: "small"
            tone: "soft"
            text: qsTr("What’s new")
            Accessible.name: qsTr("What’s new in %1").arg(root.title)
            onClicked: root.whatsNewClicked()
        }

        Muted {
            id: trailingText
            anchors.right: selectButton.visible ? selectButton.left : queueButton.visible ? queueButton.left : content.right
            anchors.rightMargin: selectButton.visible ? 8 : queueButton.visible ? 12 : 14
            anchors.verticalCenter: content.verticalCenter
            width: Math.min(implicitWidth, content.width * 0.42)
            horizontalAlignment: Text.AlignRight
            text: !root.queued ? root.trailing : root.queuedText.length > 0 ? root.queuedText : root.forRemoval ? qsTr("Will be removed") : qsTr("Will be installed")
            color: root.queued ? queueButton.ink : root.trailingColor
            opacity: root.dimmed ? 0.55 : 1
            elide: Text.ElideMiddle
        }

        SelectToggle {
            id: selectButton
            visible: root.selectable
            anchors.right: content.right
            anchors.rightMargin: 10
            anchors.verticalCenter: content.verticalCenter
            selected: root.selected
            itemName: root.title
            onClicked: root.toggleSelection()
        }

        QueueButton {
            id: queueButton
            visible: root.queueable
            anchors.right: content.right
            anchors.rightMargin: 12
            anchors.verticalCenter: content.verticalCenter
            queued: root.queued
            forRemoval: root.forRemoval
            itemName: root.title
            onClicked: root.toggleQueued()
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
