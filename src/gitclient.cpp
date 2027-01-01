// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitclient.hpp"

#include "appimagedesktop.hpp"
#include "gitrun.hpp"
#include "alpmdb.hpp"
#include "process.hpp"
#include "projectrecord.hpp"
#include "qt_utils.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <optional>

using namespace Qt::StringLiterals;
using Installed = gitprojects::Package;
using gitprojects::Project;
using gitprojects::Record;

namespace {

/// Where package files wait for a decision.
QString downloadFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/packages"_s;
}

appimage::Tracking tracking(const Installed& package) {
    return {.source = package.source, .asset = package.asset, .variant = package.variant, .release = package.release, .preReleases = package.preReleases};
}

/// The newer file of the release, if there is one, for a package that was not built from source.
const appimage::Asset* newerFile(const appimage::Release& release, const Installed& package) {
    return package.programs.isEmpty() ? appimage::newerPackage(release, tracking(package)) : appimage::newerProgram(release, tracking(package));
}

bool isFile(const QString& path) {
    const QFileInfo file(path);
    return file.isSymLink() || file.isFile();
}

QString describe(const alpmdb::PackageFile::Exposure& exposure) {
    using enum pi::alpm::PackageFile::Exposure::Kind;
    switch (exposure.kind) {
    case SetId: return GitClient::tr("%1 runs with the rights of its owner, whoever starts it.").arg(exposure.path);
    case Hook: return GitClient::tr("%1 is run as root during later package operations.").arg(exposure.path);
    case Privileges: return GitClient::tr("%1 changes who may act as root.").arg(exposure.path);
    case Service: return GitClient::tr("%1 can start things for the whole system.").arg(exposure.path);
    case Login: return GitClient::tr("%1 can start things when someone logs in.").arg(exposure.path);
    }
    return exposure.path;
}

/// Reads a downloaded package. What is wrong with a file that is none is in `problem`, and
/// there is no name then. `ours` says that the installed one came from the same project.
PackageReview readPackage(const QString& path, const Installed& package, const QString& fileName, bool verified, const QString& ours) {
    const auto found = alpmdb::inspect(path);
    PackageReview review;
    if (!found) {
        review.problem = found.error();
        return review;
    }
    const auto source = appimage::sourceFromValue(package.source);
    review.name             = found->name;
    review.version          = found->version;
    review.installedVersion = found->installedVersion;
    review.description      = found->description;
    review.url              = found->url;
    review.packager         = found->packager;
    review.built   = found->buildDate > 0 ? QLocale().toString(QDateTime::fromSecsSinceEpoch(found->buildDate).date(), QLocale::ShortFormat) : QString();
    review.size    = qt_utils::format_size(found->installSize);
    review.depends = found->depends.join(u", "_s);
    review.file    = fileName;
    review.page    = source ? source->page() : QString();
    review.release = package.release;
    review.fromSource = !package.recipe.isEmpty();
    review.script  = found->script;
    if (!found->claims.isEmpty()) {
        review.problem = GitClient::tr("This package takes the place of %1 from the repositories, so it is not installed. Such a package could stand in for a part of the system without anyone noticing.")
                             .arg(QLocale().createSeparatedList(found->claims));
    }
    review.wrapped = !package.programs.isEmpty();
    for (const auto& program : found->programs) {
        const auto name  = program.section(u'/', -1);
        const auto owner = std::ranges::find(found->taken, program, &alpmdb::PackageFile::Owner::path);
        if (owner != found->taken.end()) {
            if (owner->package != found->name && review.problem.isEmpty()) {
                review.problem = GitClient::tr("%1 belongs to the installed package %2, and two packages cannot have the same file.").arg(program, owner->package);
            }
        } else if (isFile(program)) {
            review.strays << program;
        }
        if (const auto local = u"/usr/local/bin/"_s + name; isFile(local) && !std::ranges::contains(found->taken, local, &alpmdb::PackageFile::Owner::path)) {
            review.strays << local;
        }
        if (const auto own = QDir::homePath() + u"/.local/bin/"_s + name; review.wrapped && isFile(own)) {
            review.warnings << GitClient::tr("You also have %1 in ~/.local/bin, which is usually started in place of this one.").arg(name);
        }
    }
    for (const auto& owner : found->offered) {
        review.warnings << GitClient::tr("The repositories have %1 too, in the package %2. That one is checked and updated with the system, and the two cannot be installed at the same time.")
                               .arg(owner.path, owner.package);
    }
    if (!verified) {
        review.warnings << GitClient::tr("No checksum is listed for this file, so a damaged or exchanged download would not be noticed.");
    }
    if (!found->installedVersion.isEmpty()) {
        if (ours != found->name) {
            review.warnings << GitClient::tr("%1 is installed already, but it did not come from this project. It will be replaced.").arg(found->name);
        }
        if (alpmdb::vercmp(found->version, found->installedVersion) < 0) {
            review.warnings << GitClient::tr("This is version %1, which is older than the installed %2.").arg(found->version, found->installedVersion);
        }
    }
    for (const auto& exposure : found->exposures) {
        review.exposures << describe(exposure);
    }
    if (!found->script.isEmpty()) {
        review.findings = pkgscan::scanScript(found->script, u".INSTALL"_s);
        if (!found->installedVersion.isEmpty()) {
            pkgscan::markFresh(review.findings, pkgscan::scanScript(found->installedScript, u".INSTALL"_s));
            if (found->installedScript.isEmpty()) {
                review.warnings << GitClient::tr("The installed version has no install script. This one does, and it runs as administrator.");
            }
        }
        pkgscan::sort(review.findings);
    }
    if (!found->installedVersion.isEmpty() && found->script != found->installedScript) {
        auto changes      = git::textChanges({{u".INSTALL"_s, found->installedScript}}, {{u".INSTALL"_s, found->script}});
        review.changes    = changes.text;
        review.changeRuns = changes.runs;
    }
    return review;
}

}  // namespace

