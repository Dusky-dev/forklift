// SPDX-License-Identifier: GPL-3.0-or-later
#include "localapps.hpp"
#include "appimagedesktop.hpp"
#include "catalog.hpp"
#include "launcher.hpp"

#include <AppStreamQt/component.h>
#include <AppStreamQt/developer.h>
#include <AppStreamQt/metadata.h>

#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QRegularExpression>

#include <array>
#include <limits>
#include <optional>

using namespace Qt::StringLiterals;

namespace {

using Entry = QHash<QString, QString>;

Entry readEntry(const QString& path) {
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > appimage::MAX_ENTRY_BYTES) {
        return {};
    }
    return appimage::mainGroup(QString::fromUtf8(file.readAll()));
}

/// The value of `key` in the user's language, if the entry has it.
QString localized(const Entry& entry, const QString& key) {
    const auto locale = QLocale().name();  // "de_DE"
    for (const auto& name : {locale, locale.section(u'_', 0, 0)}) {
        if (const auto text = entry.value(key + u'[' + name + u']'); !text.isEmpty()) {
            return text;
        }
    }
    return entry.value(key);
}

/// Whether something called `name` is what `package` is about: "code" is not what "gcc" is
/// about, "hydra" is what "hydra-launcher-bin" is about.
bool isAbout(const QString& package, const QString& name) {
    static const QRegularExpression separators(u"[\\s_]+"_s);
    const auto key = name.trimmed().toLower().replace(separators, u"-"_s);
    const auto own = package.toLower();
    return !key.isEmpty() && (own == key || own.startsWith(key + u'-'));
}

/// "org.kde.kate" and "kate" both name kate.
bool isIdAbout(const QString& package, const QString& id) {
    return isAbout(package, id) || isAbout(package, id.section(u'.', -1));
}

std::optional<AppStream::Component> readMetainfo(const QString& path) {
    AppStream::Metadata metadata;
    if (metadata.parseFile(path, AppStream::Metadata::FormatKindXml) != AppStream::Metadata::MetadataErrorNoError) {
        return std::nullopt;
    }
    const auto component = metadata.component();
    switch (component.kind()) {
    case AppStream::Component::KindDesktopApp:
    case AppStream::Component::KindConsoleApp:
    case AppStream::Component::KindWebApp:
        return component;
    default:
        return std::nullopt;
    }
}

/// The metainfo of the package's app. A suite has several, and then only one that is named
/// like the package will do.
std::optional<AppStream::Component> metainfoOf(const QString& package, const QStringList& files) {
    std::optional<AppStream::Component> only;
    int count = 0;
    for (const auto& path : files) {
        if (!path.endsWith(".xml"_L1) || !(path.contains("/share/metainfo/"_L1) || path.contains("/share/appdata/"_L1))) {
            continue;
        }
        auto component = readMetainfo(path);
        if (!component) {
            continue;
        }
        auto id = component->id();
        if (id.endsWith(".desktop"_L1)) {
            id.chop(8);
        }
        if (isIdAbout(package, id)) {
            return component;
        }
        ++count;
        only = std::move(component);
    }
    return count == 1 ? only : std::nullopt;
}

/// An "Icon=" that is no path should have no extension, but some do.
QString iconStem(const QString& icon) {
    const auto name = icon.section(u'/', -1);
    for (const auto extension : {".png"_L1, ".svg"_L1, ".svgz"_L1, ".xpm"_L1}) {
        if (name.endsWith(extension)) {
            return name.chopped(extension.size());
        }
    }
    return name;
}

