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

    ToggleCard {
        readonly property InstalledScan scan: Backend.installedScan

        visible: Backend.scanFiles
        width: safety.width
        title: qsTr("Check installed apps again every week")
        description: qsTr("New malware is often recognised only days after it came out. So once a week, while Forklift is open, ClamAV looks through the apps from the AUR, projects and AppImages again with its newest signatures. That takes some minutes and about 1.5 GB of memory. What it finds is shown here, on Discover and on Updates, and nothing is removed.")
            + (scan.last > 0 ? " " + qsTr("Last check: %1.").arg(Look.formatMoment(scan.last)) : "")
        warning: scan.problem
        active: scan.automatic
        onToggled: scan.automatic = !scan.automatic
    }

    Row {
        visible: Backend.scanFiles && Backend.scannerAvailable
        spacing: 10

        PillButton {
            tone: "soft"
            text: Backend.installedScan.running ? qsTr("Stop checking") : qsTr("Check installed apps now")
            onClicked: Backend.installedScan.running ? Backend.installedScan.stop() : Backend.scanInstalled()
        }

        Muted {
            anchors.verticalCenter: parent.verticalCenter
            visible: text.length > 0
            text: Backend.installedScan.running ? qsTr("Checking the installed apps…")
                : Backend.installedScan.last > 0 && Backend.installedScan.findings.length === 0 && Backend.installedScan.problem.length === 0 ? qsTr("No known malware was found.")
                : Backend.installedScan.findings.length > 0 ? qsTr("Something was recognised in %n app(s), see Updates.", "", Backend.installedScan.findings.length) : ""
        }
    }

    ToggleCard {
        visible: Backend.pythonEnabled
        width: safety.width
        title: qsTr("Look up Python packages in the public list of malware")
        description: qsTr("Anyone can publish on PyPI, and malicious packages are reported to a public list, osv.dev. For this, Forklift sends the names and versions of your Python packages, those in your projects too, and of their updates to osv.dev, a service run by Google. It asks when something changes and every 6 hours. Packages from folders, links or git are left out. You decide what happens when something is reported.")
        warning: Backend.python.checks.failed ? qsTr("The list could not be reached the last time.") : ""
        active: Backend.python.checks.enabled
        onToggled: Backend.python.checks.enabled = !Backend.python.checks.enabled
    }
}