GitClient::GitClient(const PackageList* packages, QObject* parent)
  : QObject(parent), m_checker(u"projects"_s, u"git/lastUpdateCheck"_s), m_packages(packages) {
    connect(&m_download, &AssetDownload::progressChanged, this, &GitClient::progressChanged);
    connect(&m_download, &AssetDownload::finished, this, &GitClient::onDownloaded);
    connect(&m_reading, &QFutureWatcher<PackageReview>::finished, this, [this] {
        const auto review = m_reading.result();
        if (review.name.isEmpty()) {
            endReview();
            fail(review.problem);
            return;
        }
        setSubject({});
        m_pending.name    = review.name;
        m_pending.version = review.version;
        m_review          = review;
        if (!review.fromSource && !review.wrapped) {
            m_review.sha256 = QString::fromLatin1(m_sha256.toHex());
        }
        emit reviewChanged();
        emit reviewReady();
        m_scan.start(m_path);
    });
    connect(&m_checker, &ReleaseChecker::checkingChanged, this, &GitClient::checkingChanged);
    connect(&m_checker, &ReleaseChecker::finished, this, [this](bool now, const QString& error) {
        if (now) {
            setError(error);
        }
        refresh();
    });
}

GitClient::~GitClient() {
    m_reading.disconnect(this);
    m_reading.waitForFinished();
    if (!m_path.isEmpty()) {
        QFile::remove(m_path);
    }
}

int GitClient::newsCount() const {
    return static_cast<int>(std::ranges::count_if(m_projects, &GitProject::news)
        + std::ranges::count_if(m_installed, [](const GitPackage& package) { return !package.update.isEmpty(); }));
}

bool GitClient::isOwnPackage(const QString& name) const {
    return !m_own.version.isEmpty() && m_own.appImage.isEmpty() && name == OwnRelease::PACKAGE;
}

std::optional<Record> GitClient::withOwn() const {
    auto record = projectrecord::read();
    const auto* local = m_packages->find(OwnRelease::PACKAGE);
    if (!record || local == nullptr || !isOwnPackage(local->name) || !local->foreign()) {
        return record;
    }
    // the entry of the user says which releases they want, as long as it is of what is installed
    const bool listed = std::ranges::any_of(record->packages,
        [local](const Installed& package) { return package.name == local->name && package.version == local->installedVersion; });
    if (!listed) {
        const auto release = local->installedVersion.section(u'-', 0, 0);
        record->packages.removeIf([local](const Installed& package) { return package.name == local->name; });
        record->packages << Installed{
            .name    = local->name,
            .version = local->installedVersion,
            .source      = OwnRelease::SOURCE,
            .preReleases = false,
            .release     = release,
            .asset       = 0,
            .variant     = appimage::variant(u"%1-%2-x86_64.pkg.tar.zst"_s.arg(local->name, local->installedVersion)),
        };
    }
    return record;
}

void GitClient::setError(const QString& error) {
    if (error != m_error) {
        m_error = error;
        emit errorChanged();
    }
}

void GitClient::fail(const QString& error) {
    const auto run = HistoryRun::failure(tr("Install or update %1").arg(m_subject), error);
    setSubject({});
    setError(error);
    emit done(run);
}

void GitClient::clearError() {
    setError({});
}

