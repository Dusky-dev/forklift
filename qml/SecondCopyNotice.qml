import QtQuick
import CachyOS.PackageInstaller

Notice {
    visible: Backend.secondCopies.length > 0
    text: qsTr("There is also a copy in your home folder. pacman does not manage it, so it stays as it is:\n%1")
        .arg(Backend.secondCopies.join("\n"))
}
