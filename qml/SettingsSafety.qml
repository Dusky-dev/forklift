pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// The malware scan, on the settings page.
SettingsSection {
    id: safety
    title: qsTr("Safety")

    ToggleCard {
        width: safety.width
        title: qsTr("Scan for malware before installing")
        description: qsTr("ClamAV looks through packages, programs and AppImages from the AUR and from projects once they are built or downloaded. You decide what happens when it finds something. It takes up to a minute and about 1.5 GB of memory each time. YARA rules of your own go into %1.").arg("~/.config/Forklift/scan-rules")
        warning: Backend.scannerAvailable || !Backend.scanFiles ? "" : qsTr("ClamAV is not installed, so nothing is scanned.")
        active: Backend.scanFiles
        onToggled: Backend.scanFiles = !Backend.scanFiles
    }

    PillButton {
        visible: Backend.scanFiles && !Backend.scannerAvailable
        tone: "soft"
        text: qsTr("Install ClamAV")
        onClicked: Backend.install("clamav")
    }
}
