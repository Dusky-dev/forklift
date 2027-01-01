// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "assetdownload.hpp"
#include "binaries.hpp"
#include "cachefolder.hpp"
#include "filescanner.hpp"
#include "gitprojects.hpp"
#include "history.hpp"
#include "releasechecker.hpp"

#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <expected>
#include <functional>

/// One program in a bin folder, of the user or of the system.
struct BinaryItem {
    Q_GADGET
    QML_VALUE_TYPE(binaryItem)
    Q_PROPERTY(QString path MEMBER path FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString location MEMBER location FINAL)
    Q_PROPERTY(QString size MEMBER size FINAL)
    Q_PROPERTY(QString target MEMBER target FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString release MEMBER release FINAL)
    Q_PROPERTY(QString update MEMBER update FINAL)
    Q_PROPERTY(bool system MEMBER system FINAL)
    Q_PROPERTY(bool appImage MEMBER appImage FINAL)

 public:
    QString path;
    QString name;
    QString location;  ///< the path for display
    QString size;      ///< for display
    QString target;    ///< what it is a link to; empty when it is a file
    QString page;      ///< "github.com/owner/repo"; empty when it is not tracked
    QString release;   ///< the installed one; empty when it is not known
    QString update;    ///< the release that can be installed; empty when there is none known
    bool system = false;  ///< in a folder of the system, where changing it needs root
    bool appImage = false;  ///< the file is an AppImage, saved under any name

    bool operator==(const BinaryItem&) const = default;
};

/// One program of a download, for the user to pick.
struct BinaryChoice {
    Q_GADGET
    QML_VALUE_TYPE(binaryChoice)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString size MEMBER size FINAL)
    Q_PROPERTY(QString warning MEMBER warning FINAL)
    Q_PROPERTY(bool preferred MEMBER preferred FINAL)

 public:
    QString name;
    QString size;     ///< for display
    QString warning;  ///< what it would replace or stand in for; empty when nothing
    bool preferred = false;

    bool operator==(const BinaryChoice&) const = default;
};

/// What to know about a program of the system before it is deleted.
struct StrayFacts {
    Q_GADGET
    QML_VALUE_TYPE(strayFacts)
    Q_PROPERTY(QString target MEMBER target FINAL)
    Q_PROPERTY(bool rootRights MEMBER rootRights FINAL)
    Q_PROPERTY(QStringList usedBy MEMBER usedBy FINAL)

 public:
    QString target;           ///< what it is a link to; empty when it is a file
    bool rootRights = false;  ///< it runs as root, whoever starts it
    QStringList usedBy;       ///< files that name it
};

/// What a download holds, before anything of it is installed.
struct BinaryReview {
    Q_GADGET
    QML_VALUE_TYPE(binaryReview)
    Q_PROPERTY(QString file MEMBER file FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString release MEMBER release FINAL)
    Q_PROPERTY(QString sha256 MEMBER sha256 FINAL)
    Q_PROPERTY(QList<BinaryChoice> programs MEMBER programs FINAL)
    Q_PROPERTY(QStringList warnings MEMBER warnings FINAL)

 public:
    QString file;  ///< its name in the release; empty when there is no review
    QString page;
    QString release;
    QString sha256{};  ///< of the file as it was downloaded
    QList<BinaryChoice> programs;
    QStringList warnings;
};

