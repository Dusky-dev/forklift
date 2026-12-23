// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>

#include <compare>
#include <optional>

/// AppImages that come from the releases of a project on GitHub, Codeberg or GitLab.com:
/// reading the link the user gave and the answers of their APIs. Text handling only,
/// nothing is fetched here.
namespace appimage {

/// No release file larger than this is downloaded.
inline constexpr qint64 MAX_DOWNLOAD_BYTES = 4LL * 1024 * 1024 * 1024;

struct Tracking;

/// Where a project lives.
enum class Forge { GitHub,
    Codeberg,
    GitLab };

/// Its name for display; not translated.
QString forgeName(Forge forge);

/// Whether it tells pre-releases apart from other releases. GitLab does not.
bool hasPreReleases(Forge forge);

/// A repository.
struct Source {
    Forge forge = Forge::GitHub;
    QString owner;  ///< on GitLab with the subgroups: "group/subgroup"
    QString repo;
    QString file;  ///< the release file the link named, if it named one

    /// "owner/repo"
    QString slug() const { return owner + u'/' + repo; }
    /// "github.com/owner/repo"
    QString page() const;
};

/// Reads "https://github.com/owner/repo", the same on codeberg.org or gitlab.com, any page
/// or release file below it, or just "owner/repo", which is one on GitHub. Nothing for
/// anything else.
std::optional<Source> parseSource(const QString& link);

/// What a menu entry stores for `source`, and back. Nothing for a value that is not one.
QString sourceValue(const Source& source);
std::optional<Source> sourceFromValue(const QString& value);

/// Where the API tells about the newest release; with `preReleases`, and on GitLab always,
/// about the last few releases of any kind, the newest first.
QUrl releaseUrl(const Source& source, bool preReleases = false);

/// The page of the project that lists its releases, for people.
QUrl releasesPage(const Source& source);

/// One file of a release.
struct Asset {
    qint64 id = 0;  ///< the forge's number for this very upload
    QString name;
    QUrl url;
    qint64 size = 0;    ///< 0 when it is not listed, as on GitLab
    QByteArray sha256;  ///< empty when none is listed; only GitHub does
};

struct Release {
    QString tag;
    QList<Asset> assets;    ///< the AppImage files for this kind of computer only
    QList<Asset> packages;  ///< the built Arch packages for it
    std::optional<Asset> recipe{};  ///< the PKGBUILD, if it is one of the files
    QList<Asset> programs{};        ///< what may be a program for it or an archive with one, see binaries::isProgram()
};

/// Reads the answer for one release, or the newest one of a list, drafts and announced ones
/// aside. Files that are of no use here, are built for another processor or have a name or
/// address that is not usable are left out, so all lists may be empty. Nothing when the answer does not describe a release.
std::optional<Release> parseRelease(const QByteArray& answer, Forge forge = Forge::GitHub);

/// How the release `installed` stands to `offered` when both are named by a version:
/// "1.9" is less than "v1.10". Nothing for names that are not ("nightly", "1.2-rc1").
std::optional<std::strong_ordering> compareReleases(QStringView installed, QStringView offered);

/// True when both name the same release: "1.2.0" and "v1.2" do. Never for an empty name.
bool sameRelease(QStringView one, QStringView other);

/// True when the versions the names start with say that `one` is older than `other`: "2.0" is
/// older than "2.1-beta1". False when one of them starts with none.
bool olderRelease(QStringView one, QStringView other);

/// A file name without its version: "App-1.2.3-x86_64.AppImage" and "App-1.10-x86_64.AppImage"
/// give the same text. Tells the files of one release apart across releases.
QString variant(const QString& fileName);

/// The file of `assets` that continues `variant`: the one of that kind. For an empty
/// `variant` the only file there is, and so for a `guessed` one, which another program's
/// records gave and which may name no file at all. -1 when that is not clear.
qsizetype choose(const QList<Asset>& assets, const QString& variant, bool guessed = false);

/// The file of `release` that takes the place of what `tracked` names; null when that one
/// is installed or newer, the user skipped the release, or it is not clear which file it is.
const Asset* newerAsset(const Release& release, const Tracking& tracked);
/// The same for the packages of the release.
const Asset* newerPackage(const Release& release, const Tracking& tracked);
/// For a program in a bin folder: from the AppImages if it is tracked as one.
const Asset* newerProgram(const Release& release, const Tracking& tracked);

}  // namespace appimage
