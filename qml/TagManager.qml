pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Renames, recolours and deletes tags, and gives them icons.
Dialog {
    id: root

    readonly property TagStore store: Backend.tags
    /// the tag that a second click deletes
    property string deleting
    /// the tag whose colours and icons are shown
    property string coloring

    maxWidth: 480
    onOpened: deleting = coloring = ""

    // only for the list of icons there are
    TagMark {
        id: marks
        visible: false
    }

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: qsTr("Manage tags")
        }

        Muted {
            visible: tagList.count === 0
            width: body.width
            text: qsTr("There are no tags yet. Add one from the page of an installed app.")
            font.pixelSize: Look.fontBody
            wrapMode: Text.WordWrap
        }

        Notice {
            width: body.width
            tone: Notice.Danger
            text: root.store.error
        }

        ListView {
            id: tagList
            width: body.width
            height: Math.min(contentHeight, 380)
            spacing: 8
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.store.tags

            ScrollBar.vertical: ScrollBar {}

            delegate: Column {
                id: row

                required property appTag modelData
                readonly property bool open: root.coloring === modelData.name

                width: ListView.view.width - Look.gutter
                spacing: 8

                Row {
                    width: row.width
                    spacing: 8

                    AbstractButton {
                        id: colorButton
                        width: 40
                        height: 40
                        Accessible.name: qsTr("Change the colour and icon of %1").arg(row.modelData.name)
                        onClicked: root.coloring = row.open ? "" : row.modelData.name

                        background: Rectangle {
                            radius: width / 2
                            color: colorButton.hovered || row.open ? Look.surfaceAlt : "transparent"
                            border.width: colorButton.visualFocus ? 2 : 0
                            border.color: Look.accent
                        }
                        contentItem: Item {
                            TagMark {
                                anchors.centerIn: parent
                                size: 20
                                dotSize: 18
                                color: row.modelData.color
                                icon: row.modelData.icon
                            }
                        }

                        HoverHandler {
                            cursorShape: Qt.PointingHandCursor
                        }
                    }

                    TextInputField {
                        id: nameField
                        readonly property bool usable: root.store.isFree(text, row.modelData.name)

                        width: row.width - colorButton.width - deleteButton.width - 16
                        maximumLength: 40
                        text: row.modelData.name
                        color: usable ? Look.text : Look.danger
                        Accessible.name: qsTr("Name of the tag %1").arg(row.modelData.name)
                        // on Enter and when the field is left
                        onEditingFinished: {
                            const old = row.modelData.name;
                            if (text === old)
                                return;
                            if (!usable || !root.store.rename(old, text))
                                text = old;
                        }
                    }

                    PillButton {
                        id: deleteButton
                        readonly property bool sure: root.deleting === row.modelData.name

                        height: nameField.height
                        tone: sure ? "danger" : "soft"
                        text: sure ? qsTr("Really delete?") : qsTr("Delete")
                        onClicked: {
                            if (sure)
                                root.store.remove(row.modelData.name);
                            else
                                root.deleting = row.modelData.name;
                        }
                    }
                }

                Flow {
                    visible: row.open
                    x: 4
                    width: row.width - 4
                    spacing: 6

                    Repeater {
                        model: root.store.palette

                        AbstractButton {
                            id: swatch
                            required property string modelData

                            width: 32
                            height: 32
                            Accessible.name: modelData
                            onClicked: root.store.recolor(row.modelData.name, modelData)

                            background: Rectangle {
                                radius: width / 2
                                color: "transparent"
                                border.width: 2
                                border.color: row.modelData.color === swatch.modelData || swatch.visualFocus ? Look.text
                                    : swatch.hovered ? Look.border : "transparent"
                            }
                            contentItem: Item {
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 22
                                    height: 22
                                    radius: 11
                                    color: swatch.modelData
                                }
                            }

                            HoverHandler {
                                cursorShape: Qt.PointingHandCursor
                            }
                        }
                    }
                }

                Flow {
                    visible: row.open
                    x: 4
                    width: row.width - 4
                    spacing: 6

                    Repeater {
                        // the first is for no icon
                        model: [""].concat(marks.names)

                        AbstractButton {
                            id: choice
                            required property string modelData
                            readonly property bool chosen: row.modelData.icon === modelData

                            width: 32
                            height: 32
                            Accessible.name: modelData.length > 0 ? modelData : qsTr("No icon")
                            Accessible.checkable: true
                            Accessible.checked: chosen
                            ToolTip.visible: hovered && modelData.length === 0
                            ToolTip.text: qsTr("No icon")
                            onClicked: root.store.setIcon(row.modelData.name, modelData)

                            background: Rectangle {
                                radius: width / 2
                                color: choice.hovered ? Look.surfaceAlt : "transparent"
                                border.width: 2
                                border.color: choice.chosen || choice.visualFocus ? Look.text : "transparent"
                            }
                            contentItem: Item {
                                TagMark {
                                    anchors.centerIn: parent
                                    size: 18
                                    dotSize: 10
                                    color: row.modelData.color
                                    icon: choice.modelData
                                }
                            }

                            HoverHandler {
                                cursorShape: Qt.PointingHandCursor
                            }
                        }
                    }
                }
            }
        }

        PillButton {
            anchors.right: body.right
            text: qsTr("Done")
            onClicked: root.close()
        }
    }
}
