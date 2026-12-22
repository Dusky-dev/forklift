// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gitprojects.hpp"
#include "releasechecker.hpp"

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

/// Projects on GitHub, Codeberg and GitLab.com that the user follows without installing
/// anything from them: only their newest release is looked up. Apps that were installed
/// from such a project are not in here but with AppImageClient.
///
/// The record is a small file of the user. It is read again before every change, so that
/// two windows do not undo each other's work.
class GitClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// Sorted by name.
    Q_PROPERTY(QList<GitProject> projects READ projects NOTIFY projectsChanged FINAL)
    /// How many projects have a release the user has not seen.
    Q_PROPERTY(int newsCount READ newsCount NOTIFY projectsChanged FINAL)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged FINAL)
    /// Why the last action failed; empty after a success.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged FINAL)

 public:
    explicit GitClient(QObject* parent = nullptr);

    QList<GitProject> projects() const { return m_projects; }
    int newsCount() const;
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
    Q_INVOKABLE void clearError();

 signals:
    void projectsChanged();
    void checkingChanged();
    void errorChanged();

 private:
    void setError(const QString& error);
    /// Applies `change` to the record on disk.
    void change(const std::function<void(QList<gitprojects::Project>&)>& change);

    ReleaseChecker m_checker;
    QList<GitProject> m_projects;
    QString m_error;
};
