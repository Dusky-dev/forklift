// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringView>

#include <optional>

/// The projects whose releases the user follows without installing anything from them, the
/// packages and programs that came from one, the folders with a clone of one, and the text both are kept as. Nothing is read, written or fetched here.
namespace gitprojects {

/// No record larger than this is read.
inline constexpr qint64 MAX_RECORD_BYTES = 1024 * 1024;

struct Project {
    QString source;            ///< as appimage::sourceValue() writes it
    bool preReleases = false;  ///< pre-releases are news too
    QString seen;              ///< the last release the user knows about; empty when there was none

    bool operator==(const Project&) const = default;
};

/// A package of the system that was installed from a file of a project.
struct Package {
    /// A program of the release that Forklift made the package around, see wrapper.
    struct Program {
        QString name;     ///< in /usr/bin
        QString program;  ///< in the download

        bool operator==(const Program&) const = default;
    };

    QString name;              ///< of the package
    QString version;           ///< as installed; with another one the package is from elsewhere by now
    QString source;            ///< as appimage::sourceValue() writes it
    bool preReleases = false;  ///< pre-releases are updates too
    QString release;           ///< the release the file was in
    qint64 asset = 0;          ///< the upload
    QString variant;           ///< which file of a release it is, see appimage::variant()
    QString recipe{};          ///< the PKGBUILD it was built with, see SourceClient; empty when it was a file of the release
    QList<Program> programs{};  ///< empty when the project released a package or a recipe

    bool operator==(const Package&) const = default;
};

/// A program in a bin folder of the user that a project releases.
struct Binary {
    QString path;              ///< of the file
    QString program;           ///< its name in the download; empty when the user linked it and it was not updated yet
    QString source;            ///< as appimage::sourceValue() writes it
    bool preReleases = false;  ///< pre-releases are updates too
    QString release;           ///< the installed release; empty when it is not known
    qint64 asset = 0;          ///< the upload
    QString variant;           ///< which file of a release it is in, see appimage::variant()
    QString stamp;             ///< of the file as installed, see binaries::stamp()

    bool operator==(const Binary&) const = default;
};

/// A folder with a clone of a project, see CloneClient. How it stands is read from the clone.
struct Clone {
    QString path;
    QString url;        ///< where it is from
    bool made = false;  ///< Forklift cloned it; the user did not add a folder they had

    bool operator==(const Clone&) const = default;
};

struct Record {
    QList<Project> projects;
    QList<Package> packages;
    QList<Binary> binaries{};
    QList<Clone> clones{};

    bool operator==(const Record&) const = default;
};

/// Reads the record. Entries that name no project, or one or a package that was named before,
/// are left out. Nothing when the text is no record at all, which is then better not written over.
std::optional<Record> parse(const QByteArray& text);
QByteArray serialize(const Record& record);

/// Whether two sources name one project; none of the forges tells upper from lower case.
bool sameProject(QStringView one, QStringView other);

/// Whether `offered` is news to someone who knows `seen`. A release that is older by its
/// version is not, and neither is the same one under another spelling. A project that uses
/// one name for all its releases ("nightly") never has news.
bool isNews(QStringView seen, QStringView offered);

}  // namespace gitprojects
