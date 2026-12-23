// SPDX-License-Identifier: GPL-3.0-or-later
#include "recipe.hpp"
#include "pkgscan.hpp"

#include <QRegularExpression>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace recipe {

Outline parse(QStringView srcinfo) {
    Outline outline{.names = {}, .version = pkgscan::srcinfoVersion(srcinfo), .claims = {}, .depends = {}, .fits = false};
    for (const auto line : srcinfo.tokenize(u'\n')) {
        const auto separator = line.indexOf(u" = ");
        if (separator < 0) {
            continue;
        }
        auto key         = line.first(separator).trimmed();
        const auto value = line.sliced(separator + 3).trimmed().toString();
        if (value.isEmpty()) {
            continue;
        }
        if (key.endsWith("_x86_64"_L1)) {
            key.chop(7);
        }
        if (key == "pkgname"_L1) {
            outline.names << value;
            outline.claims << value;
        } else if (key == "arch"_L1) {
            outline.fits = outline.fits || value == "any"_L1 || value == "x86_64"_L1;
        } else if (key == "provides"_L1 || key == "replaces"_L1) {
            static const QRegularExpression version(u"[<>=].*$"_s);
            outline.claims << QString(value).remove(version);
        } else if (key == "depends"_L1 || key == "makedepends"_L1 || key == "checkdepends"_L1) {
            outline.depends << value;
        }
    }
    outline.claims.removeDuplicates();
    outline.depends.removeDuplicates();
    // packages made together may need each other
    outline.depends.removeIf([&outline](const QString& depend) {
        static const QRegularExpression version(u"[<>=].*$"_s);
        return outline.names.contains(QString(depend).remove(version));
    });
    return outline;
}

QStringList find(QByteArrayView tree) {
    QStringList paths;
    for (const auto& entry : tree.toByteArray().split('\0')) {
        const auto path = QString::fromUtf8(entry);
        const bool shown = std::ranges::all_of(path, [](QChar c) { return c.isPrint() && c != QChar::ReplacementCharacter; });
        if (shown && (path == "PKGBUILD"_L1 || path.endsWith("/PKGBUILD"_L1))) {
            paths << path;
        }
    }
    std::ranges::stable_sort(paths, {}, [](const QString& path) { return path.count(u'/'); });
    return paths.first(std::min(paths.size(), MAX_RECIPES));
}

bool buildsNewest(QStringView pkgbuild) {
    static const QRegularExpression name(u"^\\s*pkg(?:name|base)=\\(?[\"']?[^\"'\\s)]*-git[\"')\\s]*$"_s, QRegularExpression::MultilineOption);
    return name.matchView(pkgbuild).hasMatch();
}

}  // namespace recipe
