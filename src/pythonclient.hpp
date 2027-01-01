// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonpackages.hpp"
#include "pythonchanges.hpp"
#include "pythonchecks.hpp"
#include "pythonenvironments.hpp"
#include "pythonindex.hpp"
#include "pythonupdates.hpp"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <atomic>

/// The Python packages that pacman did not install, and what could be done with them. Changes nothing itself.
class PythonClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)
    /// Goes up with every change of the list.
    Q_PROPERTY(int revision READ revision NOTIFY changed FINAL)
    Q_PROPERTY(int count READ count NOTIFY changed FINAL)
    Q_PROPERTY(QList<PythonUpdate> updates READ updates NOTIFY updatesChanged FINAL)
    Q_PROPERTY(int updateCount READ updateCount NOTIFY updatesChanged FINAL)
    Q_PROPERTY(bool checkingUpdates READ checkingUpdates NOTIFY checkingUpdatesChanged FINAL)
    /// The tools that could not say whether there are updates: "pip", "pipx", "uv" or "git".
    Q_PROPERTY(QStringList updateFailures READ updateFailures NOTIFY checkingUpdatesChanged FINAL)
    /// New apps are installed with uv.
    Q_PROPERTY(bool uvAvailable READ uvAvailable NOTIFY uvAvailableChanged FINAL)
    /// Where the user's own code is, which is looked through for what it imports.
    Q_PROPERTY(QStringList codeFolders READ codeFolders NOTIFY codeFoldersChanged FINAL)
    /// How many files with Python code are in those.
    Q_PROPERTY(int codeCount READ codeCount NOTIFY codeChanged FINAL)
    /// False when there was too much to look through all of it.
    Q_PROPERTY(bool codeComplete READ codeComplete NOTIFY codeChanged FINAL)
    Q_PROPERTY(PythonIndex* index READ index CONSTANT FINAL)
    /// Reports of malware, and how old the newest versions are.
    Q_PROPERTY(PythonChecks* checks READ checks CONSTANT FINAL)
    /// The environments of projects.
    Q_PROPERTY(PythonEnvironments* environments READ environments CONSTANT FINAL)

 public:
    explicit PythonClient(QObject* parent = nullptr);
    ~PythonClient() override;

    bool loading() const { return m_scanning.isRunning(); }
    int revision() const { return m_revision; }
    int count() const { return static_cast<int>(m_packages.size()); }

    QList<PythonPackage> packages() const { return m_packages; }
    QList<PythonUpdate> updates() const { return m_updates; }
    int updateCount() const { return static_cast<int>(m_updates.size()); }
    bool checkingUpdates() const { return m_checkAfter || m_checker.running(); }
    QStringList updateFailures() const { return m_checker.failed(); }
    const python::Latest& latest() const { return m_checker.latest(); }
    bool uvAvailable() const { return m_uvAvailable; }
    QStringList codeFolders() const { return m_codeFolders; }
    int codeCount() const { return m_codeCount; }
    bool codeComplete() const { return m_code.complete; }
    /// The folders that were chosen before, without reading anything yet.
    void setCodeFolders(const QStringList& folders);
    Q_INVOKABLE void addCodeFolder(const QUrl& folder);
    Q_INVOKABLE void removeCodeFolder(const QString& folder);
    /// Paths as people write them, with ~ for the home folder.
    Q_INVOKABLE QStringList shortPaths(const QStringList& paths) const;
    PythonIndex* index() { return &m_index; }
    PythonEnvironments* environments() { return &m_environments; }
    PythonChecks* checks() { return &m_checks; }

    /// Asks for newer versions once the packages are read, unless that was done in the last hour.
    Q_INVOKABLE void checkUpdates(bool again = false);

    /// The packages of one kind: "" for all of them, "apps", "libraries", "leftover", "stranded"
    /// or "hiding"; of those, the ones with `query` in their name, summary or commands.
    Q_INVOKABLE QList<PythonPackage> list(const QString& kind, const QString& query) const;
    Q_INVOKABLE int countOf(const QString& kind) const;
    /// What those take up together.
    Q_INVOKABLE qint64 sizeOf(const QString& kind) const;
    /// `name` is empty if there is none.
    Q_INVOKABLE PythonPackage package(const QString& key) const;

    /// What removing these does to the others.
    Q_INVOKABLE PythonRemoval removal(const QStringList& keys) const { return python::removal(m_packages, keys); }
    Q_INVOKABLE bool canRemove(const QString& key) const;
    /// Whether uv can take over an app from pip.
    Q_INVOKABLE bool canMove(const QString& key) const { return python::canMove(package(key), m_packages); }
    /// Whether it can be installed again for the current Python.
    Q_INVOKABLE bool canRepair(const QString& key) const { return python::canRepair(package(key), m_packages); }
    /// Why it can't be removed, unless that is because it takes root.
    Q_INVOKABLE QString obstacle(const QString& key) const;

    /// The app, or the environment of a project, that `key` stands for: only its key, its name, its
    /// origin ("project" for those), and what an app was asked for with.
    PythonPackage host(const QString& key) const;
    /// Whether packages can be put into the environment of this app or project.
    Q_INVOKABLE bool canExtend(const QString& key) const { return python::fixedReason(package(key)) == python::Fixed::No || m_environments.canChange(key); }
    /// Whether that one can be taken out of there.
    bool canTake(const QString& key, const QString& name) const;
    /// Whether that one can be. uv also takes what is there for others already, pipx does not.
    bool canAdd(const QString& key, const QString& name) const;
    /// Why not, unless that is because it takes root or does not work.
    Q_INVOKABLE QString fixedReason(const QString& key) const;
    /// Everything in there; empty until it is read in full.
    [[nodiscard]] QList<PythonPart> parts(const QString& key) const;
    /// What is in there under that name. `name` is empty if there is none.
    Q_INVOKABLE PythonPart part(const QString& key, const QString& name) const;

    /// The same in words, for all that is about to be removed. Some of them come back at once if `replaced`.
    QString consequences(const QStringList& keys, bool replaced = false) const;

    /// The user's working copy of a package, by its name on the index. `name` is empty if there is none.
    Q_INVOKABLE PythonPackage installed(const QString& name) const;

    /// Reads everything again in the background.
    Q_INVOKABLE void refresh();
    void clear();

    /// A warning about those of `releases` that are reported as malware, and a note about those
    /// that came out only now. `releases` is what would be installed, as far as that is known.
    QStringList warnings(const QList<python::Release>& releases) const;
    /// What updating the packages does, in words.
    QString updateConsequences(const QStringList& keys) const;

 signals:
    void loadingChanged();
    void changed();
    void updatesChanged();
    void checkingUpdatesChanged();
    void uvAvailableChanged();
    void codeFoldersChanged();
    void codeChanged();

 private:
    void startCheck();
    void collectUpdates();
    void collectOffered();
    void changeCodeFolders(const QStringList& folders);
    void setPackages(const QList<PythonPackage>& packages);

    struct Scanned {
        QList<PythonPackage> packages;
        python::Code code;
    };

    QFutureWatcher<Scanned> m_scanning;
    std::atomic<bool> m_stopping = false;
    QStringList m_codeFolders;
    python::Code m_code;  ///< kept, so that only what changed is read again
    int m_codeCount = 0;
    PythonUpdates m_checker;
    PythonIndex m_index;
    PythonEnvironments m_environments;
    PythonChecks m_checks;
    QList<PythonUpdate> m_updates;
    QElapsedTimer m_sinceCheck;
    bool m_checkAfter  = false;  ///< once the packages are read
    bool m_uvAvailable = false;
    QList<PythonPackage> m_packages;
    int m_revision = 0;
    bool m_again   = false;  ///< asked for while it was running
    bool m_dropped = false;  ///< turned off while it was running
};
