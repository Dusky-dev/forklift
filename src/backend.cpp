// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend.hpp"
#include "firststart.hpp"
#include "binaries.hpp"
#include "strays.hpp"
#include "pythonrules.hpp"
#include "helper/shared.hpp"
#include "iconprovider.hpp"
#include "icontheme.hpp"
#include "launcher.hpp"
#include "memory.hpp"
#include "process.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QQmlEngine>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

/// Runs on a thread of its own: it reads the databases and the user's folders.
QStringList secondCopiesOf(const QStringList& packages) {
    const auto home = QDir::homePath();
    auto places     = strays::places();
    places.removeIf([&home](const strays::Place& place) { return !place.folder.startsWith(home + u'/'); });
    const auto shorten = [&home](const QString& path) { return path.startsWith(home + u'/') ? u'~' + path.sliced(home.size()) : path; };

    QStringList lines;
    for (const auto& package : packages) {
        const auto found = alpmdb::relations(package);
        auto files       = found.files;
        if (files.isEmpty()) {
            files = alpmdb::fileList(package).files;  // as `pacman -Fy` knows a package that is not installed
        }
        for (const auto& path : binaries::copies(binaries::commandNames(package, files, found.provides), binaries::folders())) {
            QStringList starters;
            for (const auto& file : strays::inspect(path, places, {}).usedBy) {
                starters << QFileInfo(file).fileName();
            }
            lines << (starters.isEmpty() ? shorten(path)
                                         : Backend::tr("%1 (started by %2)").arg(shorten(path), starters.join(", "_L1)));
        }
    }
    lines.removeDuplicates();
    return lines;
}

Backend* s_instance = nullptr;
}  // namespace

