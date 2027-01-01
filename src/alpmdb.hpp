// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "neededby.hpp"
#include "pi/alpm.hpp"

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <expected>

/// One package as shown in the UI: libalpm data merged with AppStream metadata.
struct Package {
    Q_GADGET
    QML_VALUE_TYPE(packageInfo)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString installedVersion MEMBER installedVersion FINAL)
    Q_PROPERTY(QString description MEMBER description FINAL)
    Q_PROPERTY(QString repo MEMBER repo FINAL)
    Q_PROPERTY(QString url MEMBER url FINAL)
    Q_PROPERTY(QStringList licenses MEMBER licenses FINAL)
    Q_PROPERTY(QStringList depends MEMBER depends FINAL)
    Q_PROPERTY(QStringList groups MEMBER groups FINAL)
    Q_PROPERTY(qint64 installSize MEMBER installSize FINAL)
    Q_PROPERTY(qint64 downloadSize MEMBER downloadSize FINAL)
    Q_PROPERTY(qint64 buildDate MEMBER buildDate FINAL)
    Q_PROPERTY(qint64 installDate MEMBER installDate FINAL)
    Q_PROPERTY(bool upgradable MEMBER upgradable FINAL)
    Q_PROPERTY(bool ignored MEMBER ignored FINAL)
    Q_PROPERTY(bool dependency MEMBER dependency FINAL)
    Q_PROPERTY(bool orphan MEMBER orphan FINAL)
    Q_PROPERTY(bool isApp MEMBER isApp FINAL)
    Q_PROPERTY(QString title MEMBER title FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString longDescription MEMBER longDescription FINAL)
    Q_PROPERTY(QString developer MEMBER developer FINAL)
    Q_PROPERTY(QStringList categories MEMBER categories FINAL)
    Q_PROPERTY(QStringList screenshots MEMBER screenshots FINAL)
    Q_PROPERTY(bool installed READ installed FINAL)
    Q_PROPERTY(bool foreign READ foreign FINAL)
    Q_PROPERTY(QString source READ source FINAL)

 public:
    QString name;
    QString version;           ///< version in the sync databases (or installed version for foreign packages)
    QString installedVersion;  ///< empty when not installed
    QString description;
    QString repo;              ///< sync repository, or "local" for foreign (AUR / manually installed) packages
    QString url;
    QStringList licenses;
    QStringList depends;
    QStringList optionalDepends;  ///< "name" or "name: what it is for"
    QStringList groups;
    qint64 installSize  = 0;
    qint64 downloadSize = 0;
    qint64 buildDate    = 0;  ///< seconds since the epoch, 0 when unknown
    qint64 installDate  = 0;  ///< seconds since the epoch, 0 when not installed
    bool upgradable     = false;
    bool ignored        = false;  ///< held back by IgnorePkg or IgnoreGroup in pacman.conf
    bool dependency     = false;  ///< installed because another package needed it
    bool orphan         = false;  ///< a dependency that no installed package needs, not even optionally

    // AppStream
    bool isApp = false;
    QString title;  ///< human readable name, falls back to `name`
    QString summary;
    QString longDescription;
    QString developer;
    QStringList categories;
    QStringList screenshots;
    QString appId;  ///< of its AppStream entry or its menu entry, to find it elsewhere

    bool installed() const { return !installedVersion.isEmpty(); }
    bool foreign() const {
        using namespace Qt::StringLiterals;
        return repo == "local"_L1;
    }
    /// "local", "cachyos", "chaotic-aur" or "arch".
    QString source() const;
};

namespace alpmdb {

struct Databases {
    QList<Package> packages;
    QSet<QString> provided;  ///< the installed packages and what they provide, by name
    NeededBy::Needs needs;   ///< what needs each package installed as a dependency
    NeededBy::Removals removals;  ///< from pacman's log
    QString dbPath;          ///< pacman's DBPath
    QStringList repos;  ///< the sync repositories of pacman.conf, in its order
    /// The menu entries, metainfo and icons of each installed package that has something of the
    /// first two, as absolute paths.
    QHash<QString, QStringList> appFiles;
};

/// Reads the local and sync databases configured in pacman.conf (read-only, no lock).
/// Packages shadowed by a repository listed earlier are dropped, like pacman does.
std::expected<Databases, QString> load();

int vercmp(const QString& a, const QString& b);

/// The dependency strings ("foo>=1.2") that neither an installed package nor a package
/// in the repositories satisfies. Opens its own handle, so it may run on any thread.
QStringList unsatisfied(const QStringList& depends);

/// What has to be there before something that needs `depends` can be built.
struct Needs {
    QStringList install;  ///< packages of the repositories that are not installed
    QStringList missing;  ///< dependencies that nothing satisfies
};

/// Opens its own handle, so it may run on any thread.
std::expected<Needs, QString> needs(const QStringList& depends);

/// What the details page shows beyond the package list, see pi::alpm::Relations.
struct Relations {
    QStringList provides;
    QStringList requiredBy;
    QStringList optionalFor;
    QStringList files;
};

/// Opens its own handle, so it may run on any thread.
Relations relations(const QString& name);

/// The files of a package as `pacman -Fy` last listed them, see pi::alpm::FileList.
struct FileList {
    bool downloaded = false;
    QString version;
    QStringList files;
};

/// May run on any thread.
FileList fileList(const QString& name);

/// A package file, read before anyone decides to install it; see pi::alpm::PackageFile.
struct PackageFile {
    struct Exposure {
        pi::alpm::PackageFile::Exposure::Kind kind{};
        QString path;
    };

    QString name;
    QString version;
    QString description;
    QString url;
    QString packager;
    QStringList depends;
    qint64 installSize = 0;
    qint64 buildDate   = 0;  ///< seconds since the epoch, 0 when unknown
    QString script;
    QString installedVersion;  ///< of the installed package of that name; empty when there is none
    QString installedScript;
    QList<Exposure> exposures;
    QStringList claims;
    QStringList programs;  ///< absolute paths of the files right in /usr/bin
    /// A file and a package that has it: one of `programs`, or one of that name in /usr/local/bin.
    struct Owner {
        QString path;
        QString package;
    };
    QList<Owner> taken;    ///< by an installed package, also by an older version of this one
    QList<Owner> offered;  ///< by a package of the repositories
};

/// Unpacks the file, so not for the GUI thread. The error is a sentence for the user.
std::expected<PackageFile, QString> inspect(const QString& path);

}  // namespace alpmdb