bool GitClient::change(const std::function<void(Record&)>& change) {
    if (const auto saved = projectrecord::change(change); !saved) {
        setError(saved.error());
        return false;
    }
    clearError();
    refresh();
    return true;
}

void GitClient::follow(const QString& link, bool preReleases, const QString& release) {
    const auto source = appimage::parseSource(link);
    if (!source) {
        return;
    }
    const Project added{.source = appimage::sourceValue(*source), .preReleases = preReleases, .seen = release};
    change([&added](Record& record) {
        auto& projects   = record.projects;
        const auto known = std::ranges::find_if(projects, [&added](const Project& project) { return gitprojects::sameProject(project.source, added.source); });
        if (known != projects.end()) {
            *known = added;
        } else {
            projects << added;
        }
    });
}

void GitClient::unfollow(const QString& id) {
    change([&id](Record& record) { record.projects.removeIf([&id](const Project& project) { return project.source == id; }); });
}

void GitClient::markSeen(const QString& id, const QString& release) {
    change([&](Record& record) {
        for (auto& project : record.projects) {
            if (project.source == id) {
                project.seen = release;
            }
        }
    });
}

void GitClient::checkUpdates(bool now) {
    QList<ReleaseChecker::Question> questions;
    const auto ask    = [&questions](const auto& entry) {
        if (const auto source = appimage::sourceFromValue(entry.source)) {
            questions << ReleaseChecker::Question{.source = *source, .preReleases = entry.preReleases};
        }
    };
    const auto listed = withOwn().value_or(Record());
    if (!m_onlyOwn) {
        std::ranges::for_each(listed.projects, ask);
    }
    for (const auto& package : listed.packages) {
        if ((!m_onlyOwn || isOwnPackage(package.name)) && std::ranges::contains(m_installed, package.name, &GitPackage::name)) {
            ask(package);
        }
    }
    if (const auto source = appimage::sourceFromValue(OwnRelease::SOURCE); source && !m_own.appImage.isEmpty()) {
        questions << ReleaseChecker::Question{.source = *source, .preReleases = false};
    }
    m_checker.check(questions, now);
}