Backend::Backend(IconProvider* icons, QObject* parent)
  : QObject(parent), m_tags(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/tags.json"_L1),
    m_neededBy(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/needed-by.json"_L1), m_aur(&m_list), m_icons(icons),
    m_pictures(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/project-pictures"_L1),
    m_screenshots(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/screenshots"_L1),
    m_notes(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/project-notes"_L1) {
    Q_ASSERT(s_instance == nullptr);
    s_instance       = this;
    m_aurEnabled     = m_settings.value(u"aur/enabled"_s, false).toBool();
    connect(&m_aur, &AurClient::updatesChanged, this, [this] { skipAurUpdates(m_skippedAurUpdates); });
    connect(&m_flatpak, &FlatpakClient::updatesChanged, this, [this] { skipFlatpakUpdates(m_skippedFlatpakUpdates); });
    m_flatpakEnabled = m_settings.value(u"flatpak/enabled"_s, false).toBool();
    m_appImagesEnabled = m_settings.value(u"appimage/enabled"_s, false).toBool();
    m_gitEnabled = m_settings.value(u"git/enabled"_s, false).toBool();
    m_pythonEnabled = m_settings.value(u"python/enabled"_s, false).toBool();
    m_python.setCodeFolders(m_settings.value(u"python/codeFolders"_s).toStringList());
    m_moreScreenshots = m_settings.value(u"screenshots/more"_s, true).toBool();
    connect(&m_screenshots, &screenshots::Finder::arrived, this, [this] {
        ++m_screenshotRevision;
        emit screenshotRevisionChanged();
    });
    m_paruAvailable  = !QStandardPaths::findExecutable(u"paru"_s).isEmpty();

    // Only a build of the release workflow looks for its own releases; see packaging/PKGBUILD
    if (const auto release = QStringLiteral(FORKLIFT_RELEASE); !release.isEmpty()) {
        m_git.setOwn({.version = release, .appImage = qEnvironmentVariable("APPIMAGE")});
    }
    m_git.setOnlyOwn(!m_gitEnabled);
    connect(this, &Backend::gitEnabledChanged, &m_git, [this] { m_git.setOnlyOwn(!m_gitEnabled); });

    connect(&m_transaction, &Transaction::stateChanged, this, &Backend::findSecondCopies);
    connect(&m_transaction, &Transaction::finished, this, [this](bool success) {
        if (success && m_transaction.kind() == Transaction::InstallFile) {
            if (const auto built = m_git.installed(); !built.isEmpty()) {
                m_source.installed(built);
            }
        }
        if (success && !m_transaction.strays().isEmpty() && (m_transaction.kind() == Transaction::InstallFile || m_transaction.kind() == Transaction::RemoveFile)) {
            m_binaries.forget(m_transaction.strays());
        }
        // a Flatpak operation leaves the pacman databases alone
        if (m_transaction.isFlatpak()) {
            if (success && m_transaction.kind() == Transaction::FlatpakApply) {
                m_pending.flatpak.clear();
                emit pendingChanged();
            }
            m_flatpak.refresh();
        } else if (m_transaction.isPython()) {
            m_pythonScratch.reset();
            m_python.refresh();
        } else if (m_transaction.kind() != Transaction::RateMirrors && m_transaction.kind() != Transaction::RemoveFile) {
            // ranking the mirrors, or deleting a file that is of none, changes no package
            reload();
        }
    });
    connect(&m_flatpak, &FlatpakClient::changed, this, &Backend::prunePendingFlatpak);
    connect(&m_python, &PythonClient::changed, this, &Backend::prunePendingPython);
    connect(&m_python, &PythonClient::codeFoldersChanged, this, [this] { m_settings.setValue(u"python/codeFolders"_s, m_python.codeFolders()); });
    connect(&m_python, &PythonClient::updatesChanged, this, &Backend::chosenPythonUpdatesChanged);
    m_icons->setHints({
        .picture = [this](const QString& name) {
            const auto packages = m_git.packages();
            const auto found    = std::ranges::find(packages, name, &GitPackage::name);
            const auto source   = m_gitEnabled && found != packages.end() ? appimage::parseSource(u"https://"_s + found->page) : std::nullopt;
            return source ? m_pictures.fileOf(*source) : QString();
        },
        .kind = [this](const QString& name) {
            const auto* package = m_list.find(name);
            return package != nullptr && package->isApp ? packagekind::Kind::Unknown
                                                        : packagekind::of(name, package != nullptr ? package->description : QString());
        },
    });
    connect(&m_pictures, &ProjectPictures::arrived, this, &Backend::renewIcons);
    connect(&m_flatpak, &FlatpakClient::iconsLoaded, this, [this](const IconIndex& index) { m_icons->setIndex(index, true); });
    connect(&m_appImages, &AppImageClient::iconsLoaded, this, [this](const IconIndex& index) { m_icons->setAppImageIndex(index); });
    connect(&m_git, &GitClient::projectsChanged, this, [this] {
        // an AUR package that has the name of one from a project is another package
        QSet<QString> elsewhere;
        for (const auto& package : m_git.packages()) {
            elsewhere << package.name;
        }
        m_aur.setElsewhere(elsewhere);
        // their projects may have a picture for the ones that were drawn as a tile
        if (std::exchange(m_fromProjects, elsewhere) != elsewhere) {
            renewIcons();
        }
    });
    // what is installed from a project has a copy of its description and release notes
    connect(&m_git, &GitClient::projectsChanged, this, &Backend::keepNotes);
    connect(&m_appImages, &AppImageClient::appsChanged, this, &Backend::keepNotes);
    connect(&m_binaries, &BinaryClient::changed, this, &Backend::keepNotes);
    connect(&m_clones, &CloneClient::changed, this, &Backend::keepNotes);
    connect(this, &Backend::gitEnabledChanged, this, &Backend::keepNotes);
    connect(this, &Backend::appImagesEnabledChanged, this, &Backend::keepNotes);

    m_gitUpdates.setEnabled(m_gitEnabled);
    m_gitUpdates.setAppImagesEnabled(m_appImagesEnabled);
    connect(this, &Backend::appImagesEnabledChanged, &m_gitUpdates, [this] { m_gitUpdates.setAppImagesEnabled(m_appImagesEnabled); });
    connect(this, &Backend::gitEnabledChanged, &m_gitUpdates, [this] { m_gitUpdates.setEnabled(m_gitEnabled); });
    // a package of a project is installed by a transaction, and the package list is read anew after it
    const auto hold = [this] { m_gitUpdates.setHeld(m_loading || m_transaction.state() != Transaction::Idle); };
    connect(this, &Backend::loadingChanged, &m_gitUpdates, hold);
    connect(&m_transaction, &Transaction::stateChanged, &m_gitUpdates, hold);
    connectSource();
    m_checkUpdates.setProcessEnvironment(plainEnvironment());
    connect(&m_checkUpdates, &QProcess::finished, this, &Backend::onUpdatesChecked);

    // A transaction touches the database many times; reload once things have settled,
    // and leave it to the transaction itself while one of ours is running.
    m_dbChanged.setSingleShot(true);
    m_dbChanged.setInterval(1500);
    connect(&m_dbWatcher, &QFileSystemWatcher::directoryChanged, &m_dbChanged, qOverload<>(&QTimer::start));
    connect(&m_dbChanged, &QTimer::timeout, this, [this] {
        // a transaction of ours reloads by itself when it ends
        if (m_transaction.state() != Transaction::Running && m_transaction.state() != Transaction::Planning) {
            reload();
        }
    });

    QFile pkglist(u":/qt/qml/CachyOS/PackageInstaller/pkglist.yaml"_s);
    if (pkglist.open(QIODevice::ReadOnly)) {
        m_curatedList = catalog::loadCurated(pkglist);
    } else {
        qWarning("pkglist.yaml is missing from the resources");
    }
    reload();
}

Backend::~Backend() {
    // paru keeps building after the app is gone, so leave its checkouts in place
    if (m_transaction.state() == Transaction::Running) {
        m_aur.keepCheckouts();
    }
}

Backend* Backend::create(QQmlEngine* /*qmlEngine*/, QJSEngine* /*jsEngine*/) {
    Q_ASSERT(s_instance != nullptr);
    QQmlEngine::setObjectOwnership(s_instance, QQmlEngine::CppOwnership);
    return s_instance;
}

void Backend::finishWalkthrough() {
    firststart::finish(m_settings);
}

void Backend::setScanFiles(bool enabled) {
    if (enabled != filescan::enabled()) {
        filescan::setEnabled(enabled);
        emit scanFilesChanged();
    }
}

bool Backend::store(bool& member, bool value, const QString& key, void (Backend::*changed)()) {
    if (member == value) {
        return false;
    }
    member = value;
    m_settings.setValue(key, value);
    emit(this->*changed)();
    return true;
}

void Backend::setMoreScreenshots(bool enabled) {
    store(m_moreScreenshots, enabled, u"screenshots/more"_s, &Backend::moreScreenshotsChanged);
}

void Backend::setAurEnabled(bool enabled) {
    if (!store(m_aurEnabled, enabled, u"aur/enabled"_s, &Backend::aurEnabledChanged)) {
        return;
    }
    if (enabled) {
        m_aur.checkUpdates();
    } else {
        m_aur.clearUpdates();
        if (!m_pending.aur.isEmpty()) {
            m_pending.aur.clear();
            emit pendingChanged();
        }
    }
}

void Backend::setFlatpakEnabled(bool enabled) {
    if (!store(m_flatpakEnabled, enabled, u"flatpak/enabled"_s, &Backend::flatpakEnabledChanged)) {
        return;
    }
    if (enabled) {
        m_flatpak.refresh();
    } else {
        m_flatpak.clear();
        if (!m_pending.flatpak.isEmpty()) {
            m_pending.flatpak.clear();
            emit pendingChanged();
        }
    }
}

void Backend::setAppImagesEnabled(bool enabled) {
    if (store(m_appImagesEnabled, enabled, u"appimage/enabled"_s, &Backend::appImagesEnabledChanged) && enabled) {
        refreshProjects();
    }
}

void Backend::setGitEnabled(bool enabled) {
    if (store(m_gitEnabled, enabled, u"git/enabled"_s, &Backend::gitEnabledChanged) && enabled) {
        refreshProjects();
    }
}

void Backend::setPythonEnabled(bool enabled) {
    if (!store(m_pythonEnabled, enabled, u"python/enabled"_s, &Backend::pythonEnabledChanged)) {
        return;
    }
    if (enabled) {
        m_python.refresh();
        m_python.checkUpdates();
    } else {
        m_python.clear();
        m_pending.python.clear();
        emit pendingChanged();
    }
}

void Backend::fetchOffered(int file) {
    const auto& packages = m_appImages.offeredPackages();
    const auto offer     = m_appImages.offer();
    if (m_gitEnabled && file >= 0 && file < packages.size()) {
        m_git.fetch(m_appImages.offeredSource(), packages.at(file), offer.release, offer.preReleases);
    }
}

void Backend::fetchProgram(int file) {
    const auto& programs = m_appImages.offeredPrograms();
    const auto offer     = m_appImages.offer();
    if (m_gitEnabled && file >= 0 && file < programs.size()) {
        m_binaries.fetch(m_appImages.offeredSource(), programs.at(file), offer.release, offer.preReleases);
    }
}

void Backend::removeStray(const QString& path) {
    if (m_transaction.state() == Transaction::Idle) {
        m_transaction.prepareFileRemoval(path);
        m_transaction.confirm();
    }
}

void Backend::linkProgram(const QString& path, int file) {
    // a program that is an AppImage is offered the AppImages of the release, if it has any
    const auto& appImages = m_appImages.offeredAppImages();
    const auto& programs  = appimage::isAppImage(path) && !appImages.isEmpty() ? appImages : m_appImages.offeredPrograms();
    const auto offer      = m_appImages.offer();
    if (m_gitEnabled && file >= 0 && file < programs.size()) {
        m_binaries.link(path, m_appImages.offeredSource(), programs.at(file), offer.release, offer.preReleases);
    }
}

void Backend::fetchSource() {
    if (const auto offer = m_appImages.offer(); m_gitEnabled && !offer.release.isEmpty()) {
        m_source.fetch({.source  = m_appImages.offeredSource(),
            .release             = offer.release,
            .preReleases         = offer.preReleases,
            .asset               = m_appImages.offeredRecipe(),
            .recipe              = {},
            .package             = {},
            .version             = {}});
    }
}

void Backend::connectSource() {
    connect(&m_git, &GitClient::updateFromSource, this,
        [this](const gitprojects::Package& package, const appimage::Source& source, const appimage::Release& release) {
            m_source.fetch({.source  = source,
                .release             = release.tag,
                .preReleases         = package.preReleases,
                .asset               = release.recipe,
                .recipe              = package.recipe,
                .package             = package.name,
                .version             = package.version});
        });
    connect(&m_source, &SourceClient::needsPackages, this, [this](const QStringList& names) { m_transaction.prepare(Transaction::InstallNeeded, names); });
    connect(&m_source, &SourceClient::readyToBuild, this, [this](const QString& name) {
        if (m_transaction.state() == Transaction::Idle) {
            m_transaction.prepareBuild(name, m_source.startBuild());
        }
    });
    connect(&m_source, &SourceClient::packaged, &m_git,
        [this](const QString& path, const QByteArray& sha256, const gitprojects::Package& package) { m_git.reviewBuilt(path, sha256, package); });
    connect(&m_binaries, &BinaryClient::packaged, &m_git, &GitClient::reviewBuilt);
    connect(&m_git, &GitClient::updateOfPrograms, &m_binaries, &BinaryClient::fetchPackage);
    // the next step comes by itself; only a failure is left on screen
    connect(
        &m_transaction, &Transaction::finished, this,
        [this](bool success) {
            const auto kind = m_transaction.kind();
            if (!success || (kind != Transaction::InstallNeeded && kind != Transaction::BuildSource)) {
                return;
            }
            m_transaction.dismiss();
            if (kind == Transaction::InstallNeeded) {
                m_source.resume();
            } else {
                m_source.collect();
            }
        },
        Qt::QueuedConnection);
}

void Backend::installReviewed(const QStringList& strays) {
    if (const auto review = m_git.review(); !review.name.isEmpty() && review.problem.isEmpty()) {
        m_transaction.prepareFile(review.name, m_git.reviewedPath(), m_git.reviewedSum(), strays);
    }
}

void Backend::refreshProjects() {
    // the Git page lists the AppImages that came from a project, whether or not their own page is on
    if (m_appImagesEnabled || m_gitEnabled) {
        m_appImages.refresh();  // cheap, and notices fuse2 being installed
        m_appImages.checkUpdates(false);
    }
    m_git.refresh();  // also when it is off: its packages are not looked up in the AUR
    m_git.checkUpdates(false);  // with Git off, only about Forklift itself
    if (const auto& own = m_git.own().appImage; !own.isEmpty() && !m_appImagesEnabled && !m_gitEnabled) {
        m_appImages.refresh();
        m_appImages.checkUpdates(false, own);
    }
    if (m_gitEnabled) {
        m_binaries.refresh();
        m_binaries.checkUpdates(false);
        m_clones.refresh();
        m_clones.checkUpdates(false);
    }
}

QUrl Backend::takeStartupFile() {
    const auto file = std::exchange(m_startupFile, QUrl());
    emit startupFileChanged();
    return file;
}

bool Backend::isFlatpakPending(const QString& id, const QString& copy) const {
    return std::ranges::any_of(m_pending.flatpak, [&](const PendingFlatpak& app) { return app.is(id, copy); });
}

void Backend::toggleFlatpakPending(const QString& id, const QString& copy) {
    if (m_pending.flatpak.removeIf([&](const PendingFlatpak& app) { return app.is(id, copy); }) == 0) {
        const auto arguments = copy.isEmpty() ? m_flatpak.installArguments(id) : m_flatpak.removeArguments(copy);
        if (!m_flatpakEnabled || arguments.isEmpty()) {
            return;
        }
        m_pending.flatpak.append({id, copy, copy.isEmpty() ? m_flatpak.title(id) : m_flatpak.installedTitle(copy)});
    }
    emit pendingChanged();
}

void Backend::applyPendingFlatpak() {
    if (!m_flatpakEnabled) {
        return;
    }
    QStringList install;
    QStringList remove;
    QList<QStringList> runs;
    QList<QStringList> cleanups;
    for (const auto& app : std::as_const(m_pending.flatpak)) {
        const auto arguments = app.removal() ? m_flatpak.removeArguments(app.key) : m_flatpak.installArguments(app.id);
        if (arguments.isEmpty()) {
            continue;
        }
        (app.removal() ? remove : install) << app.title;
        runs << arguments;
        if (app.removal()) {
            if (const auto cleanup = m_flatpak.cleanupArguments(app.key); !cleanups.contains(cleanup)) {
                cleanups << cleanup;
            }
        }
    }
    m_transaction.prepareFlatpakChanges(install, remove, runs, cleanups);
}

void Backend::keepNotes() {
    QList<ProjectNotes::Installed> installed;
    const auto add = [&installed](const QString& page, const QString& release, const QString& update) {
        installed << ProjectNotes::Installed{.page = page, .tag = update.isEmpty() ? release : update};
    };
    for (const auto& package : m_git.packages()) {
        // Forklift itself is looked after with Git off too
        if (m_gitEnabled || m_git.isOwnPackage(package.name)) {
            add(package.page, package.release, package.update);
        }
    }
    if (m_gitEnabled) {
        for (const auto& program : m_binaries.tracked()) {
            add(program.page, program.release, program.update);
        }
        for (const auto& clone : m_clones.clones()) {
            add(clone.page, {}, {});
        }
    }
    if (m_gitEnabled || m_appImagesEnabled) {
        for (const auto& app : m_appImages.apps()) {
            add(app.source, app.release, app.update);
        }
    }
    m_notes.keep(installed);
}

void Backend::findSecondCopies() {
    const auto state = m_transaction.state();
    const auto kind  = m_transaction.kind();
    const bool about = kind == Transaction::Install || kind == Transaction::Remove || kind == Transaction::Apply
        || kind == Transaction::AurInstall || kind == Transaction::InstallFile;
    // the list from before the start stays; afterwards an install may have brought more names
    const bool before = state == Transaction::Confirm;
    const bool after  = state == Transaction::Finished && m_transaction.success();
    if (state == Transaction::Idle || state == Transaction::Planning || (before && !about)) {
        ++m_copiesGeneration;
        if (!m_secondCopies.isEmpty()) {
            m_secondCopies.clear();
            emit secondCopiesChanged();
        }
        return;
    }
    if (!about || !(before || after)) {
        return;
    }
    if (before) {
        ++m_copiesGeneration;
    }
    QtConcurrent::run(secondCopiesOf, m_transaction.requested()).then(this, [this, generation = m_copiesGeneration](const QStringList& found) {
        if (generation != m_copiesGeneration) {
            return;
        }
        auto lines = m_secondCopies + found;
        lines.removeDuplicates();
        if (lines != m_secondCopies) {
            m_secondCopies = lines;
            emit secondCopiesChanged();
        }
    });
}

void Backend::prunePendingFlatpak() {
    // while it is read, or without the command, nothing is known about what changed
    if (m_flatpak.loading() || !m_flatpak.available()) {
        return;
    }
    const auto gone = m_pending.flatpak.removeIf([this](const PendingFlatpak& app) {
        if (app.removal()) {
            return m_flatpak.removeArguments(app.key).isEmpty();
        }
        // a catalogue that could not be loaded says nothing
        return m_flatpak.app(app.id, {}).installed || (m_flatpak.appCount() > 0 && m_flatpak.installArguments(app.id).isEmpty());
    });
    if (gone > 0) {
        emit pendingChanged();
    }
}

void Backend::setPythonPending(const QStringList& keys, const QString& action) {
    bool any = false;
    for (const auto& key : keys) {
        const auto package = m_python.package(key);
        const bool allowed = (action == "remove"_L1 && m_python.canRemove(key)) || (action == "move"_L1 && m_python.canMove(key))
            || (action == "repair"_L1 && m_python.canRepair(key));
        const auto queued = std::ranges::find(m_pending.python, key, &PendingPython::key);
        if (allowed && queued == m_pending.python.end()) {
            m_pending.python.append({key, package.name, package.summary, package.origin, action});
        } else if (allowed && queued->action != action) {
            queued->action = action;
        } else if (action.isEmpty() && queued != m_pending.python.end()) {
            m_pending.python.erase(queued);
        } else {
            continue;
        }
        any = true;
    }
    if (any) {
        emit pendingChanged();
    }
}

void Backend::queuePythonApp(const PythonProject& project) {
    const auto key = u':' + python::normalized(project.name);
    if (!m_pythonEnabled || project.request.isEmpty()) {
        return;
    }
    m_pending.python.removeIf([&key](const PendingPython& entry) { return entry.key == key; });
    m_pending.python.append({key, project.request, project.summary, u"uv"_s, u"install"_s});
    emit pendingChanged();
}

QString Backend::pythonConstraints(const QStringList& changing) {
    m_pythonScratch = std::make_unique<QTemporaryDir>();
    const auto path = m_pythonScratch->filePath(u"constraints.txt"_s);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(python::constraints(m_python.packages(), changing, python::versionAt(u"/usr/bin/python3"_s))) < 0) {
        qWarning("cannot write the constraints for pip");  // pip stops when the file is missing
    }
    return path;
}

void Backend::startPython(Transaction::Kind kind, const QList<PlanEntry>& plan, QList<python::Run> runs, const QString& consequences) {
    QString missing;
    for (auto& run : runs) {
        if (const auto program = python::programFor(run); !program.isEmpty()) {
            run.program = program;
        } else if (run.program == "uv"_L1 || run.program == "pipx"_L1) {
            missing = tr("%1 is not installed, and this needs it. Install the package %2 first.").arg(run.program, run.program == "pipx"_L1 ? u"python-pipx"_s : u"uv"_s);
        } else {
            missing = tr("pip is not installed for the current Python. Install the package python-pip first.");
        }
    }
    m_transaction.preparePython(kind, plan, runs, consequences, missing);
}

void Backend::applyPendingPython() {
    python::Changes changes;
    QStringList keys;
    QStringList moved;
    QList<PlanEntry> plan;
    bool installs = false;
    for (const auto& entry : std::as_const(m_pending.python)) {
        if (entry.action == "install"_L1) {
            changes.install << entry.name;
            plan.append({entry.name, {}, true, false, false});
            installs = true;
            continue;
        }
        const auto package = m_python.package(entry.key);
        const bool remove  = entry.action == "remove"_L1;
        if (package.name.isEmpty()) {
            continue;
        }
        (remove ? changes.remove : entry.action == "move"_L1 ? changes.move : changes.repair) << package;
        plan.append({package.name, package.version, true, remove, remove});
        installs = installs || !remove;
        if (entry.action == "move"_L1) {
            moved << package.name;
        }
    }
    for (const auto& package : changes.uninstalled()) {
        keys << package.key;
    }
    QStringList texts;
    if (installs) {
        texts << tr("What is installed is downloaded for your user. Nobody has checked it, and installing a package can run its code. An app from uv has an environment of its own.");
    }
    if (!moved.isEmpty()) {
        texts << tr("These move from pip to uv, once uv has shown that it can install them: %1. Your own scripts can't import them any more.").arg(moved.join(", "_L1));
    }
    if (!keys.isEmpty()) {
        texts << m_python.consequences(keys, !changes.move.isEmpty() || !changes.repair.isEmpty());
    }
    const auto constraints = pythonConstraints(keys);
    startPython(installs ? Transaction::PythonApply : Transaction::PythonRemove, plan,
        python::changeRuns(changes, python::versionAt(u"/usr/bin/python3"_s), m_pythonScratch->path(), constraints), texts.join("\n\n"_L1));
}

QStringList Backend::chosenPythonUpdates() const {
    QStringList chosen;
    for (const auto& update : m_python.updates()) {
        if (update.safe != m_flippedPythonUpdates.contains(update.key)) {
            chosen << update.key;
        }
    }
    return chosen;
}

void Backend::choosePythonUpdates(const QStringList& keys, bool chosen) {
    for (const auto& update : m_python.updates()) {
        if (keys.contains(update.key)) {
            m_flippedPythonUpdates.removeAll(update.key);
            if (update.safe != chosen) {
                m_flippedPythonUpdates << update.key;
            }
        }
    }
    emit chosenPythonUpdatesChanged();
}

void Backend::updatePython(const QStringList& keys) {
    QList<PythonPackage> packages;
    QList<PlanEntry> plan;
    for (const auto& update : m_python.updates()) {
        if (m_pythonEnabled && keys.contains(update.key)) {
            packages << m_python.package(update.key);
            plan.append({update.name, update.latest.isEmpty() ? tr("newest commit") : update.latest, true, false, true});
        }
    }
    if (!packages.isEmpty()) {
        startPython(Transaction::PythonUpdate, plan, python::updateRuns(packages, m_python.latest(), pythonConstraints(keys)), m_python.updateConsequences(keys));
    }
}

void Backend::prunePendingPython() {
    const auto gone = m_pending.python.removeIf([this](const PendingPython& entry) {
        if (entry.action == "install"_L1) {
            return std::ranges::any_of(m_python.packages(), [&entry](const PythonPackage& package) {
                return package.origin == "uv"_L1 && u':' + python::normalized(package.name) == entry.key;
            });
        }
        return !(entry.action == "move"_L1 ? m_python.canMove(entry.key) : entry.action == "repair"_L1 ? m_python.canRepair(entry.key) : m_python.canRemove(entry.key));
    });
    if (gone > 0) {
        emit pendingChanged();
    }
}

void Backend::updateFlatpaks() {
    if (m_flatpakEnabled) {
        m_transaction.prepareFlatpak(Transaction::FlatpakUpdate, {}, {u"update"_s, u"--noninteractive"_s});
    }
}

bool Backend::updateChosenFlatpaks() {
    if (!m_flatpakEnabled || m_transaction.state() != Transaction::Idle) {
        return false;
    }
    const auto updates = m_flatpak.updates();
    QStringList refs;
    QStringList names;
    for (const auto& update : updates) {
        if (!m_skippedFlatpakUpdates.contains(update.ref)) {
            refs << update.ref;
            names << update.title;
        }
    }
    if (refs.isEmpty()) {
        return false;
    }
    // with nothing left out, flatpak also does what belongs to these without being listed
    if (refs.size() == updates.size()) {
        updateFlatpaks();
    } else {
        refs.removeDuplicates();
        names.removeDuplicates();
        m_transaction.prepareFlatpak(Transaction::FlatpakUpdate, names, QStringList{u"update"_s, u"--noninteractive"_s} + refs);
    }
    return true;
}

void Backend::addFlathub() {
    if (m_flatpakEnabled && m_flatpak.available()) {
        m_transaction.prepareFlatpak(Transaction::FlatpakSetup, {u"Flathub"_s},
            {u"remote-add"_s, u"--system"_s, u"--if-not-exists"_s, u"flathub"_s, u"https://dl.flathub.org/repo/flathub.flatpakrepo"_s});
    }
}

void Backend::reload() {
    if (m_loading) {
        m_reloadQueued = true;
        return;
    }
    m_loading = true;
    emit loadingChanged();
    // build the theme index with the package list in the background,
    // doesn't need to know context from GUI thread
    // Plasma's platform theme gives no fallback paths, its own icon engine searches the pixmaps
    auto fallbackPaths = QIcon::fallbackSearchPaths() + QStandardPaths::locateAll(QStandardPaths::GenericDataLocation, u"pixmaps"_s, QStandardPaths::LocateDirectory);
    fallbackPaths.removeDuplicates();
    const icontheme::Theme theme{
        .name          = QIcon::themeName(),
        .searchPaths   = QIcon::themeSearchPaths(),
        .fallbackPaths = fallbackPaths,
    };
    struct Loaded {
        std::expected<catalog::LoadResult, QString> catalog;
        QHash<QString, QString> themeIcons;
        QHash<QString, QString> localIcons;
    };
    QtConcurrent::run([theme] {
        Loaded loaded{.catalog = catalog::load(), .themeIcons = icontheme::appIcons(theme), .localIcons = {}};
        if (loaded.catalog) {
            for (const auto& [package, icon] : std::as_const(loaded.catalog->localIcons).asKeyValueRange()) {
                if (const auto image = localapps::imageOf(icon, loaded.themeIcons); !image.isEmpty()) {
                    loaded.localIcons.insert(package, image);
                }
            }
        }
        return loaded;
    })
        .then(this, [this](Loaded loaded) {
            m_icons->setThemeIndex(std::move(loaded.themeIcons));
            // QML keeps the tile it got for a package that was not installed yet
            if (m_icons->setLocalIndex(std::move(loaded.localIcons)) && m_loadedOnce) {
                renewIcons();
            }
            onLoaded(std::move(loaded.catalog));
        });
}

void Backend::renewIcons() {
    ++m_iconRevision;
    emit iconRevisionChanged();
}

void Backend::onLoaded(std::expected<catalog::LoadResult, QString> result) {
    if (result) {
        m_error = result->packages.packages().isEmpty() ? tr("The pacman databases are empty. Refresh them with a system update.") : QString();
        if (m_dbWatcher.directories().isEmpty()) {
            m_dbWatcher.addPaths({result->dbPath + u"/local"_s, result->dbPath + u"/sync"_s});
        }
        m_updateNotice.setDatabase(result->dbPath, result->repos);
        m_icons->setIndex(std::move(result->icons));
        m_provided = std::move(result->provided);
        m_packages.replace([&] { m_list = std::move(result->packages); });
        // empty databases would forget everything
        if (m_list.size() > 0) {
            m_neededBy.record(result->needs, result->removals);
        }
        applyKnownUpdates();
    } else {
        m_error = result.error();
        m_provided.clear();
        m_packages.replace([&] { m_list = {}; });
    }
    // the databases as libalpm parsed them, and the previous package list
    releaseFreedMemory();

    QList<CuratedSection> curated;
    for (const auto& section : std::as_const(m_curatedList.sections)) {
        CuratedSection shown{.title = section.title, .names = {}};
        for (const auto& name : section.names) {
            if (const auto* pkg = m_list.find(name); pkg != nullptr && !pkg->foreign()) {
                shown.names << name;
            }
        }
        if (!shown.names.isEmpty()) {
            curated << shown;
        }
    }
    if (curated != m_curated) {
        m_curated = std::move(curated);
        emit curatedChanged();
    }
    m_aur.refreshInstalled();
    if (m_pending.prune(m_list)) {
        emit pendingChanged();
    }
    // a failed load says nothing about the updates or about what is installed
    if (m_list.size() > 0) {
        const auto gone = [this](const QString& name) { const auto* pkg = m_list.find(name); return pkg == nullptr || !pkg->installed(); };
        if (m_marked.removeIf(gone) > 0) {
            emit markedChanged();
        }
        skipUpdates(m_skippedUpdates);
    }

    m_loading = false;
    ++m_revision;
    emit loadingChanged();
    emit revisionChanged();

    if (m_reloadQueued) {
        m_reloadQueued = false;
        reload();
        return;
    }
    // let the first frame through before starting processes and network requests
    QTimer::singleShot(0, this, &Backend::refreshSources);
}

void Backend::applyKnownUpdates() {
    // The sync databases only know what the last refresh saw. Until checkupdates has
    // answered again, its previous answer still holds for all that was not updated since.
    m_newVersions.removeIf([this](const std::pair<const QString&, QString&>& update) {
        const auto* pkg = m_list.find(update.first);
        return pkg == nullptr || !pkg->installed() || alpmdb::vercmp(pkg->installedVersion, update.second) >= 0;
    });
    if (!m_newVersions.isEmpty()) {
        markUpdates(m_newVersions);
    }
}

void Backend::markUpdates(const QHash<QString, QString>& newVersions) {
    if (const auto rows = m_list.applyUpdates(newVersions)) {
        m_packages.updated(rows->first, rows->second);
    }
}

void Backend::refreshSources() {
    const bool first = !std::exchange(m_loadedOnce, true);
    // paru may have been installed or removed, by this app or outside of it
    if (const bool paru = !QStandardPaths::findExecutable(u"paru"_s).isEmpty(); paru != m_paruAvailable) {
        m_paruAvailable = paru;
        emit paruAvailableChanged();
    }
    // also when the flatpak package itself was just installed or removed
    const bool flatpakChanged = m_flatpak.available() == QStandardPaths::findExecutable(u"flatpak"_s).isEmpty();
    if (m_flatpakEnabled && !m_flatpak.loading() && (first || flatpakChanged)) {
        m_flatpak.refresh();
    }
    refreshProjects();
    if (m_pythonEnabled) {
        m_python.refresh();  // pacman's packages depend on some, and an update may bring a new Python
        m_python.checkUpdates();
    }
    // only after the opt-in: the names of the installed packages are sent to the AUR
    if (m_aurEnabled) {
        m_aur.checkUpdates();
    }
    // every package operation ends in a reload; the notices change far less often
    m_updateNotice.check(std::chrono::minutes(10));
    checkUpdates();
}

void Backend::checkUpdates() {
    if (m_checkUpdates.state() != QProcess::NotRunning) {
        m_checkOutdated = true;
        return;
    }
    const auto program = QStandardPaths::findExecutable(u"checkupdates"_s);
    if (program.isEmpty()) {
        return;  // pacman-contrib is optional; the local sync databases are used as they are
    }
    m_checkingUpdates = true;
    emit checkingUpdatesChanged();
    m_checkUpdates.start(program, {u"--nocolor"_s});
}

void Backend::onUpdatesChecked(int exitCode, QProcess::ExitStatus status) {
    m_checkingUpdates = false;
    emit checkingUpdatesChanged();
    if (std::exchange(m_checkOutdated, false)) {
        // started before the last reload: its answer may name packages that were updated since
        if (!m_loading) {
            checkUpdates();
        }
        return;
    }
    // checkupdates: 0 = updates listed, 2 = no updates, anything else = failure (keep the local view)
    if (status != QProcess::NormalExit || (exitCode != 0 && exitCode != 2) || m_loading) {
        return;
    }
    QHash<QString, QString> versions;
    for (const auto& line : QString::fromUtf8(m_checkUpdates.readAllStandardOutput()).split(u'\n', Qt::SkipEmptyParts)) {
        // "name 1.0-1 -> 1.1-1"
        if (const auto fields = line.split(u' ', Qt::SkipEmptyParts); fields.size() == 4) {
            versions.insert(fields.at(0), fields.at(3));
        }
    }
    markUpdates(versions);
    m_newVersions = std::move(versions);
    skipUpdates(m_skippedUpdates);
    ++m_revision;
    emit revisionChanged();
}

QVariantMap Backend::findScreenshots(const QString& name, const QString& title, const QString& url, bool fromReadme, int /*revision*/) {
    if (!m_moreScreenshots || name.isEmpty()) {
        return {};
    }
    screenshots::Query query{.package = name, .title = title, .appId = {}, .url = url};
    if (const auto* pkg = m_list.find(name)) {
        // a library has nothing to show, and a repository's package no README of its own
        if (!pkg->foreign() && !pkg->isApp) {
            return {};
        }
        query.appId = pkg->appId;
        fromReadme  = fromReadme && pkg->foreign();
        if (query.url.isEmpty()) {
            query.url = pkg->url;
        }
    }
    // what was installed from a project has its README there, whatever its homepage is
    const auto projects = m_git.packages();
    if (const auto project = std::ranges::find(projects, name, &GitPackage::name); m_gitEnabled && project != projects.end()) {
        query.url  = u"https://"_s + project->page;
        fromReadme = true;
    }
    const auto found = m_screenshots.find(query, fromReadme);
    if (found.urls.isEmpty()) {
        return {};
    }
    return {{u"urls"_s, found.urls}, {u"from"_s, found.fromFlathub ? tr("Screenshots from Flathub") : tr("Pictures from the project's page")}};
}

Package Backend::package(const QString& name) const {
    const auto* pkg = m_list.find(name);
    return pkg == nullptr ? Package{} : *pkg;
}

QList<OptionalDepend> Backend::optionalDepends(const QString& name) const {
    QList<OptionalDepend> result;
    if (const auto* pkg = m_list.find(name)) {
        for (const auto& entry : pkg->optionalDepends) {
            const auto depend = entry.section(": "_L1, 0, 0);
            result.append({depend, entry.section(": "_L1, 1), m_provided.contains(depend)});
        }
    }
    return result;
}

int Backend::typeCount(PackageFilter::Type type) const {
    return static_cast<int>(std::ranges::count_if(m_list.packages(), [type](const Package& pkg) { return pkg.installed() && PackageFilter::isOfType(pkg, type); }));
}

bool Backend::isPending(const QString& name) const {
    return m_pending.install.contains(name) || m_pending.remove.contains(name);
}

void Backend::togglePending(const QString& name) {
    if (m_pending.install.removeOne(name) || m_pending.remove.removeOne(name)) {
        emit pendingChanged();
        return;
    }
    const auto* pkg = m_list.find(name);
    if (pkg == nullptr || (!pkg->installed() && pkg->foreign())) {
        return;
    }
    (pkg->installed() ? m_pending.remove : m_pending.install) << name;
    emit pendingChanged();
}

bool Backend::isAurPending(const QString& name) const {
    return isPending(name) || std::ranges::contains(m_pending.aur, name, &AurPackage::name);
}

void Backend::toggleAurPending(const AurPackage& pkg) {
    if (pkg.installed || pkg.inRepos) {
        togglePending(pkg.name);
        return;
    }
    if (m_pending.aur.removeIf([&pkg](const AurPackage& entry) { return entry.name == pkg.name; }) == 0) {
        if (!m_aurEnabled || m_list.find(pkg.name) != nullptr || isPending(pkg.name)) {
            return;
        }
        m_pending.aur << pkg;
    }
    emit pendingChanged();
}

void Backend::queueMany(const QStringList& names, bool installed) {
    if (m_pending.add(names, installed, m_list)) {
        emit pendingChanged();
    }
}

void Backend::clearPending() {
    if (pendingCount() == 0) {
        return;
    }
    m_pending = {};
    emit pendingChanged();
}

void Backend::applyPending() {
    if (m_pending.remove.isEmpty()) {
        installMany(m_pending.install);
    } else if (m_pending.install.isEmpty()) {
        removeMany(m_pending.remove);
    } else {
        m_transaction.prepareChanges(m_pending.install, m_pending.remove, companionsOf(m_pending.install));
    }
}

void Backend::toggleMarked(const QString& name) {
    if (!m_marked.removeOne(name)) {
        m_marked << name;
    }
    emit markedChanged();
}

void Backend::mark(const QStringList& names) {
    const QSet<QString> known(m_marked.cbegin(), m_marked.cend());
    for (const auto& name : names) {
        if (!known.contains(name)) {
            m_marked << name;
        }
    }
    emit markedChanged();
}

void Backend::clearMarked() {
    if (!m_marked.isEmpty()) {
        m_marked.clear();
        emit markedChanged();
    }
}

void Backend::removeMarked() {
    queueMany(m_marked, true);
    clearMarked();
}

void Backend::launch(const QString& menuEntry) {
    if (!launcher::start(launcher::commandOf(menuEntry))) {
        emit notice(tr("Could not start the application."));
    }
}

void Backend::launchFlatpak(const QString& key) {
    const auto arguments = m_flatpak.runArguments(key);
    if (arguments.isEmpty() || !launcher::start(QStringList{u"flatpak"_s} + arguments)) {
        emit notice(tr("Could not start the application."));
    }
}

void Backend::install(const QString& name) {
    installMany({name});
}

QList<Addon> Backend::companionsOf(const QStringList& names) const {
    QList<Addon> companions;
    for (const auto& name : names) {
        for (const auto& companion : m_curatedList.companions.value(name)) {
            if (const auto* pkg = m_list.find(companion); pkg && !pkg->foreign() && !pkg->installed() && !names.contains(companion)
                && !std::ranges::contains(companions, companion, &Addon::name)) {
                companions.append({companion, pkg->summary, true});
            }
        }
    }
    return companions;
}

void Backend::installMany(const QStringList& names) {
    if (!names.isEmpty()) {
        m_transaction.prepare(Transaction::Install, names, companionsOf(names));
    }
}

void Backend::remove(const QString& name) {
    removeMany({name});
}

void Backend::removeMany(const QStringList& names) {
    QStringList targets;
    for (const auto& name : names) {
        if (const auto* pkg = m_list.find(name); pkg != nullptr && pkg->installed() && !targets.contains(name)) {
            targets << name;
        }
    }
    if (!targets.isEmpty()) {
        m_transaction.prepare(Transaction::Remove, targets);
    }
}

void Backend::markExplicit(const QString& name) {
    if (const auto* pkg = m_list.find(name); pkg != nullptr && pkg->installed() && pkg->dependency) {
        m_transaction.prepare(Transaction::MarkExplicit, {name});
    }
}

void Backend::markDependency(const QString& name, const QStringList& requiredBy, const QStringList& optionalFor) {
    if (const auto* pkg = m_list.find(name); pkg != nullptr && pkg->installed() && !pkg->dependency) {
        m_transaction.prepareDependency(name, requiredBy, optionalFor);
    }
}

void Backend::toggleUpdate(const QString& name) {
    auto names = m_skippedUpdates;
    if (!names.removeOne(name)) {
        names << name;
    }
    skipUpdates(names);
}

void Backend::skipUpdates(const QStringList& names) {
    // an update that was installed or withdrawn has nothing left to leave out
    if (auto skipped = m_list.upgradable(names); skipped != m_skippedUpdates) {
        m_skippedUpdates = std::move(skipped);
        emit skippedUpdatesChanged();
    }
}

void Backend::toggleAurUpdate(const QString& name) {
    auto names = m_skippedAurUpdates;
    if (!names.removeOne(name)) {
        names << name;
    }
    skipAurUpdates(names);
}

void Backend::skipAurUpdates(const QStringList& names) {
    // as above: only what is an update now can be left out
    const auto updates = m_aur.updates();
    auto skipped = names;
    skipped.removeIf([&updates](const QString& name) { return !std::ranges::contains(updates, name, &AurPackage::name); });
    if (skipped != m_skippedAurUpdates) {
        m_skippedAurUpdates = std::move(skipped);
        emit skippedAurUpdatesChanged();
    }
}

void Backend::toggleFlatpakUpdate(const QString& ref) {
    auto refs = m_skippedFlatpakUpdates;
    if (!refs.removeOne(ref)) {
        refs << ref;
    }
    skipFlatpakUpdates(refs);
}

void Backend::skipFlatpakUpdates(const QStringList& refs) {
    const auto updates = m_flatpak.updates();
    auto skipped = refs;
    skipped.removeIf([&updates](const QString& ref) { return !std::ranges::contains(updates, ref, &FlatpakItem::ref); });
    skipped.removeDuplicates();
    if (skipped != m_skippedFlatpakUpdates) {
        m_skippedFlatpakUpdates = std::move(skipped);
        emit skippedFlatpakUpdatesChanged();
    }
}

void Backend::upgradeAll() {
    // a notice may have been published since the last look; the dialog waits for the answer
    m_updateNotice.check();
    m_transaction.prepare(Transaction::Upgrade, m_skippedUpdates);
}

bool Backend::canRateMirrors() const {
    return QFileInfo(QString::fromLatin1(helper::kRateMirrors)).isExecutable();
}

void Backend::rateMirrors() {
    if (canRateMirrors()) {
        m_transaction.prepare(Transaction::RateMirrors, {});
    }
}

void Backend::refreshFileLists() {
    m_transaction.prepare(Transaction::RefreshFiles, {});
}

void Backend::installFromAur(const QString& name) {
    installManyFromAur({name});
}

void Backend::installManyFromAur(const QStringList& names) {
    if (m_aurEnabled && m_paruAvailable && !names.isEmpty()) {
        const auto directories = m_aur.buildDirectories(names);
        if (!directories) {
            emit notice(directories.error());
            return;
        }
        m_transaction.prepareAur(names, *directories, m_aur.buildWorkingDirectory(), filescan::enabled() && filescan::available());
    }
}
