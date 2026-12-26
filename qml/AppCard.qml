import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

AbstractButton {
    id: root

    required property string pkgName
    property string title
    property string summary
    /// Shown in place of the summary when set.
    property string note
    property string source
    property bool installed: false
    property bool upgradable: false
    /// Tick boxes are shown on every card, not only on the one under the mouse.
    property bool selectMode: false
    /// The card can be ticked, apart from its install or remove icon.
    property bool markable: false
    property bool showTags: false
    /// The install or remove icon. Without it the card only opens the app.
    property bool queueButtonShown: true

    /// Shift+click selects everything up to this card. Without it, it is a plain click.
    property bool selectsRanges: false

    /// It was ticked, or put on the pending list, here.
    signal toggled
    signal rangeClicked

    function toggle(): void {
        if (markable)
            Backend.toggleMarked(pkgName);
        else
            Backend.togglePending(pkgName);
        toggled();
    }

    // AppCard is only used for alpm packages, where foreign entries exist only when installed.
    readonly property bool queued: Backend.pendingCount > 0 && Backend.isPending(pkgName)
    readonly property bool marked: markable && Backend.markedCount > 0 && Backend.isMarked(pkgName)

    implicitWidth: 300
    implicitHeight: 104
    Accessible.name: title
    Accessible.description: description

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Space && (event.modifiers & Qt.ControlModifier)) {
            root.toggle();
            event.accepted = true;
        }
    }

    readonly property string description: note.length > 0 ? note : summary

    // `revision` only makes the binding look again after a change.
    readonly property list<appTag> tags: showTags ? tagsOf(pkgName, Backend.tags.revision) : []

    function tagsOf(name: string, revision: int): list<appTag> {
        return Backend.tags.of(name)
    }

    // On top of the button, for clicks with Ctrl or Shift only; every other press passes through.
    MouseArea {
        width: root.width
        height: root.height
        z: 1
        onPressed: mouse => mouse.accepted = mouse.modifiers === Qt.ControlModifier
            || (root.selectsRanges && mouse.modifiers === Qt.ShiftModifier)
        onClicked: mouse => {
            if (mouse.modifiers === Qt.ShiftModifier)
                root.rangeClicked();
            else
                root.toggle();
        }
    }

    background: Card {
        hovered: root.hovered || selectButton.hovered || queueButton.hovered
        focused: root.visualFocus
        selected: root.queued || root.marked
        forRemoval: root.installed && (root.queued || queueButton.hovered)
        marking: selectButton.hovered || queueButton.hovered
    }

    contentItem: Item {
        id: content

        AppIcon {
            id: icon
            x: 14
            anchors.verticalCenter: content.verticalCenter
            pkgName: root.pkgName
            size: 60
        }

        Column {
            id: texts
            anchors.left: icon.right
            anchors.leftMargin: 14
            anchors.right: content.right
            anchors.rightMargin: 14
            anchors.verticalCenter: content.verticalCenter
            spacing: 4

            SectionTitle {
                width: texts.width - (queueButton.visible ? 32 : 0)
                text: root.title
                elide: Text.ElideRight
            }

            Muted {
                width: texts.width - (queueButton.visible ? 32 : 0)
                text: root.description
                wrapMode: Text.WordWrap
                maximumLineCount: 2
                elide: Text.ElideRight
                lineHeight: 1.1
            }

            Row {
                id: badges
                spacing: 6
                topPadding: 2

                SourceBadge {
                    source: root.source
                }

                Pill {
                    visible: root.installed && !root.queued
                    text: root.upgradable ? qsTr("Update available") : qsTr("Installed")
                    glyph: root.upgradable ? "M12 19V5M6 11l6-6l6 6" : "M5 12.5l4.5 4.5L19 7"
                    ink: root.upgradable ? Look.warning : Look.text
                    glyphInk: root.upgradable ? Look.warning : Look.accent
                    color: root.upgradable ? Look.warningSoft : Look.surfaceAlt
                }

                Pill {
                    visible: root.queued
                    text: root.installed ? qsTr("Will be removed") : qsTr("Will be installed")
                    glyph: root.installed ? "M6 12h12" : "M12 6v12M6 12h12"
                    ink: queueButton.ink
                    color: Look.surface
                }

                Repeater {
                    // more would not fit; the details page shows them all
                    model: root.tags.slice(0, 2)

                    TagPill {
                        required property appTag modelData

                        maxWidth: 84
                        text: modelData.name
                        dotColor: modelData.color
                        icon: modelData.icon
                    }
                }
            }
        }

        QueueButton {
            id: queueButton
            visible: root.queueButtonShown
            anchors.verticalCenter: content.verticalCenter
            anchors.right: content.right
            anchors.rightMargin: 12
            queued: root.queued
            forRemoval: root.installed
            itemName: root.title
            onClicked: Backend.togglePending(root.pkgName)
        }

        SelectToggle {
            id: selectButton
            x: 4
            y: 4
            visible: root.markable && (root.selectMode || root.hovered || root.visualFocus || hovered || Backend.markedCount > 0)
            selected: root.marked
            itemName: root.title
            onClicked: root.toggle()
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
