// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonremoval.hpp"
#include "pythonrequirements.hpp"

#include <QByteArray>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <functional>

/// A Python environment of a project of the user: a folder like ".venv".
struct PythonEnvironment {
    Q_GADGET
    QML_VALUE_TYPE(pythonEnvironment)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString project MEMBER project FINAL)
    Q_PROPERTY(QString manager MEMBER manager FINAL)
    Q_PROPERTY(QString python MEMBER python FINAL)
    Q_PROPERTY(bool working MEMBER working FINAL)
    Q_PROPERTY(QStringList lists MEMBER lists FINAL)
    Q_PROPERTY(QStringList foreign MEMBER foreign FINAL)
    Q_PROPERTY(QList<PythonPart> inside MEMBER inside FINAL)
    Q_PROPERTY(QList<PythonLink> unmet MEMBER unmet FINAL)
    Q_PROPERTY(QList<PythonListed> listed MEMBER listed FINAL)
    Q_PROPERTY(int count MEMBER count FINAL)
    Q_PROPERTY(qint64 size MEMBER size FINAL)
    Q_PROPERTY(qint64 shared MEMBER shared FINAL)
    Q_PROPERTY(qint64 used MEMBER used FINAL)
    Q_PROPERTY(bool managed MEMBER managed FINAL)
    Q_PROPERTY(bool gone MEMBER gone FINAL)

 public:
    QString key;      ///< its folder
    QString name;     ///< of the project, or of the folder when that says more
    QString project;  ///< the folder of the project; empty when it is not known
    QString manager;  ///< what looks after it: "uv", "poetry", "pdm", "pipenv", "hatch", or "pip" for nothing but pip or uv pip
    QString python;   ///< such as "3.14"
    bool working = false;  ///< its Python is still there
    QStringList lists;     ///< files of the project that name what it needs
    QStringList foreign;   ///< what is in the folder and not part of an environment
    QList<PythonPart> inside;  ///< empty until it is read in full
    QList<PythonLink> unmet;   ///< what is missing in there, or does not fit
    QList<PythonListed> listed;  ///< what requirements.txt and files like it ask for; empty until it is read in full
    int count     = 0;     ///< packages
    qint64 size   = 0;
    qint64 shared = 0;     ///< the part of it that is also somewhere else, as in the cache of uv
    qint64 used   = 0;     ///< the last sign of use, in seconds since the epoch
    bool managed  = false; ///< the user chose it, so it may be changed
    bool gone     = false; ///< there is no environment in that folder any more

    bool operator==(const PythonEnvironment&) const = default;
};

namespace python {

/// Something a project asks for in its pyproject.toml.
struct Declared {
    QString id;         ///< normalized name
    QString specifier;  ///< the versions it takes; empty for any
    QStringList where;  ///< what tells `uv remove` the list it is on; empty for the main one
};
QList<Declared> declaredIn(const QByteArray& pyproject);

/// The environments below `folders`. Hidden folders are only looked into with `everywhere`,
/// and then neither is what is on the network. Leaves out links and `skipped`. Counts the
/// folders it looked at in `looked`.
QStringList findEnvironments(const QStringList& folders, bool everywhere, const QSet<QString>& skipped, const std::function<bool()>& stopped, std::atomic<int>* looked = nullptr);

/// What can be said about the environment in the folder `path`; with `full` also what is inside.
/// Runs nothing.
PythonEnvironment readEnvironment(const QString& path, bool full);

/// What to change in one.
struct ProjectChange {
    PythonEnvironment environment;
    QStringList add;     ///< "rich" or "black[d]"
    QStringList remove;  ///< normalized names
    QHash<QString, QString> update;  ///< the newest versions by normalized name
    QString constraintsFile;         ///< the path of a file with environmentConstraints()
};

/// The commands for that.
QList<Run> projectRuns(const ProjectChange& change);

/// What requirements.txt, or a file like it, asks for instead of `version` of a package, such as
/// "requirements.txt asks for <14". Empty when that version will do.
QString askedInsteadOf(const PythonEnvironment& environment, const QString& id, const QString& version);

/// How the package compares with those files when `newest` is out; empty for no update.
PythonStanding standing(const PythonEnvironment& environment, const QString& id, const QString& newest);

/// The build of a package that is not the one from PyPI: "cu134" for version "2.15.0+cu134".
QString specialBuild(const QString& version);

/// `changing`, and what nothing but these needs. What those ask for does not matter for them: uv
/// looks at it itself, in the version that comes along.
QStringList goingAlong(const PythonEnvironment& environment, const QStringList& changing);

/// What the packages that stay in there ask of one another, that special builds stay, and the project's requirements.txt of
/// what does not change, for a constraints file.
QByteArray environmentConstraints(const PythonEnvironment& environment, const QStringList& changing);

/// What the list shows of them, to keep for the next start. Not what is inside.
QByteArray saveEnvironments(const QList<PythonEnvironment>& environments);
QList<PythonEnvironment> loadEnvironments(const QByteArray& saved);

}  // namespace python