/// The largest image called `stem` in the package. The icon theme misses those in a folder
/// that hicolor's index does not list, like 1024x1024.
QString ownImage(const QStringList& files, const QString& stem) {
    static const QRegularExpression size(u"/(\\d+)x\\d+(?:@(\\d))?/"_s);
    QString best;
    int bestRank = -1;
    for (const auto& path : files) {
        if (!path.contains("/share/icons/"_L1) && !path.contains("/share/pixmaps/"_L1)) {
            continue;
        }
        const auto file = path.section(u'/', -1);
        if (stem.isEmpty() || !file.startsWith(stem) || iconStem(file) != stem || file == stem) {
            continue;
        }
        const auto match = size.match(path);
        const int rank   = path.endsWith(".svg"_L1) || path.endsWith(".svgz"_L1) ? std::numeric_limits<int>::max()
              : match.hasMatch() ? match.capturedView(1).toInt() * qMax(1, match.capturedView(2).toInt())
                                 : 0;
        if (rank > bestRank) {
            best     = path;
            bestRank = rank;
        }
    }
    return best;
}

}  // namespace

namespace localapps {

App read(const QString& package, const QStringList& files) {
    App app;
    const auto path  = launcher::menuEntry(files, package);
    const auto entry = readEntry(path);
    if (!entry.isEmpty()) {
        const auto icon = entry.value(u"Icon"_s);
        app.icon        = {.name = icon, .file = ownImage(files, iconStem(icon))};
    }

    auto& details = app.details;
    if (const auto component = metainfoOf(package, files)) {
        details.isApp           = component->kind() != AppStream::Component::KindConsoleApp;
        details.title           = component->name();
        details.summary         = component->summary();
        details.longDescription = component->description();
        details.developer       = component->developer().name();
        details.url             = component->url(AppStream::Component::UrlKindHomepage).toString();
        details.categories      = component->categories();
        details.screenshots     = catalog::screenshotUrls(*component);
        details.appId           = component->id();
    }

    const auto name = localized(entry, u"Name"_s);
    // Avahi's only menu entry is a browser for SSH servers: that is not what the package is
    if (name.isEmpty()
        || (!isIdAbout(package, QFileInfo(path).completeBaseName()) && !isAbout(package, entry.value(u"Name"_s)))) {
        return app;
    }
    details.isApp = true;
    if (details.appId.isEmpty()) {
        details.appId = QFileInfo(path).completeBaseName();
    }
    if (details.title.isEmpty()) {
        details.title = name;
    }
    const auto comment = localized(entry, u"Comment"_s);
    if (details.summary.isEmpty()) {
        details.summary = comment;
    }
    if (details.longDescription.isEmpty()) {
        details.longDescription = comment.toHtmlEscaped();
    }
    if (details.categories.isEmpty()) {
        details.categories = entry.value(u"Categories"_s).split(u';', Qt::SkipEmptyParts);
    }
    return app;
}

void complete(Package& package, const Package& details) {
    package.isApp = package.isApp || details.isApp;
    // both start out as what pacman knows
    if (package.title == package.name && !details.title.isEmpty()) {
        package.title = details.title;
    }
    if (package.summary.isEmpty()) {
        package.summary = details.summary;
    }
    // a comment often repeats what the package says
    if (package.longDescription.isEmpty() && details.longDescription != package.summary.toHtmlEscaped()) {
        package.longDescription = details.longDescription;
    }
    if (package.developer.isEmpty()) {
        package.developer = details.developer;
    }
    if (package.url.isEmpty()) {
        package.url = details.url;
    }
    if (package.categories.isEmpty()) {
        package.categories = details.categories;
    }
    if (package.screenshots.isEmpty()) {
        package.screenshots = details.screenshots;
    }
    if (package.appId.isEmpty()) {
        package.appId = details.appId;
    }
}

QString imageOf(const Icon& icon, const QHash<QString, QString>& theme) {
    if (icon.name.startsWith(u'/') && QFileInfo(icon.name).isFile()) {
        return icon.name;
    }
    // the theme first, for the look the user chose; its names may have dots, like "org.kde.kate"
    for (const auto& name : {icon.name, iconStem(icon.name)}) {
        if (const auto found = theme.constFind(name); found != theme.cend()) {
            return *found;
        }
    }
    return icon.file;
}

}  // namespace localapps
