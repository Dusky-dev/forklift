// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

/// Programs that a project releases as a plain file or in an archive, and the folders of the
/// user they are kept in. Nothing here is run.
namespace binaries {

/// Whether a file of a release looks like a program for this kind of computer, or an archive
/// with one, going by its name. AppImages and Arch packages are something else.
bool isProgram(const QString& fileName);

/// What the program in the file `fileName` is called: "tool" for "tool-v1.2-linux-amd64".
QString programName(const QString& fileName);

/// One program out of a download.
struct Program {
    QString name;
    QString path;  ///< where it was unpacked to
    qint64 size = 0;

    bool operator==(const Program&) const = default;
};

struct Contents {
    QList<Program> programs;  ///< each name once
    bool extras  = false;     ///< there are libraries or data next to them, which are not installed
    bool foreign = false;     ///< programs for another processor were left out
};

/// Writes the programs in the download `file`, which the release calls `fileName`, to `folder`.
/// Only regular files count, and none is written under a name the archive chose. Without
/// programs when there are none or the file cannot be read.
Contents unpack(const QString& file, const QString& fileName, const QString& folder);

/// Puts a copy of `from` at `target`, which is replaced in one step: a program that is running
/// goes on with the old file, and a link is replaced rather than followed.
bool place(const QString& from, const QString& target);

/// The folders for the user's own programs, the one new programs go to first.
QStringList folders();

/// The folders of the system for programs. Changing what is in them needs root.
QStringList systemFolders();

/// A program in one of the folders.
struct Found {
    QString path;
    qint64 size = 0;
    QString target{};  ///< what it is a link to; empty when it is a file

    bool operator==(const Found&) const = default;
};

/// The programs in `folders` that could come from a project, sorted by name. Links and
/// short scripts that only start something installed elsewhere are left out.
QList<Found> scan(const QStringList& folders);

/// Which of `paths`, all of them real paths, installed packages own.
using OwnedOf = std::function<QSet<QString>(const QSet<QString>& paths)>;

/// Everything in the system's `folders` that no installed package put there, sorted by name:
/// programs, scripts of any kind and links. A link is left out when what it leads to is a
/// package's, as those are made when a package is installed.
QList<Found> scanStrays(const QStringList& folders, const OwnedOf& ownedOf);

/// What the package `name` puts on the PATH, going by its `files` ("/usr/bin/tool"). Without
/// such files, as before it is installed, its name and what it `provides` stand in.
QStringList commandNames(const QString& name, const QStringList& files, const QStringList& provides);

/// The programs of the user called one of `names` that are not the system's: a package of
/// that command is then a second copy. A link or a script that only starts the system's
/// program is none.
QStringList copies(const QStringList& names, const QStringList& folders);

/// Changes whenever the file does; empty when there is none.
QString stamp(const QString& path);

}  // namespace binaries