void GitClient::refresh() {
    const auto record = withOwn();
    if (!record) {
        setError(projectrecord::damaged());
        return;
    }
    QList<GitProject> projects;
    for (const auto& project : record->projects) {
        const auto source = appimage::sourceFromValue(project.source);
        if (!source) {
            continue;
        }
        // what is not known yet is at least what the user has seen
        const auto* newest = m_checker.release({.source = *source, .preReleases = project.preReleases});
        projects << GitProject{
            .id          = project.source,
            .name        = source->repo,
            .page        = source->page(),
            .releases    = appimage::releasesPage(*source).toString(),
            .release     = newest != nullptr ? newest->tag : project.seen,
            .seen        = project.seen,
            .news        = newest != nullptr && gitprojects::isNews(project.seen, newest->tag),
            .preReleases = project.preReleases,
        };
    }
    std::ranges::sort(projects, [](const GitProject& a, const GitProject& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    QList<GitPackage> installed;
    for (const auto& package : record->packages) {
        const auto source = appimage::sourceFromValue(package.source);
        const auto* local = m_packages->find(package.name);
        // removed, or replaced by one from elsewhere
        if (!source || local == nullptr || !local->foreign() || local->installedVersion != package.version) {
            continue;
        }
        const auto* newest = m_checker.release({.source = *source, .preReleases = package.preReleases});
        const bool newer   = newest != nullptr
            && (package.recipe.isEmpty() ? newerFile(*newest, package) != nullptr : gitprojects::isNews(package.release, newest->tag));
        installed << GitPackage{
            .name    = package.name,
            .version = package.version,
            .summary = local->summary,
            .page    = source->page(),
            .release = package.release,
            .update  = newer ? newest->tag : QString(),
            .fromSource = !package.recipe.isEmpty(),
        };
    }
    std::ranges::sort(installed, {}, &GitPackage::name);
    QString own;
    if (const auto source = appimage::sourceFromValue(OwnRelease::SOURCE); source && !m_own.appImage.isEmpty()) {
        const auto* newest = m_checker.release({.source = *source, .preReleases = false});
        if (newest != nullptr && gitprojects::isNews(m_own.version, newest->tag)) {
            own = newest->tag;
        }
    }
    if (projects != m_projects || installed != m_installed || own != m_ownUpdate) {
        m_ownUpdate = std::move(own);
        m_projects  = std::move(projects);
        m_installed = std::move(installed);
        emit projectsChanged();
    }
}

void GitClient::setSubject(const QString& subject) {
    m_subject = subject;
    emit fetchChanged();
}

void GitClient::fetch(const appimage::Source& source, const appimage::Asset& asset, const QString& tag, bool preReleases) {
    if (!m_subject.isEmpty()) {
        return;
    }
    if (m_held) {
        setError(tr("Another package is still being built or installed. Try again when that is done."));
        return;
    }
    endReview();
    clearError();
    // what a crash left behind; a file of another window is younger than that
    const QDir folder(downloadFolder());
    for (const auto& stale : folder.entryInfoList(QDir::Files)) {
        if (stale.lastModified().daysTo(QDateTime::currentDateTime()) >= 1) {
            QFile::remove(stale.filePath());
        }
    }
    // the name has to stay the one of a package, the helper takes no other files
    const auto path = folder.filePath(QString::number(QRandomGenerator::system()->generate64(), 36) + u'-' + asset.name);
    if (!folder.mkpath(u"."_s) || !m_download.start(asset, source.forge, path)) {
        setError(tr("Could not write to %1.").arg(folder.path()));
        return;
    }
    m_pending = {
        .name        = {},
        .version     = {},
        .source      = appimage::sourceValue(source),
        .preReleases = preReleases,
        .release     = tag,
        .asset       = asset.id,
        .variant     = appimage::variant(asset.name),
        .recipe      = {},
        .programs    = {},
    };
    m_verified = !asset.sha256.isEmpty();
    setSubject(asset.name);
}

void GitClient::onDownloaded(const QString& path, const QByteArray& sha256, const QString& error) {
    if (path.isEmpty()) {
        if (error.isEmpty()) {
            setSubject({});  // the user stopped it
            setError({});
        } else {
            fail(error);
        }
        return;
    }
    read(path, sha256);
}

void GitClient::reviewBuilt(const QString& path, const QByteArray& sha256, const Installed& package, bool verified) {
    if (!m_subject.isEmpty()) {
        QFile::remove(path);
        return;
    }
    if (m_held) {
        QFile::remove(path);
        setError(tr("Another package is still being built or installed. Try again when that is done."));
        return;
    }
    endReview();
    clearError();
    m_pending  = package;
    m_verified = verified;
    setSubject(QFileInfo(path).fileName());
    read(path, sha256);
}

void GitClient::read(const QString& path, const QByteArray& sha256) {
    m_path   = path;
    m_sha256 = sha256;
    emit fetchChanged();  // not downloading any more
    // the package this is an update of, as far as it is one of this project
    QString ours;
    const auto listed = withOwn().value_or(Record());
    for (const auto& package : listed.packages) {
        // several packages can be made from the programs of one file
        if (!m_pending.programs.isEmpty() && package.name != m_pending.name) {
            continue;
        }
        if (package.variant == m_pending.variant && package.recipe == m_pending.recipe && gitprojects::sameProject(package.source, m_pending.source)
            && std::ranges::contains(m_installed, package.name, &GitPackage::name)) {
            ours = package.name;
        }
    }
    m_reading.setFuture(QtConcurrent::run(readPackage, path, m_pending, m_subject, m_verified, ours));
}

void GitClient::fetchUpdate(const QString& name) {
    const auto listed = withOwn().value_or(Record());
    const auto found  = std::ranges::find(listed.packages, name, &Installed::name);
    const auto source = found != listed.packages.end() ? appimage::sourceFromValue(found->source) : std::nullopt;
    if (!source) {
        return;
    }
    const auto* release = m_checker.release({.source = *source, .preReleases = found->preReleases});
    if (release != nullptr && !found->recipe.isEmpty()) {
        emit updateFromSource(*found, *source, *release);
        return;
    }
    const auto* asset   = release != nullptr ? newerFile(*release, *found) : nullptr;
    if (asset == nullptr) {
        refresh();  // what the list showed is out of date
        return;
    }
    if (!found->programs.isEmpty()) {
        emit updateOfPrograms(*found, *source, *asset, release->tag);
        return;
    }
    fetch(*source, *asset, release->tag, found->preReleases);
}

void GitClient::cancelFetch() {
    m_download.cancel();
}

void GitClient::endReview() {
    m_scan.reset();
    if (!m_path.isEmpty()) {
        QFile::remove(m_path);
        m_path.clear();
    }
    m_sha256.clear();
    if (!m_review.name.isEmpty()) {
        m_review = {};
        emit reviewChanged();
    }
}

QString GitClient::installed() {
    if (m_review.name.isEmpty()) {
        return {};
    }
    const auto built = m_pending.recipe.isEmpty() ? QString() : m_pending.name;
    change([this](Record& record) {
        record.packages.removeIf([this](const Installed& package) { return package.name == m_pending.name; });
        record.packages << m_pending;
    });
    endReview();
    return built;
}
