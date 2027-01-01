import QtQuick
import CachyOS.PackageInstaller

// What counts as an update of one app
Sheet {
    id: root

    readonly property AppImageClient client: Backend.appImages
    property appImageItem app

    function openFor(item: appImageItem): void {
        app = item;
        open();
    }

    firstButton: optionsCancel
    onAboutToShow: {
        wantsPreReleases.checked = root.app.preReleases;
        filterField.text = root.app.filter;
        pace.load(Backend.pace.days["appimage:" + root.app.id] ?? 0);
    }

    contentItem: Column {
        id: optionsBody
        spacing: 14

        CopyLine {
            width: optionsBody.width
            text: qsTr("Updates of %1").arg(root.app.name)
            font.pixelSize: Look.fontHeading
            font.weight: Font.Bold
        }

        CopyLine {
            width: optionsBody.width
            text: qsTr("Newer releases come from %1.").arg(root.app.source)
            font.pixelSize: Look.fontBody
            elide: Text.ElideMiddle
            muted: true
        }

        OptionRow {
            id: wantsPreReleases
            visible: root.app.offersPreReleases
            width: optionsBody.width
            text: qsTr("Include pre-releases")
        }

        UpdatePaceField {
            id: pace
            width: optionsBody.width
            onAccepted: optionsSave.clicked()
        }

        Column {
            width: optionsBody.width
            spacing: 6

            PlainText {
                width: parent.width
                text: qsTr("Which file to take")
            }

            TextInputField {
                id: filterField
                width: parent.width
                placeholderText: "*-x86_64.AppImage"
                Accessible.name: qsTr("Pattern for the name of the file to take")
                onAccepted: optionsSave.clicked()
            }

            CopyText {
                width: parent.width
                text: qsTr("Only needed when a project renames its files or publishes several kinds. “*” stands for any text. Leave it empty to stay with the kind of file that is installed.")
                muted: true
            }
        }

        Row {
            id: skipping

            // what is on offer can be skipped, what was skipped can be offered again
            readonly property bool offered: root.app.update.length > 0
            readonly property string release: offered ? root.app.update : root.app.skipped

            visible: release.length > 0
            width: optionsBody.width
            spacing: 10

            CopyLine {
                anchors.verticalCenter: parent.verticalCenter
                width: skipping.width - skipButton.width - 10
                text: skipping.offered ? qsTr("Release %1 is available.").arg(skipping.release)
                    : qsTr("Release %1 is skipped.").arg(skipping.release)
                elide: Text.ElideMiddle
            }

            PillButton {
                id: skipButton
                size: "small"
                tone: "soft"
                text: skipping.offered ? qsTr("Skip this release") : qsTr("Offer it again")
                onClicked: {
                    root.close();
                    root.client.skipRelease(root.app.id, skipping.offered ? skipping.release : "");
                }
            }
        }

        Row {
            anchors.right: optionsBody.right
            spacing: 10

            PillButton {
                id: optionsCancel
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            PillButton {
                id: optionsSave
                enabled: pace.acceptable
                text: qsTr("Save")
                onClicked: {
                    root.close();
                    Backend.pace.setDays("appimage:" + root.app.id, pace.days);
                    root.client.setUpdateOptions(root.app.id, wantsPreReleases.checked, filterField.text);
                }
            }
        }
    }
}
