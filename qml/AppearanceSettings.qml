import QtCore

Settings {
    category: "appearance"
    property string theme: "classic"
    /// "system", "light" or "dark"
    property string mode: "system"
    property bool translucent: false
    property real backgroundOpacity: 0.85
    /// the title bar of the desktop instead of WindowFrame
    property bool systemTitleBar: false
    /// WindowFrame looks like the title bars of the desktop, not like the theme
    property bool titleBarFollowsSystem: false
}
