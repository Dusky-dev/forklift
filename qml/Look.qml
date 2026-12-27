pragma Singleton
import QtQuick
import CachyOS.PackageInstaller

QtObject {
    id: look

    readonly property AppearanceSettings settings: AppearanceSettings {}

    readonly property Binding scheme: Binding {
        target: Application.styleHints
        property: "colorScheme"
        value: look.settings.mode === "light" ? Qt.ColorScheme.Light
            : look.settings.mode === "dark" ? Qt.ColorScheme.Dark : Qt.ColorScheme.Unknown
    }

    // The setting decides; asking Qt to switch the scheme is not honoured on every desktop.
    readonly property bool dark: settings.mode === "dark"
        || (settings.mode !== "light" && Application.styleHints.colorScheme !== Qt.ColorScheme.Light)

    property themeCatalog catalog
    readonly property themeEntry theme: catalog.find(settings.theme)

    // Window.color requests an alpha buffer before the native window is created.
    // Keep that choice fixed even when the setting changes during this session.
    property bool translucentAtStartup: false
    // A window cannot switch between its own title bar and the desktop's while it is open.
    property bool ownTitleBar: false
    Component.onCompleted: {
        translucentAtStartup = settings.translucent
        ownTitleBar = !settings.systemTitleBar
        reloadThemes()
    }

    readonly property int minimumOpacity: 30
    readonly property int opacityPercent: Math.max(minimumOpacity, Math.min(100, Math.round(settings.backgroundOpacity * 100)))
    readonly property color windowClear: translucentAtStartup || roundsWindow ? "transparent" : window
    readonly property real backgroundOpacity: translucentAtStartup && settings.translucent ? opacityPercent / 100 : 1
    // Rounded corners need an alpha buffer. X11 offers one without a compositor to blend it,
    // which would leave the corners black.
    readonly property bool roundsWindow: ownTitleBar && Qt.platform.pluginName.startsWith("wayland")
    /// the corner radius of Breeze, unless WindowFrame shows another decoration
    property real decorationRadius: 5
    readonly property real windowRadius: roundsWindow ? decorationRadius : 0
    readonly property real cardOpacity: (1 + backgroundOpacity) / 2

    readonly property SystemPalette systemPalette: SystemPalette {
        onPaletteChanged: look.catalog.refreshSystem()
    }

    function reloadThemes(): void { catalog.reload(settings.theme) }

    function themeText(id: string, field: string, fallback: string): string {
        const key = "theme." + id + "." + field
        const text = qsTrId(key)
        return text.length && text !== key ? text : fallback
    }

    function themeName(entry: themeEntry): string {
        const id = entry.themeId
        const name = entry.name()
        return entry.isCustom() ? name : themeText(id, "name", name)
    }

    function themeHint(entry: themeEntry): string {
        const id = entry.themeId
        const author = entry.author()
        const hint = author.length ? qsTr("Community palette by %1").arg(author) : entry.hint()
        if (entry.isCustom())
            return hint.length ? qsTr("Custom theme · %1").arg(hint) : qsTr("Custom theme")
        return author.length ? hint : themeText(id, "hint", hint)
    }

    readonly property color window: theme.color(dark, "window")
    readonly property color sidebar: theme.color(dark, "sidebar")
    readonly property color surface: theme.color(dark, "surface")
    readonly property color surfaceHover: theme.color(dark, "surfaceHover")
    readonly property color surfaceAlt: theme.color(dark, "surfaceAlt")
    readonly property color border: theme.color(dark, "border")
    readonly property color text: theme.color(dark, "text")
    readonly property color textMuted: theme.color(dark, "textMuted")
    readonly property color accent: theme.color(dark, "accent")
    readonly property color accentHover: theme.color(dark, "accentHover")
    readonly property color accentSoft: theme.color(dark, "accentSoft")
    readonly property color accentInk: theme.color(dark, "onAccent")
    readonly property color danger: theme.color(dark, "danger")
    readonly property color dangerSoft: theme.color(dark, "dangerSoft")
    readonly property color warning: theme.color(dark, "warning")
    readonly property color warningSoft: theme.color(dark, "warningSoft")
    // no theme has a green of its own, and the accent can be any color
    readonly property color good: dark ? "#7bd88f" : "#1a7f37"
    readonly property color arch: theme.color(dark, "arch")
    readonly property color archSoft: theme.color(dark, "archSoft")
    readonly property color scrim: theme.scrim()

    readonly property color heroText: theme.banner("text")
    readonly property color heroSub: theme.banner("sub")
    readonly property color heroButton: theme.banner("button")
    readonly property color heroButtonHover: theme.banner("buttonHover")
    readonly property color heroInk: theme.banner("ink")
    readonly property url heroImage: theme.heroImage

    readonly property int radius: 14
    readonly property int radiusSmall: 8
    readonly property int radiusLarge: radius + 4
    readonly property int pagePadding: 28
    /// room kept free for a vertical scroll bar
    readonly property int gutter: 12
    readonly property int textMaxWidth: 820
    readonly property int selectionBarHeight: 62
    readonly property int selectionBarMargin: 18
    /// what the bars at the bottom of the window cover, set by the window; 0 without one
    property int barSpace: 0
    /// clearance kept at the bottom of scrollable views while a bar is shown
    readonly property int barInset: barSpace > 0 ? barSpace + 12 : 0

    readonly property int fontCaption: 11
    readonly property int fontSmall: 12
    readonly property int fontLabel: 13
    readonly property int fontBody: 14
    readonly property int fontLead: 15
    readonly property int fontTitle: 16
    readonly property int fontSubheading: fontHeading - 2
    readonly property int fontHeading: 22
    readonly property int fontHero: 30

    /// The corner radius of a window with this Window.visibility.
    function cornerRadius(visibility: int): real {
        return visibility === Window.Windowed ? windowRadius : 0;
    }

    /// What a selection is shown in: danger when it removes the item, accent when it installs it.
    function selectionInk(forRemoval: bool): color {
        return forRemoval ? danger : accent;
    }

    /// Colour of a pkgscan finding: "danger", "warning" or a note.
    function severityColor(severity: string, soft: bool): color {
        return severity === "danger" ? (soft ? dangerSoft : danger)
            : severity === "warning" ? (soft ? warningSoft : warning)
            : (soft ? archSoft : arch)
    }

    /// the tint of a run of changed lines, by its kind in git::DiffRun
    function diffColor(kind: string): color {
        return kind === "added" ? accentSoft : kind === "removed" ? dangerSoft : kind === "file" ? archSoft : surfaceAlt
    }

    function severityLabel(severity: string): string {
        return severity === "danger" ? qsTr("Dangerous") : severity === "warning" ? qsTr("Check") : qsTr("Note")
    }

    function formatSize(bytes: real): string {
        return Qt.locale().formattedDataSize(bytes, 1, Locale.DataSizeIecFormat)
    }

    /// The day of it.
    function formatDay(seconds: real): string {
        return new Date(seconds * 1000).toLocaleDateString(Qt.locale(), Locale.ShortFormat)
    }

    /// A moment in seconds since the epoch, with the day in words when it was not long ago.
    function formatMoment(seconds: real): string {
        const date = new Date(seconds * 1000);
        const midnight = day => new Date(day.getFullYear(), day.getMonth(), day.getDate()).getTime();
        // rounded, as a day can have 23 or 25 hours
        const days = Math.round((midnight(new Date()) - midnight(date)) / 86400000);
        const time = date.toLocaleTimeString(Qt.locale(), Locale.ShortFormat);
        return days === 0 ? qsTr("Today, %1").arg(time) : days === 1 ? qsTr("Yesterday, %1").arg(time)
            : qsTr("%1, %2").arg(date.toLocaleDateString(Qt.locale(), Locale.ShortFormat)).arg(time);
    }
}
