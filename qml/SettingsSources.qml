pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// Where software comes from, on the settings page.
SettingsSection {
    id: sources
    title: qsTr("Sources")

    ToggleCard {
        width: sources.width
        title: qsTr("Arch User Repository (AUR)")
        description: qsTr("Build recipes written by the community. They are not reviewed by CachyOS, are built on your machine and can run any code while doing so, so read the PKGBUILD before installing.")
        warning: Backend.paruAvailable ? "" : qsTr("Building AUR packages needs “paru”, which is not installed. You can still search and review packages.")
        active: Backend.aurEnabled
        onToggled: Backend.aurEnabled = !Backend.aurEnabled
    }

    ToggleCard {
        width: sources.width
        title: qsTr("Flatpak")
        description: qsTr("Sandboxed apps from Flathub and other Flatpak remotes. They are packaged by their developers or the Flathub community, not by CachyOS, and bring their own libraries.")
        warning: Backend.flatpakEnabled && !Backend.flatpak.loading && !Backend.flatpak.available
            ? qsTr("Flatpak is not installed. You can install it from the Flatpak page.") : ""
        active: Backend.flatpakEnabled
        onToggled: Backend.flatpakEnabled = !Backend.flatpakEnabled
    }

    ToggleCard {
        width: sources.width
        title: qsTr("AppImage")
        description: qsTr("Single-file apps that you downloaded yourself. They get a menu entry and an icon. They are not checked or sandboxed, and they are not updated for you.")
        active: Backend.appImagesEnabled
        onToggled: Backend.appImagesEnabled = !Backend.appImagesEnabled
    }

    ToggleCard {
        width: sources.width
        title: qsTr("Git")
        description: qsTr("Apps from the release pages of projects on GitHub, Codeberg and GitLab, and news about their releases. Nobody checks them for you. The sites are asked about the projects you add, a few times a day at most.")
        active: Backend.gitEnabled
        onToggled: Backend.gitEnabled = !Backend.gitEnabled
    }

    ToggleCard {
        width: sources.width
        title: qsTr("Git projects")
        description: qsTr("Clone the source code of projects into your folders, and look there for new commits to pull. Turned off, Forklift leaves those folders alone and no longer lists them. Nothing in them is changed or removed.")
        enabled: Backend.gitEnabled
        opacity: enabled ? 1 : 0.5
        active: Backend.clones.tracking
        onToggled: Backend.clones.tracking = !active
    }

    ToggleCard {
        width: sources.width
        title: qsTr("Python packages (experimental)")
        description: qsTr("Shows what pip, pipx and uv installed, where each package came from and whether anything still needs it. You can remove and update packages, and install apps with uv. The package index is asked for new versions of them, once an hour at most.")
        active: Backend.pythonEnabled
        onToggled: Backend.pythonEnabled = !Backend.pythonEnabled
    }

    ToggleCard {
        width: sources.width
        title: qsTr("More screenshots")
        description: qsTr("For apps that come without screenshots, show those from Flathub or from the project's page. Forklift downloads Flathub's list of apps once a week, and the pictures when you open an app.")
        active: Backend.moreScreenshots
        onToggled: Backend.moreScreenshots = !Backend.moreScreenshots
    }
}
