// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "appimageclient.hpp"
#include "binaryclient.hpp"
#include "cloneclient.hpp"
#include "aurclient.hpp"
#include "catalog.hpp"
#include "filescan.hpp"
#include "flatpakclient.hpp"
#include "gitclient.hpp"
#include "gitupdates.hpp"
#include "installedscan.hpp"
#include "sourceclient.hpp"
#include "packagemodel.hpp"
#include "pendingchanges.hpp"
#include "projectnotes.hpp"
#include "projectpictures.hpp"
#include "pythonclient.hpp"
#include "screenshots.hpp"
#include "neededby.hpp"
#include "history.hpp"
#include "tagstore.hpp"
#include "transaction.hpp"
#include "updatepace.hpp"
#include "updatenotice.hpp"

#include <QFileSystemWatcher>
#include <QObject>
#include <QTemporaryDir>
#include <QProcess>
#include <QSet>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

class IconProvider;
class QQmlEngine;
class QJSEngine;

/// A package that adds something to another one, and what.
struct OptionalDepend {
    Q_GADGET
    QML_VALUE_TYPE(optionalDepend)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString description MEMBER description FINAL)
    Q_PROPERTY(bool installed MEMBER installed FINAL)

 public:
    QString name;
    QString description;
    bool installed = false;  ///< the package, or another one that provides it
};

