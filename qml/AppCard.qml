import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

AbstractButton {
    id: root

    required property string pkgName
    property string title
    property string summary
    property string source
    property bool installed: false
    property bool upgradable: false
    property bool selectMode: false
    /// Selected packages can be tagged as well as removed: do not announce a removal yet.
    property bool neutralSelection: false
    property bool showTags: false

    /// Shift+click selects everything up to this card. Without it, it is a plain click.
    property bool selectsRanges: false

    /// It was selected or deselected here.
    signal marked
    signal rangeClicked

    function toggle(): void {
        Backend.toggleSelected(pkgName);
        marked();
    }

    // AppCard is only used for alpm packages, where foreign entries exist only when installed.
    readonly property bool selected: Backend.selectedCount > 0 && Backend.isSelected(pkgName)

    implicitWidth: 300
    implicitHeight: 104
    Accessible.name: title
    Accessible.description: summary

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Space && (event.modifiers & Qt.ControlModifier)) {
            root.toggle();
            event.accepted = true;
        }
    }

    readonly property bool removing: selected && installed && !neutralSelection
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
        hovered: root.hovered || selectButton.hovered
        focused: root.visualFocus
        selected: root.selected
        forRemoval: root.installed && !root.neutralSelection
        marking: selectButton.hovered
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
                width: texts.width - (selectButton.visible ? 26 : 0)
                text: root.title
                elide: Text.ElideRight
            }

            Muted {
                width: texts.width
                text: root.summary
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
                    visible: root.installed && !root.selected
                    text: root.upgradable ? qsTr("Update available") : qsTr("Installed")
                    glyph: root.upgradable ? "M12 19V5M6 11l6-6l6 6" : "M5 12.5l4.5 4.5L19 7"
                    ink: root.upgradable ? Look.warning : Look.text
                    glyphInk: root.upgradable ? Look.warning : Look.accent
                    color: root.upgradable ? Look.warningSoft : Look.surfaceAlt
                }

                Pill {
                    visible: root.selected
                    text: root.removing ? qsTr("Will be removed") : root.installed ? qsTr("Selected") : qsTr("Will be installed")
                    glyph: root.removing ? "M6 12h12" : root.installed ? "M5 12.5l4.5 4.5L19 7" : "M12 6v12M6 12h12"
                    ink: selectButton.ink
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
                    }
                }
            }
        }

        SelectToggle {
            id: selectButton
            anchors.top: content.top
            anchors.topMargin: 8
            anchors.right: content.right
            anchors.rightMargin: 8
            visible: root.selectMode || root.selected || root.hovered || root.visualFocus || hovered || Backend.selectedCount > 0
            selected: root.selected
            forRemoval: root.installed
            neutral: root.neutralSelection
            itemName: root.title
            onClicked: root.toggle()
        }
    }

    HoverHandler {
        cursorShape: Qt.PointingHandCursor
    }
}