/// Programs that a project releases as a plain file or in an archive. They are put into
/// ~/.local/bin as the user, and newer releases are offered as updates.
///
/// Everything else in the bin folders is listed too, as untracked. The user can say which
/// project such a program is from, and it is then updated like the others. Which release it
/// is of is not known until the first update, and neither is it when something else changed
/// the file since: that shows by the stamp kept with it.
///
/// Of the system's bin folders, only what no installed package owns is listed. Such a program
/// can be linked to its project too, and is then updated by a package that takes its place.
///
/// The user can ask for such a package right away, to have a program installed for everyone.
/// It is made around the program, see wrapper; GitClient shows it and keeps track of it.
class BinaryClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// Those from a project, sorted by name.
    Q_PROPERTY(QList<BinaryItem> tracked READ tracked NOTIFY changed FINAL)
    /// The others in the bin folders, those of the user first, each part sorted by name.
    Q_PROPERTY(QList<BinaryItem> untracked READ untracked NOTIFY changed FINAL)
    /// The shell does not look into the folder programs are installed to.
    Q_PROPERTY(bool outsidePath READ outsidePath CONSTANT FINAL)
    /// Where that is, for display.
    Q_PROPERTY(QString folder READ folder CONSTANT FINAL)
    /// Name of the file that is being downloaded or read; empty when none is.
    Q_PROPERTY(QString subject READ subject NOTIFY fetchChanged FINAL)
    Q_PROPERTY(bool downloading READ downloading NOTIFY fetchChanged FINAL)
    /// How much of the download is there, in percent; -1 when its size is not known.
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged FINAL)
    Q_PROPERTY(BinaryReview review READ review NOTIFY reviewChanged FINAL)
    /// The malware scan of the download.
    Q_PROPERTY(FileScanner* scan READ scan CONSTANT FINAL)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged FINAL)
    /// Why the last action failed; empty after a success.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged FINAL)

 public:
    explicit BinaryClient(QObject* parent = nullptr);
    ~BinaryClient() override;

    QList<BinaryItem> tracked() const { return m_tracked; }
    QList<BinaryItem> untracked() const { return m_untracked; }
    static bool outsidePath();
    static QString folder();
    QString subject() const { return m_subject; }
    bool downloading() const { return m_download.running(); }
    int progress() const { return m_download.progress(); }
    BinaryReview review() const { return m_review; }
    FileScanner* scan() { return &m_scan; }
    bool checking() const { return m_checker.checking(); }
    QString error() const { return m_error; }
    /// How many have a newer release than the one that is installed, as far as that is known.
    int updateCount() const;

    /// Downloads `asset` of the release `tag` for a review.
    void fetch(const appimage::Source& source, const appimage::Asset& asset, const QString& tag, bool preReleases);
    /// Notes that the untracked program at `path` is the one in files like `asset`.
    void link(const QString& path, const appimage::Source& source, const appimage::Asset& asset, const QString& tag, bool preReleases);

    /// Downloads `asset` of the release `tag` and makes the next version of `package` from it.
    void fetchPackage(const gitprojects::Package& package, const appimage::Source& source, const appimage::Asset& asset, const QString& tag);
    /// The files are gone or belong to a package now.
    void forget(const QStringList& paths);

    /// Installs the programs of the review that `names` lists, and ends it. `everyone` makes a
    /// package of them, which has a review of its own.
    Q_INVOKABLE void install(const QStringList& names, bool everyone = false);
    /// What deleting a program of the system would mean.
    Q_INVOKABLE static StrayFacts strayFacts(const QString& path);
    Q_INVOKABLE void endReview();
    /// Replaces a program, and those that came in the same file with it, by the newest release.
    Q_INVOKABLE void update(const QString& path);
    /// The installed program is the newest release already.
    Q_INVOKABLE void markCurrent(const QString& path);
    /// Forgets which project a program is from and leaves the file alone.
    Q_INVOKABLE void unlink(const QString& path);
    /// Deletes a program that is tracked.
    Q_INVOKABLE void remove(const QString& path);
    /// Looks for newer releases. Without `now`, only when the last answers are some hours old.
    Q_INVOKABLE void checkUpdates(bool now = true);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void cancelFetch();
    Q_INVOKABLE void clearError();

 signals:
    void changed();
    void fetchChanged();
    void progressChanged();
    void reviewChanged();
    /// `review` has new programs for the user to pick from.
    void reviewReady();
    /// The file `path` is a package to be reviewed. The receiver deletes it.
    void packaged(const QString& path, const QByteArray& sha256, const gitprojects::Package& package, bool verified);
    void checkingChanged();
    void errorChanged();
    /// What was done, or could not be, for the history.
    void done(const HistoryRun& run);

 private:
    /// Makes the lists from the record, the user's folders and what is known of the system's.
    void list();
    /// Looks through the system's folders in the background, and lists again when done.
    void scanSystem();
    void setError(const QString& error);
    /// Ends the download that is running because of `error`, which the history gets too.
    void fail(const QString& error);
    void setSubject(const QString& subject);
    bool change(const std::function<void(gitprojects::Record&)>& change);
    /// Changes the entry of the program at `path`, if there is one.
    bool changeEntry(const QString& path, const std::function<void(gitprojects::Binary&)>& change);
    void onUnpacked(const binaries::Contents& contents);
    /// Puts programs in place and records them. The files that are replaced stay if it fails.
    void put(const QList<std::pair<QString, gitprojects::Binary>>& files);
    /// Makes a package of the programs. `files` are where they are now and what they are called.
    void wrap(const QList<std::pair<QString, gitprojects::Package::Program>>& files);
    /// The newest release of the project `binary` is from, as far as it is known.
    const appimage::Release* newest(const gitprojects::Binary& binary) const;
    void discard();

    ReleaseChecker m_checker;
    AssetDownload m_download;
    FileScanner m_scan;
    CacheFolder m_cache{QStringLiteral("binaries")};
    QFutureWatcher<binaries::Contents> m_reading;
    QFutureWatcher<std::expected<QByteArray, QString>> m_wrapping;
    gitprojects::Package m_package;  ///< the one that is made or updated; without a name when none is
    QString m_packagePath;
    QList<BinaryItem> m_tracked;
    QList<BinaryItem> m_untracked;
    /// What takes a while to find out, so is not done on the GUI thread.
    struct System {
        QList<binaries::Found> strays;  ///< in the system's folders, owned by no package
        QSet<QString> python;           ///< in any bin folder, a Python package's
    };

    QFutureWatcher<System> m_scanning;
    QList<binaries::Found> m_system;  ///< in the system's folders, owned by no package
    QSet<QString> m_python;           ///< not listed as untracked
    bool m_scanned = false;           ///< before that, untracked programs can't be told apart
    bool m_scanAgain = false;         ///< asked for while a scan was running
    QString m_subject;
    QString m_error;
    BinaryReview m_review;
    binaries::Contents m_contents;
    gitprojects::Binary m_pending;            ///< what is the same for all programs of the download
    QList<gitprojects::Binary> m_updating;    ///< what the download replaces; empty when it is reviewed
    QString m_repo;                           ///< of the download
    QString m_work;                           ///< its folder, while there is one
    int m_count     = 0;
    QString m_sha256;         ///< of the download
    bool m_verified = false;  ///< the download was compared with a checksum
};
