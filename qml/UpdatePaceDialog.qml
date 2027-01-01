import QtQuick
import CachyOS.PackageInstaller

// Lets an app that gets updates all the time wait some days between them
Sheet {
    id: root

    property string key
    property string name

    /// `key` is what Backend.pace knows the app by.
    function openFor(key: string, name: string): void {
        root.key = key;
        root.name = name;
        field.load(Backend.pace.days[key] ?? 0);
        open();
    }

    firstButton: cancelButton

    contentItem: Column {
        id: body
        spacing: 14

        Heading {
            width: body.width
            text: qsTr("Updates of %1").arg(root.name)
            elide: Text.ElideRight
        }

        UpdatePaceField {
            id: field
            width: body.width
            onAccepted: saveButton.clicked()
        }

        Row {
            anchors.right: body.right
            spacing: 10

            PillButton {
                id: cancelButton
                tone: "soft"
                text: qsTr("Cancel")
                onClicked: root.close()
            }

            PillButton {
                id: saveButton
                enabled: field.acceptable
                text: qsTr("Save")
                onClicked: {
                    root.close();
                    Backend.pace.setDays(root.key, field.days);
                }
            }
        }
    }
}
