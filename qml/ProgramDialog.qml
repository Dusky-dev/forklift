pragma ComponentBehavior: Bound
import QtQuick
import CachyOS.PackageInstaller

// Shows the programs of a download and installs the ones that are picked
Sheet {
    id: root

    readonly property BinaryClient client: Backend.binaries
    property list<string> picked

    function show(): void {
        picked = client.review.programs.filter(program => program.preferred).map(program => program.name);
        open();
    }

    firstButton: cancel
    onClosed: root.client.endReview()

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: qsTr("Install to %1").arg(root.client.folder)
        }

        Muted {
            width: body.width
            text: qsTr("%1 from release %2 of %3. Nobody has checked these programs, and they run with all your rights.")
                .arg(root.client.review.file).arg(root.client.review.release).arg(root.client.review.page)
            font.pixelSize: Look.fontBody
            lineHeight: 1.25
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }

        CappedList {
            width: body.width
            spacing: 10

            Repeater {
                model: root.client.review.programs

                Column {
                    id: choice

                    required property binaryChoice modelData

                    width: body.width
                    spacing: 2

                    ReviewCheckBox {
                        width: choice.width
                        text: choice.modelData.name + " · " + choice.modelData.size
                        checked: root.picked.includes(choice.modelData.name)
                        onToggled: root.picked = checked ? root.picked.concat([choice.modelData.name]) : root.picked.filter(name => name !== choice.modelData.name)
                    }

                    PlainText {
                        visible: text.length > 0
                        x: 30
                        width: choice.width - 30
                        text: choice.modelData.warning
                        color: Look.warning
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }

        Repeater {
            model: root.client.review.warnings

            Notice {
                required property string modelData

                width: body.width
                tone: Notice.Warning
                text: modelData
            }
        }

        ScanNotice {
            width: body.width
            scan: root.client.scan
        }

        Row {
            anchors.right: body.right
            spacing: 10

            PillButton {
                id: cancel
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            PillButton {
                enabled: root.picked.length > 0
                tone: root.client.scan.hits.length > 0 ? "danger" : "primary"
                text: qsTr("Install")
                onClicked: {
                    root.client.install(root.picked);
                    root.close();
                }
            }
        }
    }
}
