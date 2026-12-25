// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "alpmdb.hpp"

#include <QHash>
#include <QString>
#include <QStringList>

/// What an installed app says about itself in its own files, for packages the AppStream catalog
/// does not know: most of the AUR, and what was built from a project.
namespace localapps {

/// The icon of a menu entry.
struct Icon {
    QString name;  ///< as in "Icon=": a name for the icon theme, or a path
    QString file;  ///< the best image of that name in the package itself, empty when it has none
};

struct App {
    /// Only what the app's files tell; `name` stays empty. Without a title, the menu entry
    /// is that of a side program and says nothing about the package.
    Package details;
    Icon icon;
};

/// Reads the menu entry and the metainfo among the `files` of `package`. Not for the GUI thread.
App read(const QString& package, const QStringList& files);

/// Fills in what `package` lacks and leaves the rest as it is.
void complete(Package& package, const Package& details);

/// The image to show for `icon`; `theme` is from icontheme::appIcons(). Empty when there is none.
QString imageOf(const Icon& icon, const QHash<QString, QString>& theme);

}  // namespace localapps
