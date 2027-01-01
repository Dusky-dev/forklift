// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonimports.hpp"

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>

/// A package on either end of a dependency.
struct PythonLink {
    Q_GADGET
    QML_VALUE_TYPE(pythonLink)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(QString wanted MEMBER wanted FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(bool packaged MEMBER packaged FINAL)
    Q_PROPERTY(bool optional MEMBER optional FINAL)
    Q_PROPERTY(bool fits MEMBER fits FINAL)

 public:
    QString name;
    QString key;      ///< of the PythonPackage; empty when it is not in the list
    QString wanted;   ///< the versions that are asked for; empty for any
    QString version;  ///< the installed one; empty when it is missing
    bool packaged = false;  ///< pacman installed it
    bool optional = false;  ///< things work without it
    bool fits     = true;   ///< the installed version is one of those that are asked for

    bool operator==(const PythonLink&) const = default;
};

/// A package inside the environment of an app.
struct PythonPart {
    Q_GADGET
    QML_VALUE_TYPE(pythonPart)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString role MEMBER role FINAL)
    Q_PROPERTY(QStringList neededBy MEMBER neededBy FINAL)
    Q_PROPERTY(qint64 size MEMBER size FINAL)

 public:
    QString id;  ///< normalized name
    QString name;
    QString version;
    QString summary;
    /// Why it is there:
    /// "app": the environment is for it, or it is part of every environment, like pip
    /// "added": the user asked for it to be put in
    /// "needed": it came along with one of those
    /// "stray": none of those needs it
    QString role;
    QStringList neededBy;  ///< names of others in there
    QList<PythonLink> limits;  ///< the versions they ask for; without a name for those of the project itself
    qint64 size = 0;
    bool indexed = true;  ///< it came from a package index, and not from a folder, a link or git

    bool operator==(const PythonPart&) const = default;
};

/// A Python package that pacman did not install, or an app with an environment of its own.
struct PythonPackage {
    Q_GADGET
    QML_VALUE_TYPE(pythonPackage)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString homepage MEMBER homepage FINAL)
    Q_PROPERTY(QString origin MEMBER origin FINAL)
    Q_PROPERTY(QString installer MEMBER installer FINAL)
    Q_PROPERTY(QString address MEMBER address FINAL)
    Q_PROPERTY(QString commit MEMBER commit FINAL)
    Q_PROPERTY(QString location MEMBER location FINAL)
    Q_PROPERTY(QString python MEMBER python FINAL)
    Q_PROPERTY(QString status MEMBER status FINAL)
    Q_PROPERTY(QString hidden MEMBER hidden FINAL)
    Q_PROPERTY(QString fallback MEMBER fallback FINAL)
    Q_PROPERTY(QStringList commands MEMBER commands FINAL)
    Q_PROPERTY(QList<PythonLink> needs MEMBER needs FINAL)
    Q_PROPERTY(QList<PythonLink> neededBy MEMBER neededBy FINAL)
    Q_PROPERTY(QStringList alsoAffected MEMBER alsoAffected FINAL)
    Q_PROPERTY(QStringList usedBy MEMBER usedBy FINAL)
    Q_PROPERTY(QStringList usedApart MEMBER usedApart FINAL)
    Q_PROPERTY(QList<PythonPart> inside MEMBER inside FINAL)
    Q_PROPERTY(qint64 size MEMBER size FINAL)
    Q_PROPERTY(bool system MEMBER system FINAL)
    Q_PROPERTY(bool editable MEMBER editable FINAL)

 public:
    QString key;        ///< where its record is, which tells copies of one package apart
    QString name;
    QString version;
    QString summary;
    QString homepage;
    QString origin;     ///< "pip", "pipx", "uv", "git", "folder", "file" (or a link to one), "sudo" or "other"
    QString installer;  ///< the program that installed it, as it calls itself
    QString address;    ///< the link or the folder it was installed from; empty for the package index
    QString commit;     ///< of a git link
    QString location;   ///< the folder it is in
    QString python;     ///< the Python it was installed for, such as "3.14"
    /// Whether it is still of use:
    /// "wanted": installed for itself, and has commands or something that needs it
    /// "needed": came along with something that still needs it
    /// "optional": an optional part of something that is installed uses it
    /// "unclear": installed for itself, but nothing here shows what for
    /// "used": the same as one of the last two or the next, but code of the user imports it
    /// "leftover": came along with something, and nothing needs it now
    /// "stranded": for a Python that is gone, so it does not work
    QString status;
    QString hidden;  ///< version of pacman's copy that this one is used instead of; empty for the same or none
    QString fallback; ///< version of the copy in the system's folder that takes over when this one is removed
    QStringList commands;
    QStringList lost;  ///< commands of it that another program has put its own in place of
    QList<PythonLink> needs;  ///< of an app with its own environment only what is missing in there, or does not fit
    QList<PythonLink> neededBy;
    QStringList alsoAffected;  ///< what needs it through one of `neededBy`
    QStringList usedBy;     ///< files of the user's own code that import it
    QStringList usedApart;  ///< the same for projects that have their own environment, and probably another copy in it
    QList<PythonPart> inside;  ///< everything in the environment of its own
    qint64 size   = 0;
    bool system   = false;  ///< in a folder of the system, where changing it needs root
    bool editable = false;  ///< runs from the folder in `address`

    // what it takes to install it again
    bool requested = false;   ///< pip was asked for it by name
    QStringList extras;       ///< optional parts of which everything is installed, so they may have been asked for
    QString revisionAddress;  ///< the git link with the branch or tag that was asked for: "https://…@main"
    QString request;          ///< what uv was asked for, without the version; empty when that can't be told
    QString pin;              ///< the versions uv was asked for, such as "==3.2.2"
    QStringList with;         ///< packages that uv or pipx added to the environment on request, as they were asked for
    QStringList commandsFrom; ///< normalized names of those whose commands uv was asked for as well
    bool tuned = false;       ///< uv was given options for it that Forklift does not know
    QString wantedPython;     ///< the Python uv was asked for

    bool operator==(const PythonPackage&) const = default;
};

