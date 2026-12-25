pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

ScrollPage {
    id: root

    inset: Look.pagePadding - 6

    /// which part of the settings is shown
    property string category: "appearance"

    /// Shows the switches for the AUR and Flatpak.
    function revealSources(): void {
        category = "sources";
    }

    onCategoryChanged: contentY = 0

    Heading {
        text: qsTr("Settings")
    }

    Row {
        spacing: 8

        Repeater {
            model: ListModel {
                ListElement { name: "appearance"; label: qsTr("Appearance") }
                ListElement { name: "sources"; label: qsTr("Sources") }
                ListElement { name: "tags"; label: qsTr("Tags") }
                ListElement { name: "safety"; label: qsTr("Safety") }
                ListElement { name: "mirrors"; label: qsTr("Mirrors") }
            }

            Chip {
                required property string name
                required property string label

                text: label
                current: root.category === name
                Accessible.checkable: true
                Accessible.checked: current
                onClicked: root.category = name
            }
        }
    }

    SettingsAppearance {
        visible: root.category === "appearance"
        width: root.width - 2 * Look.pagePadding
    }

    SettingsSources {
        visible: root.category === "sources"
        width: Math.min(root.width - 2 * Look.pagePadding, 914)
    }

    SettingsTags {
        visible: root.category === "tags"
        width: Math.min(root.width - 2 * Look.pagePadding, 914)
    }

    SettingsSafety {
        visible: root.category === "safety"
        width: Math.min(root.width - 2 * Look.pagePadding, 914)
    }

    SettingsMirrors {
        visible: root.category === "mirrors"
        width: Math.min(root.width - 2 * Look.pagePadding, 914)
    }
}
