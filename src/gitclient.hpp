// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "assetdownload.hpp"
#include "filescanner.hpp"
#include "gitoutput.hpp"
#include "gitprojects.hpp"
#include "history.hpp"
#include "packagelist.hpp"
#include "pkgscan.hpp"
#include "releasechecker.hpp"

#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <functional>

/// One followed project, as the Git page lists it.
struct GitProject {
    Q_GADGET
    QML_VALUE_TYPE(gitProject)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString releases MEMBER releases FINAL)
    Q_PROPERTY(QString release MEMBER release FINAL)
    Q_PROPERTY(QString seen MEMBER seen FINAL)
    Q_PROPERTY(bool news MEMBER news FINAL)
    Q_PROPERTY(bool preReleases MEMBER preReleases FINAL)

 public:
    QString id;        ///< the project as the record names it
    QString name;      ///< the repository without its owner
    QString page;      ///< "github.com/owner/repo"
    QString releases;  ///< address of the page with its releases
    QString release;   ///< the newest one; empty while it is not known
    QString seen;      ///< the last one the user knows about
    bool news        = false;  ///< `release` came after `seen`
    bool preReleases = false;

    bool operator==(const GitProject&) const = default;
};

/// One package of the system that came from a file of a project.
struct GitPackage {
    Q_GADGET
    QML_VALUE_TYPE(gitPackage)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString release MEMBER release FINAL)
    Q_PROPERTY(QString update MEMBER update FINAL)
    Q_PROPERTY(bool fromSource MEMBER fromSource FINAL)

 public:
    QString name;
    QString version;
    QString summary;
    QString page;    ///< "github.com/owner/repo"
    QString release;  ///< the installed one
    QString update;  ///< the newer release that can be reviewed; empty when there is none known
    bool fromSource = false;  ///< it was built on this computer

    bool operator==(const GitPackage&) const = default;
};

/// A downloaded package file, for the user to read before it is installed.
struct PackageReview {
    Q_GADGET
    QML_VALUE_TYPE(packageReview)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString installedVersion MEMBER installedVersion FINAL)
    Q_PROPERTY(QString description MEMBER description FINAL)
    Q_PROPERTY(QString url MEMBER url FINAL)
    Q_PROPERTY(QString packager MEMBER packager FINAL)
    Q_PROPERTY(QString built MEMBER built FINAL)
    Q_PROPERTY(QString size MEMBER size FINAL)
    Q_PROPERTY(QString depends MEMBER depends FINAL)
    Q_PROPERTY(QString file MEMBER file FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString release MEMBER release FINAL)
    Q_PROPERTY(QString sha256 MEMBER sha256 FINAL)
    Q_PROPERTY(bool fromSource MEMBER fromSource FINAL)
    Q_PROPERTY(bool wrapped MEMBER wrapped FINAL)
    Q_PROPERTY(QStringList strays MEMBER strays FINAL)
    Q_PROPERTY(QString problem MEMBER problem FINAL)
    Q_PROPERTY(QStringList warnings MEMBER warnings FINAL)
    Q_PROPERTY(QStringList exposures MEMBER exposures FINAL)
    Q_PROPERTY(QString script MEMBER script FINAL)
    Q_PROPERTY(QList<pkgscan::Finding> findings MEMBER findings FINAL)
    Q_PROPERTY(QString changes MEMBER changes FINAL)
    Q_PROPERTY(QList<git::DiffRun> changeRuns MEMBER changeRuns FINAL)

 public:
    QString name;
    QString version;
    QString installedVersion;
    QString description;
    QString url;
    QString packager;
    QString built;    ///< the day, for display
    QString size;     ///< once installed, for display
    QString depends;  ///< for display
    QString file;     ///< its name in the release
    QString page;     ///< "github.com/owner/repo"
    QString release;
    QString sha256;           ///< of the file as it was downloaded; empty when it was made here
    bool fromSource = false;  ///< it was built on this computer
    bool wrapped    = false;  ///< Forklift made it around programs of the release
    QStringList strays;       ///< files without a package that have to go for it, or would be started in its place
    QString problem;  ///< why it cannot be installed; empty when it can
    QStringList warnings;
    QStringList exposures;  ///< what acts on its own, a sentence each
    QString script;         ///< the install script; empty when there is none
    QList<pkgscan::Finding> findings;  ///< lines of it to look at
    QString changes;                   ///< how it differs from the installed package's; empty when it does not
    QList<git::DiffRun> changeRuns;
};

/// The copy of Forklift that is running, when it came from a release of its project. One
/// that a package repository or the AUR gave out is updated by those, and this stays empty.
struct OwnRelease {
    static constexpr QLatin1StringView PACKAGE{"forklift"};
    static constexpr QLatin1StringView SOURCE{"github:Dusky-dev/forklift"};

    QString version;   ///< of the release it was built as
    QString appImage;  ///< the file it runs from; empty when it is the installed package
};