/// Finds the environments of projects, and knows which of them the user wants to manage.
class PythonEnvironments : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)
    /// The search through the home folder is running.
    Q_PROPERTY(bool searching READ searching NOTIFY loadingChanged FINAL)
    /// That search was done, and what it found is in the list.
    Q_PROPERTY(bool searched READ searched NOTIFY loadingChanged FINAL)
    /// How many folders it has looked at.
    Q_PROPERTY(int looked READ looked NOTIFY lookedChanged FINAL)
    Q_PROPERTY(QList<PythonEnvironment> list READ list NOTIFY changed FINAL)
    /// Goes up with every change of the list or the updates.
    Q_PROPERTY(int revision READ revision NOTIFY changed FINAL)
    /// The environment that is asked for newer versions.
    Q_PROPERTY(QString checking READ checking NOTIFY changed FINAL)

 public:
    explicit PythonEnvironments(QObject* parent = nullptr);
    ~PythonEnvironments() override;

    bool loading() const { return m_reading.isRunning(); }
    bool searching() const { return loading() && m_everywhere; }
    bool searched() const { return m_searched; }
    int looked() const { return m_looked.load(); }
    int revision() const { return m_revision; }
    QString checking() const { return m_checking; }
    QList<PythonEnvironment> list() const { return m_list; }

    /// The ones that were chosen before, without reading anything yet.
    void setManaged(const QStringList& paths) { m_managed = paths; }
    QStringList managed() const { return m_managed; }
    /// The ones a search through the home folder found before, without reading anything yet.
    void setFound(const QStringList& paths) { m_found = paths; }
    QStringList found() const { return m_found; }
    /// What was listed last time, which is shown until something is read again.
    void setSaved(const QByteArray& saved) { m_list = m_saved = python::loadEnvironments(saved); }
    QByteArray saved() const { return python::saveEnvironments(m_saved); }

    /// Looks for them in `folders`, those with the user's code, and reads the known ones again.
    void refresh(const QStringList& folders);
    Q_INVOKABLE void searchHome();
    Q_INVOKABLE void stop();
    void clear();

    Q_INVOKABLE PythonEnvironment environment(const QString& key) const;
    /// Reads one again, with what is inside.
    Q_INVOKABLE void open(const QString& key);
    Q_INVOKABLE void manage(const QString& key, bool managed);
    /// Takes the folder of an environment, or of a project that has one.
    Q_INVOKABLE void addFolder(const QUrl& folder);
    /// Moves the folder of the environment to the trash, and nothing else of the project.
    Q_INVOKABLE void moveToTrash(const QString& key);

    /// What is in there under that name. `name` is empty if there is none.
    PythonPart part(const QString& key, const QString& name) const;
    Q_INVOKABLE bool canChange(const QString& key) const;
    /// Whether a package can be taken out without breaking another one in there.
    Q_INVOKABLE bool canTake(const QString& key, const QString& name) const;

    /// Asks the package index for newer versions of what is in there.
    Q_INVOKABLE void checkUpdates(const QString& key);
    /// Remembers what an update had to leave out, until the next look for updates.
    void setSkipped(const QList<python::Skipped>& skipped);
    /// Whether that was done.
    Q_INVOKABLE bool checked(const QString& key) const { return m_latest.contains(key); }
    /// The newest version of a package in there; empty when it has that, or when that is not known.
    Q_INVOKABLE QString latest(const QString& key, const QString& name) const;
    /// What in there, or in the project's own list, does not take the newest version.
    Q_INVOKABLE QString heldBackBy(const QString& key, const QString& name) const;
    /// How the package and its update compare with files like requirements.txt. That is only for information.
    Q_INVOKABLE PythonStanding standing(const QString& key, const QString& name) const;

 signals:
    void loadingChanged();
    void lookedChanged();
    void changed();
    void managedChanged();
    void foundChanged();
    void savedChanged();
    void notice(const QString& text);

 private:
    void start(bool everywhere);
    void save();

    QFutureWatcher<QList<PythonEnvironment>> m_reading;
    std::atomic<bool> m_stopping = false;
    std::atomic<int> m_looked    = 0;
    QStringList m_folders;
    QStringList m_managed;
    QStringList m_opened;  ///< to be read in full
    QStringList m_found;   ///< by the searches through the home folder, also earlier ones
    QList<PythonEnvironment> m_list;
    QList<PythonEnvironment> m_saved;  ///< the last list, also while the source is off
    QHash<QString, QHash<QString, QString>> m_latest;
    QHash<QString, QHash<QString, python::Skipped>> m_skipped;  ///< by key and name
    QString m_checking;
    int m_revision    = 0;
    bool m_everywhere = false;
    bool m_searched   = false;
    enum class Next : std::uint8_t { Nothing, Refresh, Search } m_next = Next::Nothing;  ///< once this is done
    bool m_dropped    = false;
};
