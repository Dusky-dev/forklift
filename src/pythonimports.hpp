// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

namespace python {

/// A file with Python code of the user.
struct CodeFile {
    QDateTime modified;
    qint64 size = 0;
    QStringList imports;  ///< the full names: "os.path" for `from os import path`
    bool python = false;  ///< otherwise it was looked at, and is something else
    bool apart  = false;  ///< it names the packages it wants itself, and gets those alone

    bool operator==(const CodeFile&) const = default;
};

/// What is in the user's code folders.
struct Code {
    QHash<QString, CodeFile> files;  ///< by path
    QSet<QString> apart;             ///< folders of projects that have an environment of their own
    bool complete = true;            ///< otherwise there was too much to look at all of it

    bool isApart(const QString& path) const { return files.value(path).apart || apart.contains(path.section(u'/', 0, -2)); }
};

/// What Python code imports, except from its own package. Names that are put together while
/// it runs can't be told.
QStringList importsIn(const QByteArray& source);

/// The same for a Jupyter notebook.
QStringList importsInNotebook(const QByteArray& notebook);

/// Looks for Python code in `folders`, and reads what changed since `before`. Leaves out hidden
/// folders, environments and links. Runs nothing. Not for the GUI thread.
Code readCode(const QStringList& folders, const Code& before, const std::function<bool()>& stopped);

}  // namespace python