/// Projects on GitHub, Codeberg and GitLab.com that the user follows without installing
/// anything from them, and the packages of the system that were installed from a file such a
/// project released. AppImages from one are not in here but with AppImageClient.
///
/// A package is downloaded and read, then shown to the user, and installed by a Transaction
/// if they say so. It counts as one of ours as long as the version that is installed is the
/// one that was recorded; after that it came from somewhere else.
///
/// The record is a small file of the user. It is read again before every change, so that
/// two windows do not undo each other's work.
class GitClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// Sorted by name.
    Q_PROPERTY(QList<GitProject> projects READ projects NOTIFY projectsChanged FINAL)
    /// Sorted by name.
    Q_PROPERTY(QList<GitPackage> packages READ packages NOTIFY projectsChanged FINAL)
    /// Name of the file that is being downloaded or read; empty when none is.
    Q_PROPERTY(QString subject READ subject NOTIFY fetchChanged FINAL)
    Q_PROPERTY(bool downloading READ downloading NOTIFY fetchChanged FINAL)
    /// How much of the download is there, in percent; -1 when its size is not known.
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged FINAL)
    /// The package that waits for a decision; without a name when there is none.
    Q_PROPERTY(PackageReview review READ review NOTIFY reviewChanged FINAL)
    /// The malware scan of the package under review.
    Q_PROPERTY(FileScanner* scan READ scan CONSTANT FINAL)
    /// How many projects have a release the user has not seen, and packages an update.
    Q_PROPERTY(int newsCount READ newsCount NOTIFY projectsChanged FINAL)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged FINAL)
    /// Why the last action failed; empty after a success.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged FINAL)

 public:
    explicit GitClient(const PackageList* packages, QObject* parent = nullptr);
    ~GitClient() override;

    QList<GitProject> projects() const { return m_projects; }
    QList<GitPackage> packages() const { return m_installed; }
    QString subject() const { return m_subject; }
    bool downloading() const { return m_download.running(); }
    int progress() const { return m_download.progress(); }
    PackageReview review() const { return m_review; }
    FileScanner* scan() { return &m_scan; }
    int newsCount() const;

    /// Forklift itself is looked after then, whether the user added it or not.
    void setOwn(const OwnRelease& own) { m_own = own; }
    const OwnRelease& own() const { return m_own; }
    bool isOwnPackage(const QString& name) const;
    /// With Git turned off, Forklift is the only project that is asked about.
    void setOnlyOwn(bool only) { m_onlyOwn = only; }
    /// The newer release for an AppImage of Forklift; empty when there is none known.
    QString ownAppImageUpdate() const { return m_ownUpdate; }

    /// Downloads the package file `asset` of the release `tag` for a review.
    void fetch(const appimage::Source& source, const appimage::Asset& asset, const QString& tag, bool preReleases);
    /// The file of the review and its checksum.
    QString reviewedPath() const { return m_path; }
    QByteArray reviewedSum() const { return m_sha256; }
    /// Shows a package that was built from source, see SourceClient, for a review. The file is
    /// deleted when that ends. `verified` says that what it was made from had the listed checksum.
    void reviewBuilt(const QString& path, const QByteArray& sha256, const gitprojects::Package& package, bool verified = true);
    /// Records the reviewed package as installed and ends the review. The name of the package
    /// if it was built from source.
    QString installed();
    /// While `held`, the review is of a package that is being installed: nothing takes its place.
    void setHeld(bool held) { m_held = held; }
    bool checking() const { return m_checker.checking(); }
    QString error() const { return m_error; }

    /// Follows the project `link` names from its release `release` on.
    Q_INVOKABLE void follow(const QString& link, bool preReleases, const QString& release);
    Q_INVOKABLE void unfollow(const QString& id);
    /// The user knows about `release`: only a later one is news again.
    Q_INVOKABLE void markSeen(const QString& id, const QString& release);
    /// Looks for newer releases. Without `now`, only when the last answers are some hours old.
    Q_INVOKABLE void checkUpdates(bool now = true);
    Q_INVOKABLE void refresh();
    /// Downloads the newer release of an installed package for a review.
    Q_INVOKABLE void fetchUpdate(const QString& name);
    /// Stops the download that is running.
    Q_INVOKABLE void cancelFetch();
    /// The package is not wanted: deletes the file.
    Q_INVOKABLE void endReview();
    Q_INVOKABLE void clearError();

 signals:
    void projectsChanged();
    void checkingChanged();
    void errorChanged();
    /// What was done, or could not be, for the history.
    void done(const HistoryRun& run);
    void fetchChanged();
    void progressChanged();
    void reviewChanged();
    /// `review` has a new package for the user to read.
    void reviewReady();
    /// `package` was built from source: the update is `release`, of which SourceClient takes care.
    void updateFromSource(const gitprojects::Package& package, const appimage::Source& source, const appimage::Release& release);
    /// `package` was made around programs: BinaryClient makes the one for `asset` of the release `tag`.
    void updateOfPrograms(const gitprojects::Package& package, const appimage::Source& source, const appimage::Asset& asset, const QString& tag);

 private:
    void setError(const QString& error);
    /// The package that is being fetched cannot be installed.
    void fail(const QString& error);
    /// The record on disk, with the installed package of Forklift in it if it is not listed.
    std::optional<gitprojects::Record> withOwn() const;
    /// Applies `change` to the record on disk.
    bool change(const std::function<void(gitprojects::Record&)>& change);
    void onDownloaded(const QString& path, const QByteArray& sha256, const QString& error);
    void read(const QString& path, const QByteArray& sha256);
    void setSubject(const QString& subject);

    ReleaseChecker m_checker;
    OwnRelease m_own;
    bool m_onlyOwn = false;
    QString m_ownUpdate;
    const PackageList* m_packages;
    QList<GitProject> m_projects;
    QList<GitPackage> m_installed;
    AssetDownload m_download;
    /// Finishes with the review, or with why there is none in `problem` and no name.
    QFutureWatcher<PackageReview> m_reading;
    FileScanner m_scan;
    QString m_subject;
    PackageReview m_review;
    gitprojects::Package m_pending;  ///< what is recorded once the package of the review is installed
    QString m_path;                  ///< the downloaded file, while there is one
    QByteArray m_sha256;
    bool m_held     = false;
    bool m_verified = false;  ///< the download was compared with a checksum
    QString m_error;
};