namespace python {

/// The folders to look in.
struct Places {
    QString user;           ///< with the packages of the user in lib/python3.X/site-packages, usually ~/.local
    QString system;         ///< the same for everyone, /usr
    QStringList pipx;       ///< each with one environment per app
    QStringList systemPipx; ///< the same for everyone
    QStringList uv;         ///< the same, made by uv
};

/// Those of this computer, and of the user's settings.
Places places();

/// Which of some files belong to pacman packages.
using OwnedOf = std::function<QSet<QString>(const QSet<QString>&)>;

/// The version of the Python at `path`, such as "3.14"; empty when there is none.
QString versionAt(const QString& path);

/// Everything in `places`, sorted by name, and what `code` uses of it. Only reads files: starting Python could run code of
/// the packages. Not for the GUI thread.
QList<PythonPackage> scan(const Places& places, const OwnedOf& ownedOf, const Code& code = {});

/// What is in an environment.
struct Contents {
    QString folder;  ///< with the packages
    QString python;  ///< such as "3.14"
    bool working = false;  ///< that Python is still there
    int count    = 0;
    QList<PythonPart> inside;
    QList<PythonLink> unmet;  ///< what is missing in there, or does not fit
};

/// Reads the environment of a project. `asked` are the normalized names of what was asked for,
/// without it what pip or uv noted. The package of the project itself is the app in there.
/// `inside` and `unmet` take longer, and stay empty without `full`.
Contents contentsOf(const QString& environment, const std::optional<QStringList>& asked, const QString& project, bool full);

/// The files that the Python packages below `prefixes` put into those `bin` folders, such as
/// ~/.local/bin for the packages in ~/.local, whatever they are: pip's own scripts, the scripts
/// and the programs a package ships. Their canonical paths. A file that another program has
/// since written over is not one of them. Only reads files.
QSet<QString> commandFiles(const QStringList& prefixes);

}  // namespace python
