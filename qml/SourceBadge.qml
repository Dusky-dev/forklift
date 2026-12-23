import QtQuick

// Where a package comes from: "cachyos", "arch", "aur", "flatpak", "appimage", "package" (a file of a project), "source" (built from one), "program" (a plain file of one), "clone" (a folder with the source code of one) or "local".
Pill {
    required property string source

    text: {
        switch (source) {
        case "cachyos": return qsTr("CachyOS");
        case "arch": return qsTr("Arch");
        case "aur": return qsTr("AUR");
        case "flatpak": return qsTr("Flatpak");
        case "appimage": return qsTr("AppImage");
        case "package": return qsTr("Arch package");
        case "source": return qsTr("Built from source");
        case "program": return qsTr("Program");
        case "clone": return qsTr("Clone");
        case "local": return qsTr("Local");
        }
        return source;
    }
    ink: source === "cachyos" ? Look.accent : source === "aur" ? Look.warning
        : source === "arch" || source === "flatpak" ? Look.arch : Look.textMuted
    color: source === "cachyos" ? Look.accentSoft : source === "aur" ? Look.warningSoft
        : source === "arch" || source === "flatpak" ? Look.archSoft : Look.surfaceAlt
}
