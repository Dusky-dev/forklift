pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// What a project wrote about the releases that are not installed yet
Sheet {
    id: root

    readonly property ProjectNotes notes: Backend.notes
    property string name

    function openFor(title: string, page: string, installed: string, newest: string, keep: bool): void {
        name = title;
        notes.show(page, installed, newest, keep);
        flick.contentY = 0;
        open();
    }

    maxWidth: 680
    firstButton: closeButton

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: qsTr("What’s new in %1").arg(root.name)
            elide: Text.ElideRight
        }

        Muted {
            width: body.width
            text: root.notes.shown.page
            elide: Text.ElideRight
        }

        Row {
            visible: root.notes.shown.loading
            spacing: 10

            BusyIndicator {
                width: 22
                height: 22
                running: root.notes.shown.loading
            }

            Muted {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("Fetching the release notes…")
            }
        }

        PlainText {
            visible: text.length > 0
            width: body.width
            text: root.notes.shown.error
            color: Look.danger
            wrapMode: Text.WordWrap
        }

        Flickable {
            id: flick
            visible: root.notes.shown.releases.length > 0
            width: body.width
            height: Math.min(releases.height, Math.max(160, (Overlay.overlay?.height ?? 600) - 320))
            contentHeight: releases.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {}

            WheelScroll {}

            Column {
                id: releases
                width: flick.width - 14
                spacing: 18

                Repeater {
                    model: root.notes.shown.releases

                    Column {
                        id: release

                        required property releaseNote modelData

                        width: releases.width
                        spacing: 6

                        PlainText {
                            width: release.width
                            text: [release.modelData.tag, release.modelData.date].filter(part => part.length > 0).join(" · ")
                            font.pixelSize: Look.fontLead
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }

                        Muted {
                            visible: release.modelData.text.length === 0
                            width: release.width
                            text: qsTr("The project wrote no notes for this release.")
                        }

                        Text {
                            visible: release.modelData.text.length > 0
                            width: release.width
                            // the notes are from the internet: html() leaves nothing in that loads
                            textFormat: Text.RichText
                            text: root.notes.html(release.modelData.text, Look.accent)
                            color: Look.text
                            font.pixelSize: Look.fontBody
                            wrapMode: Text.Wrap
                            onLinkActivated: link => Qt.openUrlExternally(link)

                            HoverHandler {
                                enabled: parent.hoveredLink.length > 0
                                cursorShape: Qt.PointingHandCursor
                            }
                        }
                    }
                }

                Muted {
                    visible: root.notes.shown.more
                    width: releases.width
                    text: qsTr("Older releases are on the release page.")
                }
            }
        }

        Muted {
            visible: !root.notes.shown.loading && root.notes.shown.error.length === 0 && root.notes.shown.releases.length === 0
            width: body.width
            text: qsTr("There are no notes to show. The release page may say more.")
            wrapMode: Text.WordWrap
        }

        Row {
            anchors.right: body.right
            spacing: 10

            PillButton {
                tone: "soft"
                text: qsTr("Open release page")
                onClicked: Qt.openUrlExternally(root.notes.shown.address)
            }

            PillButton {
                id: closeButton
                text: qsTr("Close")
                onClicked: root.close()
            }
        }
    }
}
