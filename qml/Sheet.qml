import QtQuick
import QtQuick.Controls.Basic
import CachyOS.PackageInstaller

// A dialog that asks something about one thing
Dialog {
    // the button that gets the keyboard when the sheet opens: the one that changes nothing
    required property Item firstButton

    focus: true
    closePolicy: Popup.CloseOnEscape
    maxWidth: 560
    onOpened: firstButton.forceActiveFocus(Qt.TabFocusReason)
}