class Backend : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(PackageModel* packages READ packages CONSTANT FINAL)
    Q_PROPERTY(TagStore* tags READ tags CONSTANT FINAL)
    Q_PROPERTY(UpdatePace* pace READ pace CONSTANT FINAL)
    Q_PROPERTY(AurClient* aur READ aur CONSTANT FINAL)
    Q_PROPERTY(Transaction* transaction READ transaction CONSTANT FINAL)
    /// Programs of the user that are a second copy of what the transaction installs or
    /// removes, each with what starts it. pacman leaves them as they are.
    Q_PROPERTY(QStringList secondCopies READ secondCopies NOTIFY secondCopiesChanged FINAL)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged FINAL)
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged FINAL)
    /// Goes up when an icon that was asked for before may look different now.
    Q_PROPERTY(int iconRevision READ iconRevision NOTIFY iconRevisionChanged FINAL)
    Q_PROPERTY(QList<CuratedSection> curated READ curated NOTIFY curatedChanged FINAL)
    Q_PROPERTY(int curatedCount READ curatedCount NOTIFY curatedChanged FINAL)
    Q_PROPERTY(int updateCount READ updateCount NOTIFY revisionChanged FINAL)
    /// Updates that upgradeAll() leaves out. Empty after a start: updates are wanted unless said otherwise.
    Q_PROPERTY(QStringList skippedUpdates READ skippedUpdates NOTIFY skippedUpdatesChanged FINAL)
    /// AUR updates that are left unticked on the Updates page. After a start only those that wait, see UpdatePace.
    Q_PROPERTY(QStringList skippedAurUpdates READ skippedAurUpdates NOTIFY skippedAurUpdatesChanged FINAL)
    /// Flatpak updates that are left unticked on the Updates page, by ref. Empty after a start.
    Q_PROPERTY(QStringList skippedFlatpakUpdates READ skippedFlatpakUpdates NOTIFY skippedFlatpakUpdatesChanged FINAL)
    Q_PROPERTY(bool checkingUpdates READ checkingUpdates NOTIFY checkingUpdatesChanged FINAL)
    /// The app is new to the user, who has not been through the walkthrough yet.
    Q_PROPERTY(bool walkthroughPending READ walkthroughPending CONSTANT FINAL)
    Q_PROPERTY(bool aurEnabled READ aurEnabled WRITE setAurEnabled NOTIFY aurEnabledChanged FINAL)
    Q_PROPERTY(bool paruAvailable READ paruAvailable NOTIFY paruAvailableChanged FINAL)
    /// cachyos-rate-mirrors is installed; looked up again after every database load
    /// ClamAV is installed; looked up again after every database load
    Q_PROPERTY(bool scannerAvailable READ scannerAvailable NOTIFY revisionChanged FINAL)
    /// Finished files are scanned for malware before they are installed.
    Q_PROPERTY(bool scanFiles READ scanFiles WRITE setScanFiles NOTIFY scanFilesChanged FINAL)
    /// Looks through the installed apps that are not from the repositories again.
    Q_PROPERTY(InstalledScan* installedScan READ installedScan CONSTANT FINAL)
    Q_PROPERTY(bool canRateMirrors READ canRateMirrors NOTIFY revisionChanged FINAL)
    Q_PROPERTY(FlatpakClient* flatpak READ flatpak CONSTANT FINAL)
    Q_PROPERTY(UpdateNotice* updateNotice READ updateNotice CONSTANT FINAL)
    Q_PROPERTY(bool flatpakEnabled READ flatpakEnabled WRITE setFlatpakEnabled NOTIFY flatpakEnabledChanged FINAL)
    Q_PROPERTY(AppImageClient* appImages READ appImages CONSTANT FINAL)
    Q_PROPERTY(bool appImagesEnabled READ appImagesEnabled WRITE setAppImagesEnabled NOTIFY appImagesEnabledChanged FINAL)
    Q_PROPERTY(GitClient* git READ git CONSTANT FINAL)
    Q_PROPERTY(SourceClient* source READ source CONSTANT FINAL)
    Q_PROPERTY(BinaryClient* binaries READ binaries CONSTANT FINAL)
    Q_PROPERTY(CloneClient* clones READ clones CONSTANT FINAL)
    Q_PROPERTY(bool gitEnabled READ gitEnabled WRITE setGitEnabled NOTIFY gitEnabledChanged FINAL)
    Q_PROPERTY(PythonClient* python READ python CONSTANT FINAL)
    Q_PROPERTY(bool moreScreenshots READ moreScreenshots WRITE setMoreScreenshots NOTIFY moreScreenshotsChanged FINAL)
    Q_PROPERTY(int screenshotRevision READ screenshotRevision NOTIFY screenshotRevisionChanged FINAL)
    Q_PROPERTY(bool pythonEnabled READ pythonEnabled WRITE setPythonEnabled NOTIFY pythonEnabledChanged FINAL)
    /// The app was started with an AppImage file to add.
    Q_PROPERTY(bool hasStartupFile READ hasStartupFile NOTIFY startupFileChanged FINAL)
    Q_PROPERTY(QStringList pendingInstall READ pendingInstall NOTIFY pendingChanged FINAL)
    Q_PROPERTY(QStringList pendingRemove READ pendingRemove NOTIFY pendingChanged FINAL)
    /// AUR packages to build; each one is reviewed before it is built.
    Q_PROPERTY(QList<AurPackage> pendingAur READ pendingAur NOTIFY pendingChanged FINAL)
    Q_PROPERTY(QList<PendingFlatpak> pendingFlatpak READ pendingFlatpak NOTIFY pendingChanged FINAL)
    /// The updates of what is on the Git page, for the Updates page.
    Q_PROPERTY(GitUpdates* gitUpdates READ gitUpdates CONSTANT FINAL)
    Q_PROPERTY(ProjectNotes* notes READ notes CONSTANT FINAL)
    /// Python updates that are ticked on the Updates page, by the key of the package.
    Q_PROPERTY(QStringList chosenPythonUpdates READ chosenPythonUpdates NOTIFY chosenPythonUpdatesChanged FINAL)
    /// Python packages to change.
    Q_PROPERTY(QList<PendingPython> pendingPython READ pendingPython NOTIFY pendingChanged FINAL)
    /// What was added and removed, to put removed apps back.
    Q_PROPERTY(History* history READ history CONSTANT FINAL)
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY pendingChanged FINAL)
    /// Installed packages ticked to do something with all of them. Nothing happens to them yet.
    Q_PROPERTY(QStringList marked READ marked NOTIFY markedChanged FINAL)
    Q_PROPERTY(int markedCount READ markedCount NOTIFY markedChanged FINAL)

 public:
    /// When the sources besides the package databases are read and asked for updates.
    enum class Checks : std::uint8_t {
        ByItself,  ///< after every load
        OnRequest,  ///< by checkSources() only
    };

    explicit Backend(IconProvider* icons, Checks checks = Checks::ByItself, QObject* parent = nullptr);
    ~Backend() override;

    static Backend* create(QQmlEngine* qmlEngine, QJSEngine* jsEngine);

    PackageModel* packages() { return &m_packages; }
    const PackageList& packageList() const { return m_list; }
    TagStore* tags() { return &m_tags; }
    History* history() { return &m_history; }
    UpdatePace* pace() { return &m_pace; }
    AurClient* aur() { return &m_aur; }
    Transaction* transaction() { return &m_transaction; }
    QStringList secondCopies() const { return m_secondCopies; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    int revision() const { return m_revision; }
    int iconRevision() const { return m_iconRevision; }
    /// The curated shelves, holding only the names the repositories have.
    QList<CuratedSection> curated() const { return m_curated; }
    int curatedCount() const { return static_cast<int>(m_curated.size()); }
    int updateCount() const { return m_list.upgradableCount(); }
    QStringList skippedUpdates() const { return m_skippedUpdates; }
    /// Leaves an update out, or takes it back in.
    Q_INVOKABLE void toggleUpdate(const QString& name);
    Q_INVOKABLE void skipUpdates(const QStringList& names);
    QStringList skippedAurUpdates() const { return m_skippedAurUpdates; }
    QStringList skippedFlatpakUpdates() const { return m_skippedFlatpakUpdates; }
    Q_INVOKABLE void toggleAurUpdate(const QString& name);
    Q_INVOKABLE void skipAurUpdates(const QStringList& names);
    bool checkingUpdates() const { return m_checkingUpdates; }
    bool walkthroughPending() const { return m_walkthroughPending; }
    void setWalkthroughPending(bool pending) { m_walkthroughPending = pending; }
    /// It is not shown by itself again.
    Q_INVOKABLE void finishWalkthrough();
    bool aurEnabled() const { return m_aurEnabled; }
    void setAurEnabled(bool enabled);
    bool paruAvailable() const { return m_paruAvailable; }
    bool canRateMirrors() const;
    bool scannerAvailable() const { return filescan::available(); }
    bool scanFiles() const { return filescan::enabled(); }
    void setScanFiles(bool enabled);
    InstalledScan* installedScan() { return &m_installedScan; }
    /// Starts that scan now.
    Q_INVOKABLE void scanInstalled();
    /// How old something that came out lately is, such as "5 hours old"; empty when it is not
    /// that new. `since` is in seconds since the epoch.
    Q_INVOKABLE static QString youngAge(qint64 since) { return pkgscan::youngAge(since, QDateTime::currentDateTimeUtc()); }
    /// Opens the page of VirusTotal about a file with this SHA-256. The file stays here.
    Q_INVOKABLE static void openVirusTotal(const QString& sha256);
    /// The same for a file, whose checksum is worked out first.
    Q_INVOKABLE void openVirusTotalFor(const QString& path);
    FlatpakClient* flatpak() { return &m_flatpak; }
    bool flatpakEnabled() const { return m_flatpakEnabled; }
    void setFlatpakEnabled(bool enabled);
    UpdateNotice* updateNotice() { return &m_updateNotice; }
    AppImageClient* appImages() { return &m_appImages; }
    bool appImagesEnabled() const { return m_appImagesEnabled; }
    void setAppImagesEnabled(bool enabled);
    GitClient* git() { return &m_git; }
    GitUpdates* gitUpdates() { return &m_gitUpdates; }
    ProjectNotes* notes() { return &m_notes; }
    SourceClient* source() { return &m_source; }
    BinaryClient* binaries() { return &m_binaries; }
    CloneClient* clones() { return &m_clones; }
    bool gitEnabled() const { return m_gitEnabled; }
    void setGitEnabled(bool enabled);
    PythonClient* python() { return &m_python; }
    bool pythonEnabled() const { return m_pythonEnabled; }
    bool moreScreenshots() const { return m_moreScreenshots; }
    void setMoreScreenshots(bool enabled);
    int screenshotRevision() const { return m_screenshotRevision; }
    void setPythonEnabled(bool enabled);
    /// Downloads package number `file` of what a link led to, for a review.
    Q_INVOKABLE void fetchOffered(int file);
    /// Downloads program number `file` of what a link led to, for a review.
    Q_INVOKABLE void fetchProgram(int file);
    /// Deletes a program of the system that no package owns, right after the password: the user
    /// has seen which one, see BinaryClient::strayFacts().
    Q_INVOKABLE void removeStray(const QString& path);
    /// The program at `path` is from what a link led to, in files like program number `file`.
    Q_INVOKABLE void linkProgram(const QString& path, int file);
    /// Downloads the source code of what a link led to, for a review of its recipe.
    Q_INVOKABLE void fetchSource();
    /// Installs the package that was reviewed, after one more confirmation.
    Q_INVOKABLE void installReviewed(const QStringList& strays = {});
    /// The page of a package or a recipe under review is shown, or gone. What is still being built
    /// or installed is kept until that has finished.
    Q_INVOKABLE void openPackageReview();
    Q_INVOKABLE void leavePackageReview();
    Q_INVOKABLE void openRecipe();
    Q_INVOKABLE void leaveRecipe();
    bool hasStartupFile() const { return !m_startupFile.isEmpty(); }
    void setStartupFile(const QUrl& file) { m_startupFile = file; }
    /// The file from the command line; handed out once.
    Q_INVOKABLE QUrl takeStartupFile();

    QStringList pendingInstall() const { return m_pending.install; }
    QStringList pendingRemove() const { return m_pending.remove; }
    QList<AurPackage> pendingAur() const { return m_pending.aur; }
    QList<PendingFlatpak> pendingFlatpak() const { return m_pending.flatpak; }
    QList<PendingPython> pendingPython() const { return m_pending.python; }
    int pendingCount() const { return m_pending.count(); }
    /// Screenshots for an app that came without any, as far as they are known by now:
    /// "urls", and "from" saying where they are from. Ask again when screenshotRevision changes.
    Q_INVOKABLE QVariantMap findScreenshots(const QString& name, const QString& title, const QString& url, bool fromReadme, int revision);
    Q_INVOKABLE bool isPending(const QString& name) const;
    Q_INVOKABLE void togglePending(const QString& name);
    /// Adds an AUR package for building, or one that is installed or in a repository like any other package.
    Q_INVOKABLE bool isAurPending(const QString& name) const;
    Q_INVOKABLE void toggleAurPending(const AurPackage& pkg);
    /// Adds many at once: the installed ones for removal, or the others for installing.
    /// `copy` is the installed copy to remove; without it the app `id` is to be installed.
    Q_INVOKABLE bool isFlatpakPending(const QString& id, const QString& copy) const;
    Q_INVOKABLE void toggleFlatpakPending(const QString& id, const QString& copy);
    /// Prepares every pending Flatpak change as one operation.
    Q_INVOKABLE void applyPendingFlatpak();
    /// Puts Python packages among the pending changes with an action of PendingPython, or
    /// takes them off again when it is empty.
    Q_INVOKABLE void setPythonPending(const QStringList& keys, const QString& action);
    /// Puts the app that was looked up among those to install.
    Q_INVOKABLE void queuePythonApp(const PythonProject& project);
    /// Puts a package that was looked up among those to put into the environment of the app `key`.
    Q_INVOKABLE void addToPythonApp(const QString& key, const PythonProject& project);
    /// The same for taking out one that was put in, by its name.
    Q_INVOKABLE void takeFromPythonApp(const QString& key, const QString& name);
    /// The same for the newest version of one in the environment of a project.
    Q_INVOKABLE void updateInPythonProject(const QString& key, const QString& name);
    /// The keys of the updates that are ticked. Those that can break something are not at first.
    QStringList chosenPythonUpdates() const;
    Q_INVOKABLE void choosePythonUpdates(const QStringList& keys, bool chosen);
    Q_INVOKABLE void updatePython(const QStringList& keys);
    /// Prepares all of them as one operation.
    Q_INVOKABLE void applyPendingPython();
    Q_INVOKABLE void queueMany(const QStringList& names, bool installed);
    Q_INVOKABLE void clearPending();
    /// What is started until endQueue() is of one queue, which the history shows as one entry.
    Q_INVOKABLE void beginQueue();
    Q_INVOKABLE void endQueue() { m_queue = 0; }

    /// A removed app is installed again. The revisions only make a binding ask again.
    Q_INVOKABLE bool isBack(const HistoryItem& item, int packages, int flatpaks, int python) const;
    /// What to say of a removed Python package that is not back, while a copy of its name is
    /// installed elsewhere; empty when there is none.
    Q_INVOKABLE QString otherCopy(const HistoryItem& item, int python) const;
    /// It is among the pending changes, to be installed.
    Q_INVOKABLE bool isReturning(const HistoryItem& item) const;
    /// Puts removed apps among the pending changes, without those that are there or installed
    /// already. One that no repository has is looked up in the AUR first.
    Q_INVOKABLE void putBack(const QList<HistoryItem>& items);
    /// Takes one off the pending changes again.
    Q_INVOKABLE void keepRemoved(const HistoryItem& item);
    /// Leads to aurPackageFound() for a package that is not installed.
    Q_INVOKABLE void findInAur(const QString& name);
    /// Prepares every pending change of the repositories as one operation. The AUR packages are
    /// not part of it, as each of them is reviewed first.
    Q_INVOKABLE void applyPending();

    QStringList marked() const { return m_marked; }
    int markedCount() const { return static_cast<int>(m_marked.size()); }
    Q_INVOKABLE bool isMarked(const QString& name) const { return m_marked.contains(name); }
    Q_INVOKABLE void toggleMarked(const QString& name);
    Q_INVOKABLE void mark(const QStringList& names);
    Q_INVOKABLE void clearMarked();
    /// Adds what is marked to the pending removals.
    Q_INVOKABLE void removeMarked();

    /// Starts an installed app by its menu entry, see PackageRelations::menuEntry.
    Q_INVOKABLE void launch(const QString& menuEntry);
    /// Starts one installed Flatpak app, named by its `key`.
    Q_INVOKABLE void launchFlatpak(const QString& key);

    /// Re-reads the pacman databases and the AppStream catalog in the background.
    Q_INVOKABLE void reload();
    /// Reads every source that is turned on and looks for updates.
    void checkSources();
    /// Everything known about one package. `name` is empty if it is not in the databases.
    Q_INVOKABLE Package package(const QString& name) const;

    Q_INVOKABLE QList<OptionalDepend> optionalDepends(const QString& name) const;
    /// What needed a dependency before and no longer does, see NeededBy.
    Q_INVOKABLE QStringList formerNeeders(const QString& name) const { return m_neededBy.former(name); }
    /// Seconds since the epoch, 0 when unknown.
    Q_INVOKABLE qint64 removedAt(const QString& name) const { return m_neededBy.removedAt(name); }
    /// What the package list can be filtered by.
    Q_INVOKABLE QStringList repositories(bool installedOnly) const { return m_list.repositories(installedOnly); }
    Q_INVOKABLE QStringList groups(bool installedOnly) const { return m_list.groups(installedOnly); }
    Q_INVOKABLE int typeCount(PackageFilter::Type type) const;

    Q_INVOKABLE void install(const QString& name);
    Q_INVOKABLE void remove(const QString& name);
    /// Removes installed packages after the usual review.
    Q_INVOKABLE void removeMany(const QStringList& names);
    /// Records that an installed package was wanted for itself, or only for others.
    Q_INVOKABLE void markExplicit(const QString& name);
    /// `requiredBy` and `optionalFor` are the installed packages that need it, see PackageRelations.
    Q_INVOKABLE void markDependency(const QString& name, const QStringList& requiredBy, const QStringList& optionalFor);
    /// Every update but the skipped ones.
    Q_INVOKABLE void upgradeAll();
    /// Sorts the mirror lists by speed with cachyos-rate-mirrors.
    Q_INVOKABLE void rateMirrors();
    /// Downloads pacman's file lists, which tell what a package would install.
    Q_INVOKABLE void refreshFileLists();
    Q_INVOKABLE void installFromAur(const QString& name);
    /// Builds several reviewed AUR packages in one paru run.
    Q_INVOKABLE void installManyFromAur(const QStringList& names);

    /// Updates every installed Flatpak app and runtime.
    Q_INVOKABLE void updateFlatpaks();
    /// Updates the ticked ones only; false when there was nothing to start.
    Q_INVOKABLE bool updateChosenFlatpaks();
    Q_INVOKABLE void toggleFlatpakUpdate(const QString& ref);
    Q_INVOKABLE void skipFlatpakUpdates(const QStringList& refs);
    /// Sets up Flathub as a system-wide remote.
    Q_INVOKABLE void addFlathub();

 signals:
    void loadingChanged();
    void revisionChanged();
    void iconRevisionChanged();
    void curatedChanged();
    void checkingUpdatesChanged();
    void secondCopiesChanged();
    void skippedUpdatesChanged();
    void skippedAurUpdatesChanged();
    void skippedFlatpakUpdatesChanged();
    void aurEnabledChanged();
    void scanFilesChanged();
    void paruAvailableChanged();
    void flatpakEnabledChanged();
    void appImagesEnabledChanged();
    void gitEnabledChanged();
    void pythonEnabledChanged();
    void moreScreenshotsChanged();
    void screenshotRevisionChanged();
    void chosenPythonUpdatesChanged();
    void startupFileChanged();
    void pendingChanged();
    void markedChanged();
    /// Something the user asked for could not be done, and `text` says why.
    void notice(const QString& text);
    void aurPackageFound(const AurPackage& package);

 private:
    /// Remembers what is installed before the transaction changes it.
    void rememberBefore();
    /// Compares that with what is installed now, for the history. Before m_aur learns about it.
    void recordPackages();
    void recordFlatpaks();
    void recordPython();
    /// Writes down right away that the transaction has ended, and why if it failed.
    void recordEnd(bool success);
    /// What a client did outside of a transaction, as a part of the queue if that is at work.
    void recordDone(HistoryRun run);
    void rememberFlatpaks();
    void rememberPython();
    [[nodiscard]] HistoryItem historyItem(const Package& package, const QStringList& requested) const;
    /// Asks the AUR about `names`; says so when it has none of a name or cannot be asked.
    void lookUpInAur(const QStringList& names, std::function<void(const AurPackage&)> found);
    /// Whether a new operation can start. Says so to the user when another one is not finished.
    bool ready();
    /// An operation that works on what is under review on the page of a package or a recipe.
    static bool isOfReview(Transaction::Kind kind);
    void endPackageReview();
    void endRecipe();
    /// Follows the transaction for secondCopies().
    void keepNotes();
    void findSecondCopies();
    /// Takes off the Flatpak changes that have nothing left to do.
    void prunePendingFlatpak();
    /// Takes off the Python packages that are gone.
    void prunePendingPython();
    void changePythonApp(const QString& key, PendingPython entry, const QString& id);
    void startPython(Transaction::Kind kind, const QList<PlanEntry>& plan, QList<python::Run> runs, const QString& consequences);
    /// Makes a new folder for one Python operation, with the constraints for pip in it.
    QString pythonConstraints(const QStringList& changing);
    void onLoaded(std::expected<catalog::LoadResult, QString> result);
    /// Leads from one step of a source build to the next.
    void connectSource();
    /// The network and subprocess checks that follow a database load.
    void refreshSources();
    /// Has QML ask again for the icons it shows.
    void renewIcons();
    /// Reads the lists of what came from files and projects and looks for newer releases.
    void refreshProjects();
    void checkUpdates();
    void onUpdatesChecked(int exitCode, QProcess::ExitStatus status);
    /// Marks the updates checkupdates last listed again, after the package list was read anew.
    void applyKnownUpdates();
    void markUpdates(const QHash<QString, QString>& newVersions);
    void installMany(const QStringList& names);
    /// What pkglist.yaml suggests to install along with `names`.
    QList<Addon> companionsOf(const QStringList& names) const;
    /// Stores a setting and announces it. Returns false when nothing changed.
    bool store(bool& member, bool value, const QString& key, void (Backend::*changed)());

    /// When what UpdatePace names `key` was last updated, in seconds since 1970; 0 when that is not known.
    [[nodiscard]] qint64 lastUpdate(const QString& key) const;
    /// Unticks the updates that wait from now on, and ticks those of the AUR that are due.
    void holdWaiting();

    PackageList m_list;  ///< the only copy of the package data
    QSet<QString> m_provided;  ///< the installed packages and what they provide
    PackageModel m_packages{m_list};
    TagStore m_tags;
    NeededBy m_neededBy;
    History m_history;
    /// The state before a transaction, until it is known what that changed.
    struct PackagesBefore {
        PackageList list;
        QStringList requested;
        /// What the transaction was to do, and after a failure what to look for.
        QList<HistoryItem> wanted;
        QList<HistoryItem> doubtful;
        qint64 run     = 0;  ///< the entry of the history
        qint64 nextRun = 0;  ///< that of a transaction that began before this was compared
        bool fromAur  = false;  ///< what is new and in no repository was built from the AUR
        bool removing = false;  ///< what is removed without being asked for came along
    };
    std::optional<PackagesBefore> m_packagesBefore;
    /// What a transaction was about to change, and by which key to find it again.
    struct QueuedBefore {
        enum Change { Add,
            Remove,
            Update,
            Keep };  ///< the version stays, as when a package is repaired
        HistoryItem item;
        QString key;
        Change change = Add;
    };
    struct ItemsBefore {
        QList<QueuedBefore> items;
        /// Of the Python environments that change: everything in them, by folder.
        QHash<QString, QList<PythonPart>> environments;
        qint64 run   = 0;
        bool success = true;
    };
    std::optional<ItemsBefore> m_flatpaksBefore;
    std::optional<ItemsBefore> m_pythonBefore;
    QStringList m_updatingPython;  ///< the keys that the running PythonUpdate was given
    QStringList m_updatingFlatpaks;  ///< the refs that the running FlatpakUpdate was given
    qint64 m_queue     = 0;  ///< the entry of the history for the queue that is at work; 0 when none is
    qint64 m_operation = 0;  ///< that of the last transaction
    AurClient m_aur;
    FlatpakClient m_flatpak;
    AppImageClient m_appImages;
    GitClient m_git{&m_list};
    SourceClient m_source{&m_list};
    BinaryClient m_binaries;
    CloneClient m_clones;
    GitUpdates m_gitUpdates{{.appImages = m_appImages, .binaries = m_binaries, .clones = m_clones, .git = m_git, .source = m_source}};
    PythonClient m_python;
    InstalledScan m_installedScan;
    QTimer m_rescan;
    std::unique_ptr<QTemporaryDir> m_pythonScratch;
    QStringList m_flippedPythonUpdates;  ///< ticked or unticked by hand
    Transaction m_transaction;
    QList<PendingFlatpak> m_applyingFlatpaks;  ///< what the running FlatpakApply was given
    bool m_packageLeft = false;                ///< the page of the package that is being installed is gone
    bool m_recipeLeft  = false;                ///< the page of the recipe that is being built is gone
    QStringList m_secondCopies;
    quint64 m_copiesGeneration = 0;
    UpdateNotice m_updateNotice;
    IconProvider* m_icons;
    ProjectPictures m_pictures;
    screenshots::Finder m_screenshots;
    int m_screenshotRevision = 0;
    bool m_moreScreenshots   = true;
    ProjectNotes m_notes;
    QSet<QString> m_fromProjects;  ///< packages that came from a project
    QSettings m_settings;
    UpdatePace m_pace{m_settings, [this](const QString& key) { return lastUpdate(key); }};
    bool m_walkthroughPending{};
    QProcess m_checkUpdates;
    QFileSystemWatcher m_dbWatcher;  ///< notices pacman runs outside of this app
    QTimer m_dbChanged;
    catalog::CuratedList m_curatedList;
    QList<CuratedSection> m_curated;
    QStringList m_skippedUpdates;
    QStringList m_skippedAurUpdates;
    QStringList m_heldAurUpdates;  ///< those that wait, unticked when they began to
    QStringList m_heldGitUpdates;
    QStringList m_skippedFlatpakUpdates;
    QHash<QString, QString> m_newVersions;  ///< name and new version, as checkupdates last listed them
    QString m_error;
    int m_revision         = 0;
    int m_iconRevision     = 0;
    Checks m_checks        = Checks::ByItself;
    bool m_loading         = false;
    bool m_reloadQueued    = false;
    bool m_loadedOnce      = false;
    bool m_checkingUpdates = false;
    bool m_checkOutdated   = false;  ///< the databases were reloaded while checkupdates was running
    bool m_aurEnabled      = false;
    bool m_flatpakEnabled  = false;
    bool m_appImagesEnabled = false;
    bool m_gitEnabled = false;
    bool m_pythonEnabled = false;
    QUrl m_startupFile;
    PendingChanges m_pending;
    QStringList m_marked;
    bool m_paruAvailable   = false;
};
