// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <expected>

/// Makes an Arch package around programs that a project releases as plain files, so that pacman
/// installs them to /usr/bin, knows whose they are and removes them. There is no install script
/// and nothing else in it. Nothing is run or installed here.
namespace wrapper {

struct Program {
    QString name;  ///< in /usr/bin
    QString file;  ///< where it is now
};

struct Package {
    QString name;
    QString version;
    QString description;
    QString url;
    QList<Program> programs;
};

/// What the package with `program` is called. The ending keeps it apart from a package of the
/// repositories or the AUR with the same program.
QString packageName(const QString& program);

/// The release `tag` of the repository `repo` as a version pacman takes.
QString packageVersion(const QString& repo, const QString& tag);

/// Writes the package to the new file `path`. Its SHA-256 checksum, or a sentence for the user.
std::expected<QByteArray, QString> write(const Package& package, const QString& path);

}  // namespace wrapper
