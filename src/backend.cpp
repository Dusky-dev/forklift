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

#include <QCryptographicHash>
#include <QDesktopServices>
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

Backend::Backend(IconProvider* icons, Checks checks, QObject* parent)
  : QObject(parent), m_tags(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/tags.json"_L1),
    m_neededBy(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/needed-by.json"_L1),
    m_history(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/history.json"_L1), m_aur(&m_list), m_icons(icons),
    m_pictures(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/project-pictures"_L1),
    m_screenshots(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/screenshots"_L1),
    m_notes(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/project-notes"_L1), m_checks(checks) {
    Q_ASSERT(s_instance == nullptr);
    s_instance       = this;
    m_aurEnabled     = m_settings.value(u"aur/enabled"_s, false).toBool();
    connect(&m_aur, &AurClient::updatesChanged, this, [this] { skipAurUpdates(m_skippedAurUpdates); });
    connect(&m_aur, &AurClient::updatesChanged, this, &Backend::holdWaiting);
    connect(&m_gitUpdates, &GitUpdates::itemsChanged, this, &Backend::holdWaiting);
    connect(&m_pace, &UpdatePace::waitingChanged, this, &Backend::holdWaiting);
    connect(this, &Backend::revisionChanged, &m_pace, &UpdatePace::refresh);
    connect(&m_appImages, &AppImageClient::appsChanged, &m_pace, &UpdatePace::refresh);
    connect(&m_binaries, &BinaryClient::changed, &m_pace, &UpdatePace::refresh);
    connect(&m_clones, &CloneClient::changed, &m_pace, &UpdatePace::refresh);
    connect(&m_flatpak, &FlatpakClient::updatesChanged, this, [this] { skipFlatpakUpdates(m_skippedFlatpakUpdates); });
    m_flatpakEnabled = m_settings.value(u"flatpak/enabled"_s, false).toBool();
    m_appImagesEnabled = m_settings.value(u"appimage/enabled"_s, false).toBool();
    m_gitEnabled = m_settings.value(u"git/enabled"_s, false).toBool();
    m_pythonEnabled = m_settings.value(u"python/enabled"_s, false).toBool();
    m_python.environments()->setManaged(m_settings.value(u"python/environments"_s).toStringList());
    m_python.environments()->setFound(m_settings.value(u"python/foundEnvironments"_s).toStringList());
    m_python.environments()->setSaved(m_settings.value(u"python/environmentDetails"_s).toByteArray());
    m_python.setCodeFolders(m_settings.value(u"python/codeFolders"_s).toStringList());
    if (const auto reports = m_settings.value(u"python/reports"_s); reports.isValid()) {
        m_python.checks()->restore(reports.toBool(), m_settings.value(u"python/ignoredReports"_s).toStringList());
    }
    connect(m_python.checks(), &PythonChecks::enabledChanged, this, [this] { m_settings.setValue(u"python/reports"_s, m_python.checks()->enabled()); });
    connect(m_python.checks(), &PythonChecks::ignoredChanged, this, [this] { m_settings.setValue(u"python/ignoredReports"_s, m_python.checks()->ignored()); });
    // not while everything else starts
    m_rescan.setInterval(std::chrono::minutes(3));
    connect(&m_rescan, &QTimer::timeout, this, [this] {
        m_rescan.setInterval(std::chrono::hours(1));
        if (m_installedScan.automatic() && m_installedScan.isDue() && filescan::enabled() && filescan::available() && m_transaction.state() == Transaction::Idle) {
            scanInstalled();
        }
    });
    if (m_checks == Checks::ByItself) {
        m_rescan.start();
    }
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
    connect(&m_transaction, &Transaction::stateChanged, this, &Backend::rememberBefore);
    connect(&m_transaction, &Transaction::finished, this, [this](bool success) {
        recordEnd(success);
        if (const auto skipped = m_transaction.skipped(); !skipped.isEmpty()) {
            m_python.environments()->setSkipped(skipped);
            // the rest is done, and these would only be skipped again
            const auto gone = !success ? 0 : m_pending.python.removeIf([&skipped](const PendingPython& entry) {
                return std::ranges::any_of(skipped, [&entry](const python::Skipped& other) { return entry.key == PendingPython::keyIn(other.environment, other.id); });
            });
            if (gone > 0) {
                emit pendingChanged();
            }
        }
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
                // more may have been queued while these were at work
                m_pending.flatpak.removeIf([this](const PendingFlatpak& app) {
                    return std::ranges::any_of(m_applyingFlatpaks, [&app](const PendingFlatpak& done) { return done.is(app.id, app.key); });
                });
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
    connect(&m_appImages, &AppImageClient::done, this, &Backend::recordDone);
    connect(&m_binaries, &BinaryClient::done, this, &Backend::recordDone);
    connect(&m_clones, &CloneClient::done, this, &Backend::recordDone);
    connect(&m_git, &GitClient::done, this, &Backend::recordDone);
    connect(&m_source, &SourceClient::done, this, &Backend::recordDone);
    connect(&m_flatpak, &FlatpakClient::changed, this, &Backend::recordFlatpaks);
    connect(&m_python, &PythonClient::changed, this, &Backend::recordPython);
    connect(&m_flatpak, &FlatpakClient::changed, this, &Backend::prunePendingFlatpak);
    connect(&m_python, &PythonClient::changed, this, &Backend::prunePendingPython);
    connect(&m_python, &PythonClient::codeFoldersChanged, this, [this] { m_settings.setValue(u"python/codeFolders"_s, m_python.codeFolders()); });
    auto* environments = m_python.environments();
    connect(environments, &PythonEnvironments::managedChanged, this, [this, environments] { m_settings.setValue(u"python/environments"_s, environments->managed()); });
    connect(environments, &PythonEnvironments::foundChanged, this, [this, environments] { m_settings.setValue(u"python/foundEnvironments"_s, environments->found()); });
    connect(environments, &PythonEnvironments::savedChanged, this, [this, environments] { m_settings.setValue(u"python/environmentDetails"_s, environments->saved()); });
    connect(environments, &PythonEnvironments::notice, this, &Backend::notice);
    // with those a change is only over once both have read everything again
    connect(&m_python, &PythonClient::loadingChanged, this, &Backend::recordPython);
    connect(environments, &PythonEnvironments::loadingChanged, this, &Backend::recordPython);
    connect(&m_python, &PythonClient::loadingChanged, this, &Backend::prunePendingPython);
    connect(environments, &PythonEnvironments::loadingChanged, this, &Backend::prunePendingPython);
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

void Backend::scanInstalled() {
    InstalledScan::Wanted wanted;
    for (const auto& package : m_list.packages()) {
        if (package.installed() && package.foreign()) {
            wanted.packages << package.name;
        }
    }
    for (const auto& app : m_appImages.apps()) {
        if (!app.missing) {
            wanted.apps.append({.kind = u"appimage"_s, .name = app.name, .file = app.path});
        }
    }
    for (const auto& program : m_binaries.tracked()) {
        wanted.apps.append({.kind = u"program"_s, .name = program.name, .file = program.path});
    }
    if (!wanted.isEmpty()) {
        m_installedScan.start(wanted);
    }
}

void Backend::openVirusTotal(const QString& sha256) {
    if (!sha256.isEmpty()) {
        QDesktopServices::openUrl(QUrl("https://www.virustotal.com/gui/file/"_L1 + sha256));
    }
}

void Backend::openVirusTotalFor(const QString& path) {
    QtConcurrent::run([path] {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        QFile file(path);
        return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? QString::fromLatin1(hash.result().toHex()) : QString();
    }).then(this, [this, path](const QString& sha256) {
        if (sha256.isEmpty()) {
            emit notice(tr("%1 could not be read.").arg(path));
        } else {
            openVirusTotal(sha256);
        }
    });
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

bool Backend::ready() {
    m_transaction.dismiss();  // a result that is still on show is no reason to wait
    if (m_transaction.state() == Transaction::Idle) {
        return true;
    }
    emit notice(tr("“%1” is not finished yet. Try again when it is.").arg(m_transaction.title()));
    return false;
}

void Backend::removeStray(const QString& path) {
    if (ready()) {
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
    connect(&m_source, &SourceClient::needsPackages, this, [this](const QStringList& names) {
        if (ready()) {
            m_transaction.prepare(Transaction::InstallNeeded, names);
        }
    });
    connect(&m_source, &SourceClient::readyToBuild, this, [this](const QString& name) {
        if (ready()) {
            m_transaction.prepareBuild(name, m_source.startBuild());
        }
    });
    connect(&m_source, &SourceClient::packaged, &m_git,
        [this](const QString& path, const QByteArray& sha256, const gitprojects::Package& package) { m_git.reviewBuilt(path, sha256, package); });
    connect(&m_binaries, &BinaryClient::packaged, &m_git, &GitClient::reviewBuilt);
    connect(&m_git, &GitClient::updateOfPrograms, &m_binaries, &BinaryClient::fetchPackage);
    // a problem of a recipe is said on its page, unless that was left while the build went on
    connect(&m_source, &SourceClient::problemChanged, this, [this] {
        if (m_recipeLeft && !m_source.problem().isEmpty()) {
            emit notice(m_source.problem());
            endRecipe();
        }
    });
    // the window can be used while an operation runs, which must not lose what it works on
    connect(&m_transaction, &Transaction::stateChanged, this, [this] {
        const bool held = m_transaction.state() == Transaction::Running && isOfReview(m_transaction.kind());
        m_git.setHeld(held);
        m_source.setHeld(held);
    });
    // the next step comes by itself; only a failure is left on screen
    connect(
        &m_transaction, &Transaction::finished, this,
        [this](bool success) {
            const auto kind = m_transaction.kind();
            if (kind == Transaction::InstallFile && m_packageLeft) {
                endPackageReview();  // an installed one has ended already
            }
            if (!success && m_recipeLeft && isOfReview(kind)) {
                endRecipe();
            }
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

bool Backend::isOfReview(Transaction::Kind kind) {
    return kind == Transaction::InstallNeeded || kind == Transaction::BuildSource || kind == Transaction::InstallFile;
}

void Backend::openPackageReview() {
    m_packageLeft = false;
}

void Backend::leavePackageReview() {
    // pacman may be about to read the file
    if (m_transaction.state() == Transaction::Running && m_transaction.kind() == Transaction::InstallFile) {
        m_packageLeft = true;
    } else {
        endPackageReview();
    }
}

void Backend::endPackageReview() {
    m_packageLeft = false;
    m_git.endReview();
    if (m_recipeLeft) {
        endRecipe();  // the package came from it, and its page is gone too
    }
}

void Backend::openRecipe() {
    m_recipeLeft = false;
}

void Backend::leaveRecipe() {
    // the build works in the folder that ending removes, and what it made is still to be reviewed
    if (m_transaction.state() == Transaction::Running && isOfReview(m_transaction.kind())) {
        m_recipeLeft = true;
    } else {
        endRecipe();
    }
}

void Backend::endRecipe() {
    m_recipeLeft = false;
    m_source.end();
}

void Backend::installReviewed(const QStringList& strays) {
    if (const auto review = m_git.review(); !review.name.isEmpty() && review.problem.isEmpty() && ready()) {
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
    if (!m_flatpakEnabled || !ready()) {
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
    m_applyingFlatpaks = m_pending.flatpak;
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
            m_pending.python.removeIf([&key](const PendingPython& entry) { return entry.environment == key; });
            m_pending.python.append({key, package.name, package.summary, package.origin, action, {}, {}});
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
    m_pending.python.append({key, project.request, project.summary, u"uv"_s, u"install"_s, {}, {}, project.version});
    emit pendingChanged();
}

void Backend::addToPythonApp(const QString& key, const PythonProject& project) {
    const auto id = python::normalized(project.name);
    if (!project.request.isEmpty() && m_python.canAdd(key, id)) {
        changePythonApp(key, {{}, project.request, project.summary, {}, u"add"_s, {}, {}, project.version}, id);
    }
}

void Backend::takeFromPythonApp(const QString& key, const QString& name) {
    const auto part = m_python.part(key, name);
    if (m_python.canTake(key, part.id)) {
        changePythonApp(key, {{}, part.name, part.summary, {}, u"take"_s, {}, {}}, part.id);
    }
}

void Backend::updateInPythonProject(const QString& key, const QString& name) {
    const auto part = m_python.part(key, name);
    if (m_python.environments()->canChange(key) && !m_python.environments()->latest(key, part.id).isEmpty()) {
        changePythonApp(key, {{}, part.name, part.summary, {}, u"update"_s, {}, {}}, part.id);
    }
}

void Backend::changePythonApp(const QString& key, PendingPython entry, const QString& id) {
    if (std::ranges::contains(m_pending.python, key, &PendingPython::key)) {
        return;  // the app itself is to change
    }
    const auto app    = m_python.host(key);
    entry.key         = PendingPython::keyIn(key, id);
    entry.origin      = app.origin;
    entry.environment = key;
    entry.app         = app.name;
    m_pending.python.removeIf([&entry](const PendingPython& other) { return other.key == entry.key; });
    m_pending.python.append(entry);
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
    if (!ready()) {
        return;  // before the files that a running operation reads are replaced
    }
    python::Changes changes;
    QStringList keys;
    QStringList moved;
    QList<PlanEntry> plan;
    bool installs  = false;
    bool downloads = false;
    QStringList taken;
    QStringList kept;
    QStringList alone;
    QList<python::Release> releases;  // the ones that are known before pip or uv decide
    for (const auto& entry : std::as_const(m_pending.python)) {
        if (!entry.environment.isEmpty()) {
            const auto app = m_python.host(entry.environment);
            const auto id  = entry.key.sliced(entry.environment.size() + 1);
            const bool add = entry.action == "add"_L1;
            if (app.name.isEmpty()) {
                continue;
            }
            const bool update = entry.action == "update"_L1;
            const auto newest = update ? m_python.environments()->latest(app.key, id) : QString();
            if (update && newest.isEmpty()) {
                continue;
            }
            if (add || update) {
                releases.append({.name = id, .version = add ? entry.version : newest});
            }
            const bool ofProject = app.origin == "project"_L1;
            if (ofProject) {
                auto project = std::ranges::find(changes.projects, app.key, [](const python::ProjectChange& other) { return other.environment.key; });
                if (project == changes.projects.end()) {
                    project = changes.projects.insert(changes.projects.end(), {.environment = m_python.environments()->environment(app.key), .add = {}, .remove = {}, .update = {}, .constraintsFile = {}});
                }
                if (update) {
                    project->update.insert(id, newest);
                } else {
                    (add ? project->add : project->remove) << (add ? entry.name : id);
                }
            }
            auto change = ofProject ? changes.environments.end() : std::ranges::find(changes.environments, app.key, [](const python::EnvironmentChange& other) { return other.app.key; });
            if (!ofProject && change == changes.environments.end()) {
                change = changes.environments.insert(changes.environments.end(), {.app = app, .add = {}, .remove = {}});
            }
            if (!ofProject) {
                (add ? change->add : change->remove) << (add ? entry.name : id);
            }
            const auto shown = tr("%1 in %2").arg(entry.name, app.name);
            const auto part  = m_python.part(app.key, id);
            plan.append({shown, update ? newest : part.version, true, !add && !update, !add});
            installs  = true;
            downloads = downloads || add || update;
            if (!add && !update) {
                // uv pip only takes out what it is told to
                const bool plain = ofProject && m_python.environments()->environment(app.key).manager != "uv"_L1;
                (plain ? alone : part.neededBy.isEmpty() ? taken : kept) << shown;
            }
            continue;
        }
        if (entry.action == "install"_L1) {
            changes.install << entry.name;
            releases.append({.name = entry.key.sliced(1), .version = entry.version});
            plan.append({entry.name, {}, true, false, false});
            installs  = true;
            downloads = true;
            continue;
        }
        const auto package = m_python.package(entry.key);
        const bool remove  = entry.action == "remove"_L1;
        if (package.name.isEmpty()) {
            continue;
        }
        (remove ? changes.remove : entry.action == "move"_L1 ? changes.move : changes.repair) << package;
        plan.append({package.name, package.version, true, remove, remove});
        installs  = installs || !remove;
        downloads = downloads || !remove;
        if (entry.action == "move"_L1) {
            moved << package.name;
        }
    }
    for (const auto& package : changes.uninstalled()) {
        keys << package.key;
    }
    auto texts = m_python.warnings(releases);
    if (downloads) {
        const bool apps = !changes.install.isEmpty() || !changes.move.isEmpty() || !changes.repair.isEmpty() || !changes.environments.isEmpty();
        texts << (apps ? tr("What is installed is downloaded for your user. Nobody has checked it, and installing a package can run its code. An app from uv has an environment of its own.")
                       : tr("What is installed is downloaded for your user. Nobody has checked it, and installing a package can run its code."));
    }
    if (!moved.isEmpty()) {
        texts << tr("These move from pip to uv, once uv has shown that it can install them: %1. Your own scripts can't import them any more.").arg(moved.join(", "_L1));
    }
    if (!changes.environments.isEmpty()) {
        QStringList apps;
        for (const auto& change : std::as_const(changes.environments)) {
            apps << change.app.name;
        }
        texts << tr("The environments of these apps change: %1. The apps keep their version. If what is added does not fit in there, it is not put in.").arg(apps.join(", "_L1));
    }
    if (!changes.projects.isEmpty()) {
        QStringList uv;
        QStringList plain;
        for (const auto& change : std::as_const(changes.projects)) {
            (change.environment.manager == "uv"_L1 ? uv : plain) << change.environment.name;
        }
        if (!uv.isEmpty()) {
            texts << tr("In these projects uv changes pyproject.toml and uv.lock too, so that they stay in step: %1. It can take out what was put into the environment in another way.").arg(uv.join(", "_L1));
        }
        if (!plain.isEmpty()) {
            texts << tr("In these projects only the environment changes: %1. If a file such as requirements.txt lists what they need, change that yourself.").arg(plain.join(", "_L1));
        }
    }
    QStringList against;
    QStringList special;
    QStringList listed;
    QStringList other;
    bool files = false;
    for (const auto& change : std::as_const(changes.projects)) {
        const auto& project = change.environment;
        const auto shown    = [&project](const QString& name) { return tr("%1 in %2").arg(name, project.name); };
        files               = files || (project.manager != "uv"_L1 && !project.listed.isEmpty() && !(change.add.isEmpty() && change.update.isEmpty()));
        for (const auto& [id, newest] : change.update.asKeyValueRange()) {
            if (const auto asked = python::askedInsteadOf(project, id, newest); !asked.isEmpty()) {
                against << tr("%1 (%2)").arg(shown(id + u' ' + newest), asked);
            }
            const auto part = std::ranges::find(project.inside, id, &PythonPart::id);
            if (const auto build = part != project.inside.end() ? python::specialBuild(part->version) : QString(); !build.isEmpty() && build != python::specialBuild(newest)) {
                special << tr("%1 (%2)").arg(shown(id), part->version);
            }
        }
        QSet<QString> named;
        for (const auto& entry : project.listed) {
            if (entry.limitOnly || named.contains(entry.id)) {
                continue;
            }
            named.insert(entry.id);
            if (change.remove.contains(entry.id)) {
                listed << tr("%1 (%2)").arg(shown(entry.name), entry.file);
            }
            // uv goes by pyproject.toml in its own projects
            const bool added = std::ranges::any_of(change.add, [&entry](const QString& name) { return python::normalized(name.section(u'[', 0, 0)) == entry.id; });
            if (added && !entry.wanted.isEmpty() && entry.version.isEmpty() && project.manager != "uv"_L1) {
                other << tr("%1 (%2)").arg(shown(entry.name + u' ' + entry.wanted), entry.file);
            }
        }
    }
    if (!against.isEmpty()) {
        against.sort();
        // the first thing to read
        texts.prepend(tr("⚠ These go against what the project asks for: %1. It may not work with them, and installing from that file again brings the other version back.").arg(against.join(", "_L1)));
    }
    if (!special.isEmpty()) {
        special.sort();
        texts.prepend(tr("⚠ These are special builds, for a certain graphics card for example, and the update puts the regular ones in their place: %1. The project may not work as before with them.").arg(special.join(", "_L1)));
    }
    if (!listed.isEmpty()) {
        texts << tr("⚠ The project still asks for these, which are taken out: %1.").arg(listed.join(", "_L1));
    }
    if (!other.isEmpty()) {
        texts << tr("These are added in the version the project asks for: %1.").arg(other.join(", "_L1));
    }
    if (files) {
        texts << tr("Everything else that fits the requirements files stays that way.");
    }
    if (std::ranges::any_of(changes.projects, [](const python::ProjectChange& change) { return change.environment.manager != "uv"_L1 && change.add.size() + change.update.size() > 1; })) {
        texts << tr("What can't be installed is skipped, and you are told why.");
    }
    if (!taken.isEmpty()) {
        texts << tr("These are taken out, together with what only they needed: %1. An app that uses one of them as a plugin loses that part.").arg(taken.join(", "_L1));
    }
    if (!alone.isEmpty()) {
        texts << tr("These are taken out: %1. What came along with them stays, and can be taken out afterwards.").arg(alone.join(", "_L1));
    }
    if (!kept.isEmpty()) {
        texts << tr("These stay in there as long as others in there need them, but no longer because you asked for them: %1.").arg(kept.join(", "_L1));
    }
    if (!keys.isEmpty()) {
        texts << m_python.consequences(keys, !changes.move.isEmpty() || !changes.repair.isEmpty());
    }
    const auto constraints = pythonConstraints(keys);
    for (qsizetype i = 0; i < changes.projects.size(); ++i) {
        auto& change           = changes.projects[i];
        change.constraintsFile = m_pythonScratch->filePath(u"environment-%1.txt"_s.arg(i));
    }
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
    if (!ready()) {
        return;  // as above
    }
    QList<PythonPackage> packages;
    QList<PlanEntry> plan;
    m_updatingPython.clear();
    for (const auto& update : m_python.updates()) {
        if (m_pythonEnabled && keys.contains(update.key)) {
            packages << m_python.package(update.key);
            m_updatingPython << update.key;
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
        if (!entry.environment.isEmpty()) {
            const auto id = entry.key.sliced(entry.environment.size() + 1);
            const auto* environments = m_python.environments();
            if (m_python.loading() || environments->loading()) {
                return false;
            }
            return entry.action == "add"_L1  ? !m_python.canAdd(entry.environment, id)
                : entry.action == "update"_L1 ? !environments->canChange(entry.environment) || environments->latest(entry.environment, id).isEmpty()
                                              : !m_python.canTake(entry.environment, id);
        }
        return !(entry.action == "move"_L1 ? m_python.canMove(entry.key) : entry.action == "repair"_L1 ? m_python.canRepair(entry.key) : m_python.canRemove(entry.key));
    });
    if (gone > 0) {
        emit pendingChanged();
    }
}

void Backend::updateFlatpaks() {
    if (m_flatpakEnabled && ready()) {
        m_updatingFlatpaks.clear();
        for (const auto& update : m_flatpak.updates()) {
            m_updatingFlatpaks << update.ref;
        }
        m_transaction.prepareFlatpak(Transaction::FlatpakUpdate, {}, {u"update"_s, u"--noninteractive"_s});
    }
}

bool Backend::updateChosenFlatpaks() {
    if (!m_flatpakEnabled || !ready()) {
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
        m_updatingFlatpaks = refs;
        m_transaction.prepareFlatpak(Transaction::FlatpakUpdate, names, QStringList{u"update"_s, u"--noninteractive"_s} + refs);
    }
    return true;
}

void Backend::addFlathub() {
    if (m_flatpakEnabled && m_flatpak.available() && ready()) {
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
            recordPackages();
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
    m_installedScan.prune();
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
    // paru may have been installed or removed, by this app or outside of it
    if (const bool paru = !QStandardPaths::findExecutable(u"paru"_s).isEmpty(); paru != m_paruAvailable) {
        m_paruAvailable = paru;
        emit paruAvailableChanged();
    }
    if (m_checks == Checks::OnRequest) {
        m_git.refresh();  // a small file, which tells where a package came from
        return;
    }
    checkSources();
}

void Backend::checkSources() {
    const bool first = !std::exchange(m_loadedOnce, true);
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
    } else if (ready()) {
        m_transaction.prepareChanges(m_pending.install, m_pending.remove, companionsOf(m_pending.install));
    }
}

void Backend::beginQueue() {
    m_queue = QDateTime::currentMSecsSinceEpoch();
}

void Backend::rememberBefore() {
    if (m_transaction.state() != Transaction::Running) {
        return;
    }
    m_operation     = m_queue != 0 ? m_queue : QDateTime::currentMSecsSinceEpoch();
    const auto kind = m_transaction.kind();
    switch (kind) {
    case Transaction::Install:
    case Transaction::Remove:
    case Transaction::Upgrade:
    case Transaction::Apply:
    case Transaction::AurInstall:
    case Transaction::InstallNeeded:
    case Transaction::InstallFile: {
        // what an update was given is what it leaves out
        const auto requested = kind == Transaction::Upgrade ? QStringList() : m_transaction.requested();
        // the last operation may not have been compared yet
        if (!m_packagesBefore) {
            m_packagesBefore      = PackagesBefore{.list = m_list, .requested = {}, .wanted = {}, .doubtful = {}};
            m_packagesBefore->run = m_operation;
        }
        m_packagesBefore->nextRun = m_operation;
        m_packagesBefore->requested += requested;
        m_packagesBefore->requested += m_transaction.replacements();
        m_packagesBefore->fromAur  = kind == Transaction::AurInstall;
        m_packagesBefore->removing = kind == Transaction::Remove || kind == Transaction::Apply;
        m_packagesBefore->wanted.clear();
        const auto want = [&](const QString& name, const QString& version) {
            const auto* known = m_list.find(name);
            auto item = known != nullptr ? historyItem(*known, requested) : HistoryItem();
            if (known == nullptr) {
                item.kind   = u"package"_s;
                item.name   = name;
                item.title  = name;
                item.source = kind == Transaction::AurInstall ? u"aur"_s : item.kind;
            }
            item.previous  = item.version;
            item.version   = version;
            item.requested = true;
            m_packagesBefore->wanted << item;
        };
        for (const auto& entry : m_transaction.plan()) {
            if (entry.requested || kind == Transaction::Upgrade) {
                want(entry.name, entry.removing ? QString() : entry.version);
            }
        }
        if (m_packagesBefore->wanted.isEmpty()) {
            for (const auto& name : requested) {
                want(name, {});
            }
        }
        break;
    }
    case Transaction::FlatpakApply:
    case Transaction::FlatpakUpdate: rememberFlatpaks(); break;
    case Transaction::PythonRemove:
    case Transaction::PythonUpdate:
    case Transaction::PythonApply: rememberPython(); break;
    default: break;
    }
}

void Backend::rememberFlatpaks() {
    ItemsBefore before{.items = {}, .environments = {}, .run = m_operation};
    if (m_transaction.kind() == Transaction::FlatpakUpdate) {
        for (const auto& update : m_flatpak.updates()) {
            if (m_updatingFlatpaks.contains(update.ref)) {
                HistoryItem item;
                item.kind      = u"flatpak"_s;
                item.name      = update.id;
                item.title     = update.title;
                item.source    = item.kind;
                item.version   = update.version;
                item.previous  = update.installedVersion;
                item.requested = update.isApp;
                before.items.append({item, update.ref, QueuedBefore::Update});
            }
        }
    } else {
        for (const auto& app : std::as_const(m_pending.flatpak)) {
            const auto known = m_flatpak.app(app.id, app.key);
            HistoryItem item;
            item.kind    = u"flatpak"_s;
            item.name    = app.id;
            item.title   = app.title;
            item.summary = known.summary;
            item.source  = item.kind;
            item.version = app.removal() ? known.installedVersion : known.version;
            before.items.append({item, app.key, app.removal() ? QueuedBefore::Remove : QueuedBefore::Add});
        }
    }
    m_flatpaksBefore = std::move(before);
}

void Backend::rememberPython() {
    ItemsBefore before{.items = {}, .environments = {}, .run = m_operation};
    const auto update = [&before](const PythonPackage& package, const QString& latest) {
        HistoryItem item;
        item.kind     = u"python"_s;
        item.name     = python::normalized(package.name);
        item.title    = package.name;
        item.summary  = package.summary;
        item.source   = package.origin;
        item.version  = latest;
        item.previous = package.version;
        item.place    = package.location;
        before.items.append({item, package.key, QueuedBefore::Update});
    };
    if (m_transaction.kind() == Transaction::PythonUpdate) {
        const auto updates = m_python.updates();
        for (const auto& key : std::as_const(m_updatingPython)) {
            const auto known = std::ranges::find(updates, key, &PythonUpdate::key);
            update(m_python.package(key), known != updates.end() ? known->latest : QString());
        }
        m_pythonBefore = std::move(before);
        return;
    }
    for (const auto& entry : std::as_const(m_pending.python)) {
        if (!entry.environment.isEmpty()) {
            const auto app  = m_python.host(entry.environment);
            const bool take = entry.action == "take"_L1;
            if (!before.environments.contains(entry.environment)) {
                before.environments.insert(entry.environment, m_python.parts(entry.environment));
            }
            HistoryItem item;
            item.kind        = u"python"_s;
            item.name        = entry.key.sliced(entry.environment.size() + 1);
            item.title       = tr("%1 in %2").arg(entry.name, entry.app);
            item.summary     = entry.summary;
            item.source      = entry.origin;
            item.version     = m_python.part(entry.environment, item.name).version;
            item.environment = entry.environment;
            if (entry.action == "update"_L1) {
                item.previous = item.version;
                item.version  = m_python.environments()->latest(entry.environment, item.name);
                before.items.append({item, entry.key, QueuedBefore::Update});
                continue;
            }
            // as it was asked for, which may have been a certain version
            const auto asked = std::ranges::find_if(app.with, [&item](const QString& other) {
                const auto known = python::parseRequirement(other);
                return known && known->key == item.name;
            });
            item.request = !take || asked == app.with.end() ? entry.name : *asked;
            before.items.append({item, entry.key, take ? QueuedBefore::Remove : QueuedBefore::Add});
            continue;
        }
        const bool removal = entry.action == "remove"_L1;
        const auto package = m_python.package(entry.key);
        HistoryItem item;
        item.kind    = u"python"_s;
        item.name    = removal ? python::normalized(package.name) : entry.key.sliced(1);
        item.title   = entry.name;
        item.summary = entry.summary;
        item.source  = entry.origin;
        item.version = package.version;
        if (!removal && entry.action != "install"_L1) {
            item.place = package.location;
            if (entry.action == "move"_L1) {
                item.previous = item.source;
                item.version  = u"uv"_s;
                item.source   = item.version;
            }
            before.items.append({item, entry.key, QueuedBefore::Keep});
            continue;
        }
        if (removal) {
            item.place = package.location;
            QStringList kept;
            for (const auto& other : m_python.packages()) {
                const bool stays = !std::ranges::any_of(m_pending.python, [&other](const PendingPython& pending) { return pending.action == "remove"_L1 && pending.key == other.key; });
                if (stays && python::normalized(other.name) == item.name) {
                    kept << other.location;
                }
            }
            item.kept = kept.join(u'\n');
        }
        // only an app has an environment of its own to be installed into
        if (removal && (entry.origin == "uv"_L1 || entry.origin == "pipx"_L1)) {
            item.request = !package.request.isEmpty() ? package.request : package.address.isEmpty() ? package.name : QString();
        }
        before.items.append({item, entry.key, removal ? QueuedBefore::Remove : QueuedBefore::Add});
    }
    m_pythonBefore = std::move(before);
}

void Backend::recordEnd(bool success) {
    const auto kind = m_transaction.kind();
    switch (kind) {
    case Transaction::RateMirrors:
    case Transaction::RefreshFiles:
    case Transaction::MarkExplicit:
    case Transaction::MarkDependency:
    case Transaction::FlatpakSetup: return;  // no app was to change
    case Transaction::BuildSource:
        if (success) {
            return;  // what was built is installed next
        }
        break;
    default: break;
    }
    auto run = HistoryRun::now();
    run.id   = m_operation;
    if (!success) {
        run = HistoryRun::failure(m_transaction.title(), m_transaction.failureReason(), m_transaction.logEnd(80));
        run.id = m_operation;
        if (m_packagesBefore && !m_transaction.isFlatpak() && !m_transaction.isPython()) {
            m_packagesBefore->doubtful += std::exchange(m_packagesBefore->wanted, {});
        }
    } else if (const auto remark = m_transaction.remark(); !remark.isEmpty()) {
        run    = HistoryRun::failure(m_transaction.title(), tr("The rest was done, but this was skipped:\n%1").arg(remark), m_transaction.logEnd(80));
        run.id = m_operation;
    }
    run.actions = {m_transaction.title()};
    if (m_transaction.isFlatpak() && m_flatpaksBefore) {
        m_flatpaksBefore->success = success;
    } else if (m_transaction.isPython() && m_pythonBefore) {
        m_pythonBefore->success = success;
    } else if (kind == Transaction::RemoveFile) {
        for (const auto& path : m_transaction.strays()) {
            HistoryItem item;
            item.kind    = u"program"_s;
            item.name    = path;
            item.title   = QFileInfo(path).fileName();
            item.summary = path;
            item.source  = item.kind;
            (success ? run.removed : run.missed) << item;
        }
    }
    m_history.record(std::move(run));
}

void Backend::recordDone(HistoryRun run) {
    run.id = m_gitUpdates.running() ? m_queue : 0;
    m_history.record(std::move(run));
}

HistoryItem Backend::historyItem(const Package& package, const QStringList& requested) const {
    HistoryItem item;
    item.kind      = u"package"_s;
    item.name      = package.name;
    item.title     = package.title;
    item.summary   = package.summary;
    item.source    = package.source();
    item.version   = package.installedVersion;
    item.requested = requested.contains(package.name);
    if (package.foreign()) {
        const auto projects = m_git.packages();
        if (const auto project = std::ranges::find(projects, package.name, &GitPackage::name); project != projects.end()) {
            item.source = u"package"_s;
            item.page   = project->page;
        } else if (std::ranges::contains(m_aur.installed(), package.name, &AurPackage::name)) {
            item.source = u"aur"_s;
        }
    }
    return item;
}

void Backend::recordPackages() {
    // a list that was read before the operation ended is followed by another one
    if (!m_packagesBefore || m_reloadQueued) {
        return;
    }
    auto run = HistoryRun::now();
    run.id   = m_packagesBefore->run;
    for (const auto& package : m_packagesBefore->list.packages()) {
        const auto* now = package.installed() ? m_list.find(package.name) : nullptr;
        if (!package.installed()) {
            continue;
        }
        if (now == nullptr || !now->installed()) {
            auto item = historyItem(package, m_packagesBefore->requested);
            // an installation only removes what the new package takes the place of
            item.requested = item.requested || !m_packagesBefore->removing;
            run.removed << item;
        } else if (now->installedVersion != package.installedVersion) {
            auto item      = historyItem(*now, m_packagesBefore->requested);
            item.previous  = package.installedVersion;
            item.requested = true;
            item.summary.clear();  // there can be hundreds, which are only listed by name
            run.updated << item;
        }
    }
    for (const auto& package : m_list.packages()) {
        const auto* before = package.installed() ? m_packagesBefore->list.find(package.name) : nullptr;
        if (package.installed() && (before == nullptr || !before->installed())) {
            auto item = historyItem(package, m_packagesBefore->requested);
            if (m_packagesBefore->fromAur && package.foreign()) {
                item.source = u"aur"_s;
            }
            run.added << item;
        }
    }
    for (const auto& item : std::as_const(m_packagesBefore->doubtful)) {
        const auto* before = m_packagesBefore->list.find(item.name);
        const auto* now    = m_list.find(item.name);
        if ((before != nullptr ? before->installedVersion : QString()) == (now != nullptr ? now->installedVersion : QString())) {
            run.missed << item;
        }
    }
    if (m_transaction.state() == Transaction::Running) {
        // the next operation has begun, and the rest is of that one
        m_packagesBefore->list = m_list;
        m_packagesBefore->doubtful.clear();
        m_packagesBefore->run = m_packagesBefore->nextRun;
    } else {
        m_packagesBefore.reset();
    }
    m_history.record(std::move(run));
}

void Backend::recordFlatpaks() {
    if (!m_flatpaksBefore || m_flatpak.loading() || !m_flatpak.available() || m_transaction.state() == Transaction::Running) {
        return;
    }
    const auto before = *std::exchange(m_flatpaksBefore, std::nullopt);
    auto run          = HistoryRun::now();
    run.id            = before.run;
    for (const auto& [known, key, change] : before.items) {
        auto item = known;
        if (change == QueuedBefore::Update) {
            const auto version = m_flatpak.installedVersion(key);
            // an update may keep the version, so after a failure it is not known to be there
            const bool done = before.success || version != item.previous;
            if (done && !version.isEmpty()) {
                item.version = version;
            }
            (done ? run.updated : run.missed) << item;
            continue;
        }
        const bool removal = change == QueuedBefore::Remove;
        const bool there   = removal ? !m_flatpak.removeArguments(key).isEmpty() : m_flatpak.app(item.name, {}).installed;
        (there == removal ? run.missed : removal ? run.removed : run.added) << item;
    }
    m_history.record(std::move(run));
}

void Backend::recordPython() {
    if (!m_pythonBefore || m_transaction.state() == Transaction::Running || m_python.loading() || m_python.environments()->loading()) {
        return;
    }
    const auto before = *std::exchange(m_pythonBefore, std::nullopt);
    auto run          = HistoryRun::now();
    run.id            = before.run;
    QSet<QString> named;
    for (const auto& [known, key, change] : before.items) {
        auto item = known;
        named.insert(item.environment + u':' + item.name);
        switch (change) {
        case QueuedBefore::Add: (isBack(item, 0, 0, 0) ? run.added : run.missed) << item; break;
        case QueuedBefore::Remove: {
            const bool gone = item.environment.isEmpty() ? m_python.package(key).name.isEmpty() : !isBack(item, 0, 0, 0);
            (gone ? run.removed : run.missed) << item;
            break;
        }
        case QueuedBefore::Keep: (before.success ? run.updated : run.missed) << item; break;
        case QueuedBefore::Update: {
            QString version;
            if (!item.environment.isEmpty()) {
                version = m_python.part(item.environment, item.name).version;
            } else {
                // the record of another version is another one
                for (const auto& package : m_python.packages()) {
                    if (package.location == item.place && package.origin == item.source && python::normalized(package.name) == item.name) {
                        version = package.version;
                    }
                }
            }
            // newer source code can have the same version
            const bool done = version != item.previous || (before.success && item.version.isEmpty());
            if (done) {
                item.version = version;
            }
            (done ? run.updated : run.missed) << item;
            break;
        }
        }
    }
    // what else changed in the environments, along with that
    for (const auto& [environment, old] : before.environments.asKeyValueRange()) {
        const auto now = m_python.parts(environment);
        if (old.isEmpty() || now.isEmpty()) {
            continue;  // it was not read in full
        }
        const auto app  = m_python.host(environment);
        const auto note = [&](QList<HistoryItem>& list, const PythonPart& part, const QString& previous) {
            if (named.contains(environment + u':' + part.id)) {
                return;
            }
            HistoryItem item;
            item.kind        = u"python"_s;
            item.name        = part.id;
            item.title       = tr("%1 in %2").arg(part.name, app.name);
            item.source      = app.origin;
            item.version     = part.version;
            item.previous    = previous;
            item.environment = environment;
            item.requested   = false;
            list << item;
        };
        for (const auto& part : now) {
            const auto known = std::ranges::find(old, part.id, &PythonPart::id);
            if (known == old.end()) {
                note(run.added, part, {});
            } else if (known->version != part.version) {
                note(run.updated, part, known->version);
            }
        }
        for (const auto& part : old) {
            if (!std::ranges::contains(now, part.id, &PythonPart::id)) {
                note(run.removed, part, {});
            }
        }
    }
    m_history.record(std::move(run));
}

bool Backend::isBack(const HistoryItem& item, int /*packages*/, int /*flatpaks*/, int /*python*/) const {
    if (item.kind == "flatpak"_L1) {
        return m_flatpak.app(item.name, {}).installed;
    }
    if (item.kind == "appimage"_L1) {
        return std::ranges::contains(m_appImages.apps(), item.name, &AppImageItem::id);
    }
    if (item.kind == "program"_L1 || item.kind == "clone"_L1) {
        return QFileInfo::exists(item.name);
    }
    if (!item.environment.isEmpty()) {
        return m_python.part(item.environment, item.name).role == "added"_L1;
    }
    if (item.kind == "python"_L1) {
        return std::ranges::any_of(m_python.packages(), [&item](const PythonPackage& package) {
            return python::normalized(package.name) == item.name && item.isCopy(package.origin, package.location);
        });
    }
    const auto* pkg = m_list.find(item.name);
    return pkg != nullptr && pkg->installed();
}

QString Backend::otherCopy(const HistoryItem& item, int python) const {
    if (item.kind != "python"_L1 || !item.environment.isEmpty() || isBack(item, 0, 0, python)
        || std::ranges::none_of(m_python.packages(), [&item](const PythonPackage& package) { return python::normalized(package.name) == item.name; })) {
        return {};
    }
    // without the folder it was in, a copy cannot be said to be another one
    return item.place.isEmpty() ? tr("A copy is installed") : tr("Another copy is installed");
}

bool Backend::isReturning(const HistoryItem& item) const {
    if (item.kind == "flatpak"_L1) {
        return isFlatpakPending(item.name, {});
    }
    if (item.kind == "python"_L1) {
        const auto queued = std::ranges::find(m_pending.python, PendingPython::keyIn(item.environment, item.name), &PendingPython::key);
        return queued != m_pending.python.end() && queued->action != "take"_L1;
    }
    return item.kind == "package"_L1 && (m_pending.install.contains(item.name) || std::ranges::contains(m_pending.aur, item.name, &AurPackage::name));
}

void Backend::putBack(const QList<HistoryItem>& items) {
    QStringList packages;
    QStringList elsewhere;
    for (const auto& item : items) {
        // AppImages, programs and clones are picked on the page of their project
        if (isBack(item, 0, 0, 0) || isReturning(item) || item.kind == "appimage"_L1 || item.kind == "program"_L1 || item.kind == "clone"_L1) {
            continue;
        }
        if (item.kind == "flatpak"_L1) {
            toggleFlatpakPending(item.name, {});
            if (!isReturning(item)) {
                emit notice(m_flatpakEnabled ? tr("%1 is not offered by the Flatpak sources any more.").arg(item.title)
                                             : tr("%1 is a Flatpak app. Turn on Flatpak in the settings to put it back.").arg(item.title));
            }
        } else if (item.kind == "python"_L1) {
            if (!m_pythonEnabled) {
                emit notice(tr("%1 is a Python app. Turn on Python in the settings to put it back.").arg(item.title));
            } else {
                PythonProject project;
                project.name    = item.name;
                project.request = item.request;
                project.summary = item.summary;
                if (item.environment.isEmpty()) {
                    queuePythonApp(project);
                } else {
                    addToPythonApp(item.environment, project);
                    if (!isReturning(item)) {
                        emit notice(tr("%1 can't be put back now. Look at the page of the app it was in.").arg(item.title));
                    }
                }
            }
        } else if (m_list.find(item.name) != nullptr) {
            packages << item.name;
        } else if (item.page.isEmpty()) {  // the page of a project is where its packages are
            elsewhere << item.name;
        }
    }
    queueMany(packages, false);
    lookUpInAur(elsewhere, [this](const AurPackage& package) {
        if (!isAurPending(package.name)) {
            toggleAurPending(package);
        }
    });
}

void Backend::keepRemoved(const HistoryItem& item) {
    const bool any = item.kind == "flatpak"_L1
        ? m_pending.flatpak.removeIf([&item](const PendingFlatpak& app) { return app.is(item.name, {}); }) > 0
        : item.kind == "python"_L1 ? m_pending.python.removeIf([&item](const PendingPython& entry) { return entry.key == PendingPython::keyIn(item.environment, item.name); }) > 0
                                   : m_pending.install.removeAll(item.name) + m_pending.aur.removeIf([&item](const AurPackage& package) { return package.name == item.name; }) > 0;
    if (any) {
        emit pendingChanged();
    }
}

void Backend::lookUpInAur(const QStringList& names, std::function<void(const AurPackage&)> found) {
    if (names.isEmpty()) {
        return;
    }
    const auto all = names.join(", "_L1);
    if (!m_aurEnabled) {
        emit notice(tr("The repositories do not have %1. Turn on the AUR in the settings to look there.").arg(all));
        return;
    }
    m_aur.lookUp(names, [this, names, all, found = std::move(found)](const QList<AurPackage>& packages, bool failed) {
        auto missing = names;
        for (const auto& package : packages) {
            missing.removeAll(package.name);
            found(package);
        }
        if (failed) {
            emit notice(tr("Could not ask the AUR about %1. Try again later.").arg(all));
        } else if (!missing.isEmpty()) {
            emit notice(tr("Neither the repositories nor the AUR have %1.").arg(missing.join(", "_L1)));
        }
    });
}

void Backend::findInAur(const QString& name) {
    lookUpInAur({name}, [this](const AurPackage& package) { emit aurPackageFound(package); });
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
    if (!names.isEmpty() && ready()) {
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
    if (!targets.isEmpty() && ready()) {
        m_transaction.prepare(Transaction::Remove, targets);
    }
}

void Backend::markExplicit(const QString& name) {
    if (const auto* pkg = m_list.find(name); pkg != nullptr && pkg->installed() && pkg->dependency && ready()) {
        m_transaction.prepare(Transaction::MarkExplicit, {name});
    }
}

void Backend::markDependency(const QString& name, const QStringList& requiredBy, const QStringList& optionalFor) {
    if (const auto* pkg = m_list.find(name); pkg != nullptr && pkg->installed() && !pkg->dependency && ready()) {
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

qint64 Backend::lastUpdate(const QString& key) const {
    const auto kind = key.section(u':', 0, 0);
    const auto id   = key.section(u':', 1);
    if (kind == "pacman"_L1) {
        const auto* package = m_list.find(id);
        return package != nullptr && package->installed() ? static_cast<qint64>(package->installDate) : 0;
    }
    // an update writes the file of a program anew, and git notes each time what is checked out changes
    QString file = id;
    if (kind == "appimage"_L1) {
        const auto apps  = m_appImages.apps();
        const auto found = std::ranges::find(apps, id, &AppImageItem::id);
        file             = found != apps.end() ? found->path : QString();
    } else if (kind == "clone"_L1) {
        file += "/.git/logs/HEAD"_L1;
    }
    const QFileInfo info(file);
    return !file.isEmpty() && info.exists() ? info.lastModified().toSecsSinceEpoch() : 0;
}

void Backend::holdWaiting() {
    QStringList held;
    for (const auto& update : m_aur.updates()) {
        if (m_pace.isWaiting(TagStore::packageKey(update.name))) {
            held << update.name;
        }
    }
    // one that waited already stays as it is: the user may have ticked it by hand
    auto skipped = m_skippedAurUpdates;
    for (const auto& name : std::as_const(held)) {
        if (!m_heldAurUpdates.contains(name) && !skipped.contains(name)) {
            skipped << name;
        }
    }
    skipped.removeIf([&](const QString& name) { return m_heldAurUpdates.contains(name) && !held.contains(name); });
    m_heldAurUpdates = std::move(held);
    skipAurUpdates(skipped);

    QStringList heldGit;
    QStringList fresh;
    for (const auto& update : m_gitUpdates.items()) {
        if (m_pace.isWaiting(update.pace)) {
            heldGit << update.key;
            if (!m_heldGitUpdates.contains(update.key)) {
                fresh << update.key;
            }
        }
    }
    m_heldGitUpdates = std::move(heldGit);
    m_gitUpdates.choose(fresh, false);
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
    if (!ready()) {
        return;
    }
    // a notice may have been published since the last look; the dialog waits for the answer
    m_updateNotice.check();
    m_transaction.prepare(Transaction::Upgrade, m_skippedUpdates);
}

bool Backend::canRateMirrors() const {
    return QFileInfo(QString::fromLatin1(helper::kRateMirrors)).isExecutable();
}

void Backend::rateMirrors() {
    if (canRateMirrors() && ready()) {
        m_transaction.prepare(Transaction::RateMirrors, {});
    }
}

void Backend::refreshFileLists() {
    if (ready()) {
        m_transaction.prepare(Transaction::RefreshFiles, {});
    }
}

void Backend::installFromAur(const QString& name) {
    installManyFromAur({name});
}

void Backend::installManyFromAur(const QStringList& names) {
    if (m_aurEnabled && m_paruAvailable && !names.isEmpty() && ready()) {
        const auto directories = m_aur.buildDirectories(names);
        if (!directories) {
            emit notice(directories.error());
            return;
        }
        m_transaction.prepareAur(names, *directories, m_aur.buildWorkingDirectory(), m_aur.buildFolder(), filescan::enabled() && filescan::available());
    }
}
