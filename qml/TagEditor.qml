pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Renames, recolours and deletes one tag, and gives it an icon. Every change is saved at once.
Dialog {
    id: root

    readonly property TagStore store: Backend.tags
    /// the tag that is edited
    property string tagName
    /// its colour and icon; the last known ones once it is gone, while the dialog closes
    property appTag tag
    /// a second click deletes it
    property bool sure

    signal renamed(name: string)

    maxWidth: 440

    function edit(name: string): void {
        tagName = name;
        sure = false;
        read();
        nameField.text = name;
        open();
    }

    function read(): void {
        const found = store.tags.find(tag => tag.name === tagName);
        if (found !== undefined)
            tag = found;
        else
            close();
    }

    // on Enter, when the field is left and on Done
    function rename(): void {
        const name = nameField.text;
        const old = tagName;
        if (name === old)
            return;
        if (!store.isFree(name, old)) {
            nameField.text = old;
            return;
        }
        // before the store says it has changed, so that the old name is not taken for deleted
        tagName = name;
        if (store.rename(old, name)) {
            renamed(name);
        } else {
            tagName = old;
            nameField.text = old;
        }
        read();
    }

    Connections {
        target: root.store
        enabled: root.visible
        function onChanged(): void {
            root.read();
        }
    }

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
            text: qsTr("Edit tag")
        }

        Notice {
            width: body.width
            tone: Notice.Danger
            text: root.store.error
        }

        TextInputField {
            id: nameField
            width: body.width
            focus: true
            maximumLength: 40
            color: root.store.isFree(text, root.tagName) ? Look.text : Look.danger
            Accessible.name: qsTr("Name of the tag %1").arg(root.tagName)
            onEditingFinished: root.rename()
        }

        Flow {
            width: body.width
            spacing: 6

            Repeater {
                model: root.store.palette

                AbstractButton {
                    id: swatch
                    required property string modelData

                    width: 32
                    height: 32
                    Accessible.name: modelData
                    onClicked: root.store.recolor(root.tag.name, modelData)

                    background: Rectangle {
                        radius: width / 2
                        color: "transparent"
                        border.width: 2
                        border.color: root.tag.color === swatch.modelData || swatch.visualFocus ? Look.text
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
            width: body.width
            spacing: 6

            Repeater {
                // the first is for no icon
                model: [""].concat(marks.names)

                AbstractButton {
                    id: choice
                    required property string modelData
                    readonly property bool chosen: root.tag.icon === modelData

                    width: 32
                    height: 32
                    Accessible.name: modelData.length > 0 ? modelData : qsTr("No icon")
                    Accessible.checkable: true
                    Accessible.checked: chosen
                    ToolTip.visible: hovered && modelData.length === 0
                    ToolTip.text: qsTr("No icon")
                    onClicked: root.store.setIcon(root.tag.name, modelData)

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
                            color: root.tag.color
                            icon: choice.modelData
                        }
                    }

                    HoverHandler {
                        cursorShape: Qt.PointingHandCursor
                    }
                }
            }
        }

        Item {
            width: body.width
            height: done.height

            PillButton {
                tone: root.sure ? "danger" : "soft"
                text: root.sure ? qsTr("Really delete?") : qsTr("Delete")
                onClicked: {
                    if (root.sure)
                        root.store.remove(root.tagName);
                    else
                        root.sure = true;
                }
            }

            PillButton {
                id: done
                anchors.right: parent.right
                text: qsTr("Done")
                onClicked: {
                    root.rename();
                    root.close();
                }
            }
        }
    }
}
