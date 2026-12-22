// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitclient.hpp"

#include "appimagedesktop.hpp"
#include "alpmdb.hpp"
#include "files.hpp"
#include "process.hpp"
#include "qt_utils.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QLockFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QSaveFile>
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

QString recordFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/cachyos-pi"_s;
}

QString recordPath() {
    return recordFolder() + u"/git-projects.json"_s;
}

/// Nothing when there is a record that cannot be read.
std::optional<Record> readRecord() {
    if (!QFileInfo::exists(recordPath())) {
        return Record();
    }
    const auto text = readCapped(recordPath(), gitprojects::MAX_RECORD_BYTES, pi::file_utils::Links::Follow);
    return text ? gitprojects::parse(*text) : std::nullopt;
}

/// Where package files wait for a decision.
QString downloadFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/packages"_s;
}

appimage::Tracking tracking(const Installed& package) {
    return {.source = package.source, .asset = package.asset, .variant = package.variant, .release = package.release, .preReleases = package.preReleases};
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

/// How the install script `now` differs from `before`. Empty as well when git is missing.
git::Diff scriptChanges(const QString& before, const QString& now) {
    const QTemporaryDir folder;
    const QDir root(folder.path());
    for (const auto& [side, text] : {std::pair{u"a"_s, before}, std::pair{u"b"_s, now}}) {
        QFile file(root.filePath(side + u"/.INSTALL"_s));
        if (!root.mkpath(side) || !file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0) {
            return {};
        }
    }
    QProcess process;
    process.setWorkingDirectory(root.path());
    process.setProcessEnvironment(plainEnvironment());
    process.start(u"git"_s, {u"-c"_s, u"core.attributesFile=/dev/null"_s, u"diff"_s, u"--no-index"_s, u"--no-color"_s, u"--no-ext-diff"_s,
                                u"--no-textconv"_s, u"--no-prefix"_s, u"--"_s, u"a/.INSTALL"_s, u"b/.INSTALL"_s});
    // 1: they differ
    if (!process.waitForFinished(10000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 1) {
        return {};
    }
    return git::readableDiff(QString::fromUtf8(process.readAllStandardOutput()));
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
    review.script  = found->script;
    if (!found->claims.isEmpty()) {
        review.problem = GitClient::tr("This package takes the place of %1 from the repositories, so it is not installed. Such a package could stand in for a part of the system without anyone noticing.")
                             .arg(QLocale().createSeparatedList(found->claims));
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
        pkgscan::sort(review.findings);
    }
    if (!found->installedVersion.isEmpty() && found->script != found->installedScript) {
        auto changes      = scriptChanges(found->installedScript, found->script);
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
        setSubject({});
        if (review.name.isEmpty()) {
            endReview();
            setError(review.problem);
            return;
        }
        m_pending.name    = review.name;
        m_pending.version = review.version;
        m_review          = review;
        emit reviewChanged();
        emit reviewReady();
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

void GitClient::setError(const QString& error) {
    if (error != m_error) {
        m_error = error;
        emit errorChanged();
    }
}

void GitClient::clearError() {
    setError({});
}

bool GitClient::change(const std::function<void(Record&)>& change) {
    QDir().mkpath(recordFolder());
    QLockFile lock(recordFolder() + u"/.git-projects.lock"_s);
    if (!lock.tryLock(2000)) {
        setError(tr("The list of projects could not be saved."));
        return false;
    }
    auto record = readRecord();
    if (!record) {
        setError(tr("The list of projects in %1 is damaged. Repair or delete the file to go on.").arg(recordPath()));
        return false;
    }
    change(*record);
    const auto text = gitprojects::serialize(*record);
    QSaveFile file(recordPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        setError(tr("The list of projects could not be saved."));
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
    const auto record = readRecord().value_or(Record());
    std::ranges::for_each(record.projects, ask);
    for (const auto& package : record.packages) {
        if (std::ranges::contains(m_installed, package.name, &GitPackage::name)) {
            ask(package);
        }
    }
    m_checker.check(questions, now);
}

void GitClient::refresh() {
    const auto record = readRecord();
    if (!record) {
        setError(tr("The list of projects in %1 is damaged. Repair or delete the file to go on.").arg(recordPath()));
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
        const bool newer   = newest != nullptr && appimage::newerPackage(*newest, tracking(package)) != nullptr;
        installed << GitPackage{
            .name    = package.name,
            .version = package.version,
            .summary = local->summary,
            .page    = source->page(),
            .update  = newer ? newest->tag : QString(),
        };
    }
    std::ranges::sort(installed, {}, &GitPackage::name);
    if (projects != m_projects || installed != m_installed) {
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
    };
    m_verified = !asset.sha256.isEmpty();
    setSubject(asset.name);
}

void GitClient::onDownloaded(const QString& path, const QByteArray& sha256, const QString& error) {
    if (path.isEmpty()) {
        setSubject({});
        setError(error);
        return;
    }
    m_path   = path;
    m_sha256 = sha256;
    emit fetchChanged();  // not downloading any more
    // the package this is an update of, as far as it is one of this project
    QString ours;
    const auto record = readRecord().value_or(Record());
    for (const auto& package : record.packages) {
        if (package.variant == m_pending.variant && gitprojects::sameProject(package.source, m_pending.source)
            && std::ranges::contains(m_installed, package.name, &GitPackage::name)) {
            ours = package.name;
        }
    }
    m_reading.setFuture(QtConcurrent::run(readPackage, path, m_pending, m_subject, m_verified, ours));
}

void GitClient::fetchUpdate(const QString& name) {
    const auto record = readRecord().value_or(Record());
    const auto found  = std::ranges::find(record.packages, name, &Installed::name);
    const auto source = found != record.packages.end() ? appimage::sourceFromValue(found->source) : std::nullopt;
    if (!source) {
        return;
    }
    const auto* release = m_checker.release({.source = *source, .preReleases = found->preReleases});
    const auto* asset   = release != nullptr ? appimage::newerPackage(*release, tracking(*found)) : nullptr;
    if (asset == nullptr) {
        refresh();  // what the list showed is out of date
        return;
    }
    fetch(*source, *asset, release->tag, found->preReleases);
}

void GitClient::cancelFetch() {
    m_download.cancel();
}

void GitClient::endReview() {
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

void GitClient::installed() {
    if (m_review.name.isEmpty()) {
        return;
    }
    change([this](Record& record) {
        record.packages.removeIf([this](const Installed& package) { return package.name == m_pending.name; });
        record.packages << m_pending;
    });
    endReview();
}
