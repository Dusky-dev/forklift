import QtQuick

// Where a package comes from: "cachyos", "arch", "chaotic-aur", "aur", "flatpak", "appimage", "package" (a file of a project), "source" (built from one), "program" (a plain file of one), "clone" (a folder with the source code of one), "project" (the Python environment of one), one of the origins of PythonPackage or "local".
Pill {
    required property string source

    text: {
        switch (source) {
        case "cachyos": return qsTr("CachyOS");
        case "arch": return qsTr("Arch");
        case "chaotic-aur": return qsTr("Chaotic-AUR");
        case "aur": return qsTr("AUR");
        case "flatpak": return qsTr("Flatpak");
        case "appimage": return qsTr("AppImage");
        case "package": return qsTr("Arch package");
        case "source": return qsTr("Built from source");
        case "program": return qsTr("Program");
        case "clone": return qsTr("Clone");
        case "project": return qsTr("Project");
        case "local": return qsTr("Local");
        case "pip": return "pip";
        case "pipx": return "pipx";
        case "uv": return "uv";
        case "git": return qsTr("Git link");
        case "folder": return qsTr("Local folder");
        case "file": return qsTr("Package file");
        case "sudo": return qsTr("pip with sudo");
        case "other": return qsTr("Unknown");
        }
        return source;
    }
    ink: source === "cachyos" ? Look.accent : source === "aur" ? Look.warning
        : source === "chaotic-aur" ? Look.danger
        : source === "arch" || source === "flatpak" ? Look.arch : Look.textMuted
    color: source === "cachyos" ? Look.accentSoft : source === "aur" ? Look.warningSoft
        : source === "chaotic-aur" ? Look.dangerSoft
        : source === "arch" || source === "flatpak" ? Look.archSoft : Look.surfaceAlt
}
