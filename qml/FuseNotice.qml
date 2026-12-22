import QtQuick
import CachyOS.PackageInstaller

// Most AppImages cannot start without libfuse 2
Notice {
    tone: Notice.Warning
    text: Backend.appImages.fuseAvailable ? "" : qsTr("Many AppImages need the “fuse2” package to start, and it is not installed.")

    PillButton {
        size: "small"
        tone: "soft"
        text: qsTr("Install fuse2")
        onClicked: Backend.install("fuse2")
    }
}
