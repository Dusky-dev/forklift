// SPDX-License-Identifier: GPL-3.0-or-later
#include "kwinconfig.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPalette>
#include <QStandardPaths>

#include <algorithm>  // for minmax
#include <cmath>      // for pow

using namespace Qt::StringLiterals;

namespace {

using Group = QHash<QString, QString>;

/// The groups of these files by their header, such as "[Colors:Header][Inactive]". Of a key in
/// several files, the first wins. QSettings mangles such nested groups.
QHash<QString, Group> read(const QStringList& files) {
    QHash<QString, Group> groups;
    for (const auto& path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            continue;
        }
        QHash<QString, Group> found;
        QString group;
        while (!file.atEnd()) {
            const auto line = QString::fromUtf8(file.readLine()).trimmed();
            if (line.startsWith(u'[')) {
                group = line;
            } else if (const auto equals = line.indexOf(u'='); equals > 0 && !line.startsWith(u'#')) {
                found[group].insert(line.first(equals).trimmed(), line.sliced(equals + 1).trimmed());
            }
        }
        for (const auto& [name, entries] : found.asKeyValueRange()) {
            // the entries that are there already are more important
            entries.insert(groups.value(name));
            groups[name] = entries;
        }
    }
    return groups;
}

/// "r,g,b", "r,g,b,a" or a name; otherwise the fallback.
QColor parseColor(const QString& text, const QColor& fallback = {}) {
    const auto parts = text.split(u',');
    if (parts.size() != 3 && parts.size() != 4) {
        const auto named = QColor::fromString(text);
        return named.isValid() ? named : fallback;
    }
    QList<int> values;
    for (const auto& part : parts) {
        bool ok = false;
        values += part.trimmed().toInt(&ok);
        if (!ok || values.last() < 0 || values.last() > 255) {
            return fallback;
        }
    }
    return {values[0], values[1], values[2], values.value(3, 255)};
}

}  // namespace

namespace kwinconfig {

bool isPlasma() {
    return qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(u':').contains(u"KDE"_s, Qt::CaseInsensitive);
}

QStringList files(const QString& name) {
    const QDir config(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));
    QStringList result{config.filePath(name), config.filePath(u"kdedefaults/"_s + name)};
    result += QStandardPaths::locateAll(QStandardPaths::GenericConfigLocation, name);
    result.removeIf([](const QString& path) { return !QFileInfo(path).isFile(); });
    result.removeDuplicates();
    return result;
}

DecorationConfig decoration(const QStringList& kwinrc) {
    const auto entries = read(kwinrc).value(u"[org.kde.kdecoration2]"_s);
    QString seen;
    const auto known = [&seen](const QString& buttons) {
        QString kept;
        for (const QChar button : buttons) {
            if (u"IAX"_s.contains(button) && !seen.contains(button)) {
                kept += button;
                seen += button;
            }
        }
        return kept;
    };
    DecorationConfig config;
    config.library        = entries.value(u"library"_s, u"org.kde.breeze"_s);
    config.theme          = entries.value(u"theme"_s);
    config.borderSize     = entries.value(u"BorderSize"_s, u"Normal"_s);
    config.borderSizeAuto = entries.value(u"BorderSizeAuto"_s).compare(u"false", Qt::CaseInsensitive) != 0;
    // a button named on both sides is on the left
    config.buttonsLeft  = known(entries.value(u"ButtonsOnLeft"_s));
    config.buttonsRight = known(entries.value(u"ButtonsOnRight"_s, u"IAX"_s));
    return config;
}

DecorationColors colors(const QStringList& kdeglobals, const QPalette& fallback) {
    const auto groups = read(kdeglobals);
    const QColor red(218, 68, 83);  // of Breeze

    // KWin's order: the header colours, those of older schemes, then the ones of windows.
    const auto fromSet = [&](const QString& name) -> DecorationColors {
        const auto active   = groups.value(name);
        const auto inactive = groups.value(name + u"[Inactive]"_s);
        DecorationColors result;
        result.activeBar     = parseColor(active.value(u"BackgroundNormal"_s));
        result.activeText    = parseColor(active.value(u"ForegroundNormal"_s));
        result.inactiveBar   = parseColor(inactive.value(u"BackgroundNormal"_s), result.activeBar);
        result.inactiveText  = parseColor(inactive.value(u"ForegroundNormal"_s), result.activeText);
        result.activeFrame   = result.activeBar;
        result.inactiveFrame = result.inactiveBar;
        result.warning       = parseColor(inactive.value(u"ForegroundNegative"_s), parseColor(active.value(u"ForegroundNegative"_s), red));
        return result;
    };
    const auto complete = [](const DecorationColors& set) { return set.activeBar.isValid() && set.activeText.isValid(); };

    if (const auto header = fromSet(u"[Colors:Header]"_s); complete(header)) {
        return header;
    }
    if (const auto wm = groups.value(u"[WM]"_s); !wm.isEmpty()) {
        DecorationColors result;
        result.activeBar     = parseColor(wm.value(u"activeBackground"_s), fallback.color(QPalette::Active, QPalette::Highlight));
        result.activeText    = parseColor(wm.value(u"activeForeground"_s), fallback.color(QPalette::Active, QPalette::HighlightedText));
        result.inactiveBar   = parseColor(wm.value(u"inactiveBackground"_s), result.activeBar);
        result.inactiveText  = parseColor(wm.value(u"inactiveForeground"_s), result.activeText.darker());
        result.activeFrame   = parseColor(wm.value(u"frame"_s), fallback.color(QPalette::Active, QPalette::Window));
        result.inactiveFrame = parseColor(wm.value(u"inactiveFrame"_s), result.activeFrame);
        result.warning       = parseColor(groups.value(u"[Colors:Window]"_s).value(u"ForegroundNegative"_s), red);
        return result;
    }
    if (const auto window = fromSet(u"[Colors:Window]"_s); complete(window)) {
        return window;
    }
    const auto bar         = fallback.color(QPalette::Active, QPalette::Window);
    const auto inactiveBar = fallback.color(QPalette::Inactive, QPalette::Window);
    return {.activeBar = bar,
        .activeText    = fallback.color(QPalette::Active, QPalette::WindowText),
        .activeFrame   = bar,
        .inactiveBar   = inactiveBar,
        .inactiveText  = fallback.color(QPalette::Inactive, QPalette::WindowText),
        .inactiveFrame = inactiveBar,
        .warning       = red};
}

QColor readable(const QColor& text, const QColor& background) {
    // the contrast ratio of WCAG
    const auto luminance = [](const QColor& color) {
        const auto channel = [](float value) { return value <= 0.03928F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F); };
        return (0.2126F * channel(color.redF())) + (0.7152F * channel(color.greenF())) + (0.0722F * channel(color.blueF()));
    };
    const auto contrast = [&](const QColor& color) {
        const auto [darker, lighter] = std::minmax({luminance(color), luminance(background)});
        return (lighter + 0.05F) / (darker + 0.05F);
    };
    if (contrast(text) >= 3) {
        return text;
    }
    return contrast(Qt::white) > contrast(Qt::black) ? Qt::white : Qt::black;
}

}  // namespace kwinconfig
