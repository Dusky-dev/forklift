// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "clones.hpp"
#include "gitprojects.hpp"
#include "history.hpp"

#include <QHash>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <functional>
#include <optional>

/// One clone, as the Git page lists it.
struct CloneItem {
    Q_GADGET
    QML_VALUE_TYPE(cloneItem)
    Q_PROPERTY(QString path MEMBER path FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString location MEMBER location FINAL)
    Q_PROPERTY(QUrl folder MEMBER folder FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString branch MEMBER branch FINAL)
    Q_PROPERTY(bool known MEMBER known FINAL)
    Q_PROPERTY(bool missing MEMBER missing FINAL)
    Q_PROPERTY(bool follows MEMBER follows FINAL)
    Q_PROPERTY(int behind MEMBER behind FINAL)
    Q_PROPERTY(int ahead MEMBER ahead FINAL)
    Q_PROPERTY(int changed MEMBER changed FINAL)
    Q_PROPERTY(QString problem MEMBER problem FINAL)
    Q_PROPERTY(bool made MEMBER made FINAL)
    Q_PROPERTY(bool busy MEMBER busy FINAL)

 public:
    QString path;
    QString name;      ///< of the folder
    QString location;  ///< the path for display
    QUrl folder;       ///< for the file manager
    QString page;      ///< "github.com/owner/repo"
    QString branch;    ///< empty when none is checked out
    bool known   = false;  ///< git was asked about it already
    bool missing = false;  ///< the folder is gone, or no clone any more
    bool follows = false;  ///< the branch follows one of the project
    int behind   = 0;      ///< new commits of the project
    int ahead    = 0;      ///< commits of the user
    int changed  = 0;      ///< files with changes that are not committed
    QString problem;       ///< why it could not be checked; empty when it could
    bool made = false;     ///< Forklift cloned it, the user did not add a folder of theirs
    bool busy = false;     ///< it is being updated, or waits for that

    bool operator==(const CloneItem&) const = default;
};

/// Clones of git projects in folders the user picked, kept up to date with the branch each
/// one follows.
///
/// The folders belong to the user. An update only ever moves the branch forward
/// (`git merge --ff-only`): commits of the user, changed files and files git does not know
/// are never replaced; when one is in the way, nothing is changed and the user is told.
///
/// Git runs with the configuration of the user, so that their logins and filters work, but
/// without hooks and without asking for a password. One git runs at a time; what the user
/// asks for goes before the checks.
class CloneClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// Whether cloned folders are listed and checked for new commits; off unless turned on or clones are there already.
    Q_PROPERTY(bool tracking READ tracking WRITE setTracking NOTIFY trackingChanged FINAL)
    /// Sorted by name.
    Q_PROPERTY(QList<CloneItem> clones READ clones NOTIFY changed FINAL)
    /// How many can be updated.
    Q_PROPERTY(int updateCount READ updateCount NOTIFY changed FINAL)
    /// Name of what is being cloned or updated; empty when nothing is.
    Q_PROPERTY(QString subject READ subject NOTIFY activityChanged FINAL)
    Q_PROPERTY(bool updating READ updating NOTIFY activityChanged FINAL)
    /// Files are being replaced, which is not interrupted.
    Q_PROPERTY(bool stoppable READ stoppable NOTIFY activityChanged FINAL)
    /// How much of the download is there, in percent; -1 when that is not known.
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged FINAL)
    Q_PROPERTY(bool checking READ checking NOTIFY activityChanged FINAL)
    /// Where the last clone went, for display.
    Q_PROPERTY(QString lastFolder READ lastFolder NOTIFY lastFolderChanged FINAL)
    /// Why the last action failed; empty after a success.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged FINAL)

 public:
    explicit CloneClient(QObject* parent = nullptr);
    ~CloneClient() override;

    bool tracking() const { return m_tracking; }
    /// Turned off, the list is empty and nothing is asked. The folders and their record stay.
    void setTracking(bool tracking);
    QList<CloneItem> clones() const { return m_clones; }
    int updateCount() const;
    QString subject() const;
    bool updating() const;
    bool stoppable() const { return !m_replacing; }
    int progress() const { return m_progress; }
    bool checking() const;
    QString lastFolder() const;
    QString error() const { return m_error; }

    /// Whether the project `link` names can be cloned.
    Q_INVOKABLE bool usable(const QString& link) const;
    /// Where clone() would put it, for display; empty when one of the two is not usable.
    Q_INVOKABLE QString target(const QString& link, const QString& folder) const;
    /// What a folder dialog answered, for display.
    Q_INVOKABLE QString folderText(const QUrl& folder) const;

    /// Clones the project `link` names into a new folder in `folder`.
    Q_INVOKABLE void clone(const QString& link, const QString& folder);
    /// Lists a clone the user has already.
    Q_INVOKABLE void add(const QUrl& folder);
    /// Fetches the newest commits and moves the branch to them if nothing is in the way.
    Q_INVOKABLE void update(const QString& path);
    Q_INVOKABLE void updateAll();
    /// Takes a clone off the list. With `trash`, a folder that Forklift made goes to the trash.
    Q_INVOKABLE void remove(const QString& path, bool trash);
    /// Looks for new commits. Without `now`, only when the last look was some hours ago.
    Q_INVOKABLE void checkUpdates(bool now = true);
    /// Reads how the clones stand without asking the network.
    Q_INVOKABLE void refresh();
    /// Stops the clone or update that is running, and drops those that wait.
    Q_INVOKABLE void stop();
    Q_INVOKABLE void clearError();

 signals:
    void trackingChanged();
    void changed();
    void activityChanged();
    void progressChanged();
    void lastFolderChanged();
    void errorChanged();
    /// What was done, or could not be, for the history.
    void done(const HistoryRun& run);

 private:
    struct Job {
        enum class Kind : std::uint8_t { Refresh,
            Check,
            Add,
            Update,
            Clone };
        Kind kind = Kind::Refresh;
        QString path;
        QString url{};

        /// The user asked for it and waits.
        [[nodiscard]] bool wanted() const { return kind >= Kind::Add; }
        bool operator==(const Job&) const = default;
    };
    struct Answer {
        bool ok = false;
        QString output;
        QString messages;
    };
    struct Known {
        clones::State state;
        QString problem;
    };

    void setError(const QString& error);
    /// Says why the clone or update of `path` did not work out, here and in the history.
    void fail(const QString& path, const QString& error);
    /// For the history, from the record.
    [[nodiscard]] HistoryItem historyItem(const QString& path) const;
    bool change(const std::function<void(gitprojects::Record&)>& change);
    void queue(const Job& job);
    void next();
    void finish();
    /// Runs git in `directory`, or nowhere in particular, and passes on how it went, unless it was stopped.
    void git(const QString& directory, const QStringList& arguments, std::function<void(const Answer&)> done, int timeout = 0);
    void terminate();
    void check(const QString& path);
    void readStatus(const QString& path, std::function<void(bool)> done);
    void startAdd(const Job& job);
    void startClone(const Job& job);
    void startUpdate(const QString& path);
    void forward(const QString& path);
    void rebuild();
    const Job* wantedJob() const;
    void setProgress(int progress);

    QList<CloneItem> m_clones;
    QHash<QString, Known> m_known;
    QList<Job> m_waiting;
    std::optional<Job> m_current;
    QProcess* m_process = nullptr;
    bool m_stopped      = false;  ///< the process was told to end
    bool m_replacing    = false;
    bool m_tracking     = false;
    int m_progress      = -1;
    QString m_error;
};
