// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

/// Programs in the folders of the system that no package owns, and what deleting one would mean.
/// Only looks; forklift-helper deletes, after checks of its own.
namespace strays {

/// Files that are read because they name programs that something starts.
struct Place {
    QString folder;
    bool deep = false;  ///< with the folders in it
};
QList<Place> places();

struct Facts {
    QString target;          ///< what it leads to when it is a link
    bool rootRights = false; ///< it runs as its owner, root, whoever starts it
    QStringList usedBy;      ///< files that name it, and links to it

    bool operator==(const Facts&) const = default;
};

/// Reads the small files in `places`, and the links next to it in `linkFolders`.
Facts inspect(const QString& path, const QList<Place>& places, const QStringList& linkFolders);

}  // namespace strays
