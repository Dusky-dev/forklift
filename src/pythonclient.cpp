// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonclient.hpp"
#include "pi/alpm.hpp"
#include "pkgscan.hpp"
#include "pythonrules.hpp"
#include "qt_utils.hpp"
#include "textsearch.hpp"

#include <QDir>
#include <QFileInfo>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <chrono>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

/// Which of `files` packages own. All of them when the packages can't be read: pacman's would
/// look like the user's otherwise, and be offered as leftovers.
QSet<QString> ownedOf(const QSet<QString>& files) {
    const auto handle = pi::alpm::Handle::open();
    if (!handle) {
        return files;
    }
    QSet<QString> owned;
    bool any = false;
    handle->for_each_installed_file([&](std::string_view file, std::string_view) {
        any = true;
        // the other files need not be converted
        if (file.ends_with("/METADATA") || file.ends_with("/PKG-INFO") || file.ends_with(".egg-info")) {
            if (const auto path = u'/' + QString::fromUtf8(file.data(), static_cast<qsizetype>(file.size())); files.contains(path)) {
                owned << path;
            }
        }
    });
    return any ? owned : files;
}

bool isOfKind(const PythonPackage& package, const QString& kind) {
    if (kind.isEmpty()) {
        return true;
    }
    if (kind == "apps"_L1 || kind == "libraries"_L1) {
        return (package.commands.isEmpty() && package.lost.isEmpty()) == (kind == "libraries"_L1);
    }
    if (kind == "used"_L1) {
        return !package.usedBy.isEmpty();
    }
    return kind == "hiding"_L1 ? !package.hidden.isEmpty() : package.status == kind;
}

}  // namespace

PythonClient::PythonClient(QObject* parent) : QObject(parent) {
    connect(&m_scanning, &QFutureWatcher<Scanned>::finished, this, [this] {
        if (std::exchange(m_again, false)) {
            refresh();
            return;
        }
        if (!std::exchange(m_dropped, false)) {
            const auto [packages, code] = m_scanning.result();
            m_code      = code;
            m_codeCount = static_cast<int>(std::ranges::count_if(m_code.files, &python::CodeFile::python));
            emit codeChanged();
            setPackages(packages);
        }
        emit loadingChanged();
        if (std::exchange(m_checkAfter, false)) {
            startCheck();
        }
    });
    connect(&m_checker, &PythonUpdates::finished, this, [this] {
        collectUpdates();
        emit checkingUpdatesChanged();
    });
    connect(this, &PythonClient::changed, this, &PythonClient::collectUpdates);
    const auto look = [this] { m_checks.setInstalled(m_packages, m_environments.list()); };
    connect(this, &PythonClient::changed, this, look);
    connect(&m_environments, &PythonEnvironments::changed, this, look);
    connect(this, &PythonClient::updatesChanged, this, &PythonClient::collectOffered);
    connect(&m_environments, &PythonEnvironments::changed, this, &PythonClient::collectOffered);
    connect(&m_index, &PythonIndex::changed, this, &PythonClient::collectOffered);
}

PythonClient::~PythonClient() {
    m_scanning.disconnect(this);
    m_stopping = true;
    m_scanning.waitForFinished();
}

void PythonClient::setPackages(const QList<PythonPackage>& packages) {
    if (packages != m_packages) {
        m_packages = packages;
        ++m_revision;
        emit changed();
    }
}

void PythonClient::checkUpdates(bool again) {
    if (checkingUpdates() || (!again && m_sinceCheck.isValid() && m_sinceCheck.durationElapsed() < std::chrono::hours(1))) {
        return;
    }
    if (m_scanning.isRunning()) {
        m_checkAfter = true;
        emit checkingUpdatesChanged();
        return;
    }
    startCheck();
}

void PythonClient::startCheck() {
    m_sinceCheck.start();
    m_checker.check(m_packages);
    emit checkingUpdatesChanged();
}

void PythonClient::collectUpdates() {
    if (auto updates = python::updates(m_packages, m_checker.latest()); updates != m_updates) {
        m_updates = std::move(updates);
        emit updatesChanged();
    }
}

void PythonClient::collectOffered() {
    QSet<python::Release> offered;
    for (const auto& update : std::as_const(m_updates)) {
        if (!update.latest.isEmpty()) {
            offered << python::Release{.name = python::normalized(update.name), .version = update.latest};
        }
    }
    for (const auto& environment : m_environments.list()) {
        for (const auto& part : environment.inside) {
            if (const auto newest = part.indexed ? m_environments.latest(environment.key, part.id) : QString(); !newest.isEmpty()) {
                offered << python::Release{.name = part.id, .version = newest};
            }
        }
    }
    if (const auto project = m_index.project(); !project.name.isEmpty()) {
        const python::Release release{.name = python::normalized(project.name), .version = project.version};
        m_checks.setPublished(release, project.published);
        offered << release;
    }
    m_checks.setOffered(offered);
}

QStringList PythonClient::warnings(const QList<python::Release>& releases) const {
    const auto now = QDateTime::currentDateTimeUtc();
    QStringList reported;
    QStringList young;
    for (const auto& release : releases) {
        const auto shown = release.name + u' ' + release.version;
        if (const auto reports = m_checks.reports(release.name, release.version); !reports.isEmpty()) {
            reported << tr("%1 (%2)").arg(shown, reports.constFirst());
        } else if (const auto age = pkgscan::youngAge(m_checks.published(release.name, release.version), now); !age.isEmpty()) {
            young << tr("%1 (%2)").arg(shown, age);
        }
    }
    QStringList lines;
    if (!reported.isEmpty()) {
        lines << tr("⚠ These are in the public list of malicious packages: %1. Don't install them, unless you know that the report is wrong.").arg(reported.join(", "_L1));
    }
    if (!young.isEmpty()) {
        lines << tr("These came out only now: %1. Malicious versions are usually found and removed within days.").arg(young.join(", "_L1));
    }
    return lines;
}

void PythonClient::refresh() {
    m_dropped = false;
    m_environments.refresh(m_codeFolders);
    if (const bool uv = !python::programFor({u"uv"_s, {}, {}}).isEmpty(); uv != m_uvAvailable) {
        m_uvAvailable = uv;
        emit uvAvailableChanged();
    }
    if (m_scanning.isRunning()) {
        m_again = true;
        return;
    }
    m_scanning.setFuture(QtConcurrent::run([this, folders = m_codeFolders, before = m_code] {
        Scanned scanned;
        scanned.code     = python::readCode(folders, before, [this] { return m_stopping.load(); });
        scanned.packages = python::scan(python::places(), ownedOf, scanned.code);
        return scanned;
    }));
    emit loadingChanged();
}

void PythonClient::setCodeFolders(const QStringList& folders) {
    if (folders != m_codeFolders) {
        m_codeFolders = folders;
        emit codeFoldersChanged();
    }
}

void PythonClient::changeCodeFolders(const QStringList& folders) {
    if (folders != m_codeFolders) {
        setCodeFolders(folders);
        refresh();
    }
}

void PythonClient::addCodeFolder(const QUrl& folder) {
    const auto path = folder.toLocalFile();
    if (!path.isEmpty() && QFileInfo(path).isDir() && !m_codeFolders.contains(path)) {
        changeCodeFolders(m_codeFolders + QStringList{path});
    }
}

void PythonClient::removeCodeFolder(const QString& folder) {
    auto folders = m_codeFolders;
    folders.removeAll(folder);
    changeCodeFolders(folders);
}

QStringList PythonClient::shortPaths(const QStringList& paths) const {
    const auto home = QDir::homePath() + u'/';
    auto shown      = paths;
    for (auto& path : shown) {
        path = path.startsWith(home) ? "~/"_L1 + path.sliced(home.size()) : path;
    }
    return shown;
}

void PythonClient::clear() {
    m_environments.clear();
    m_again   = false;
    m_dropped = m_scanning.isRunning();
    m_checkAfter = false;
    m_sinceCheck.invalidate();
    m_checker.clear();
    emit checkingUpdatesChanged();
    m_code      = {};
    m_codeCount = 0;
    emit codeChanged();
    setPackages({});
}

QList<PythonPackage> PythonClient::list(const QString& kind, const QString& query) const {
    QList<PythonPackage> packages;
    std::ranges::copy_if(m_packages, std::back_inserter(packages), [&kind](const PythonPackage& package) { return isOfKind(package, kind); });
    const TextSearch search(query);
    if (search.isEmpty()) {
        return packages;
    }
    const auto found = search.find(packages, [](const PythonPackage& package) {
        return TextSearch::Key{
            .name        = TextSearch::fold(package.name),
            .title       = {},
            .summary     = TextSearch::fold(package.summary),
            .description = TextSearch::fold(package.commands.join(u' ')),
        };
    });
    QList<PythonPackage> result;
    std::ranges::transform(found, std::back_inserter(result), [](const PythonPackage* package) { return *package; });
    return result;
}

int PythonClient::countOf(const QString& kind) const {
    return static_cast<int>(std::ranges::count_if(m_packages, [&kind](const PythonPackage& package) { return isOfKind(package, kind); }));
}

qint64 PythonClient::sizeOf(const QString& kind) const {
    qint64 size = 0;
    for (const auto& package : m_packages) {
        size += isOfKind(package, kind) ? package.size : 0;
    }
    return size;
}

PythonPackage PythonClient::package(const QString& key) const {
    const auto found = std::ranges::find(m_packages, key, &PythonPackage::key);
    return found != m_packages.end() ? *found : PythonPackage();
}

bool PythonClient::canRemove(const QString& key) const {
    const auto found = package(key);
    return !found.name.isEmpty() && python::obstacle(found, m_packages) == python::Obstacle::None;
}

QString PythonClient::obstacle(const QString& key) const {
    const auto found = package(key);
    if (found.name.isEmpty()) {
        return {};
    }
    PythonPackage other;
    switch (python::obstacle(found, m_packages, &other)) {
    case python::Obstacle::Command:
        if (other.name.isEmpty()) {
            return tr("It can't be removed now, because another program has put its own command in place of one of its commands (%1), and that would be deleted as well.").arg(found.lost.join(", "_L1));
        }
        return tr("It can't be removed yet: %1 %2 from %3 has a command of the same name, which would be deleted as well. Remove that one first. If you want to keep it, install it again afterwards.")
            .arg(other.name, other.version, other.origin == "pipx"_L1 || other.origin == "uv"_L1 ? other.origin : tr("pip for Python %1").arg(other.python));
    case python::Obstacle::Name: return tr("It can't be removed from here, because its record is damaged.");
    case python::Obstacle::Root:
    case python::Obstacle::None: break;
    }
    return {};
}

QString PythonClient::fixedReason(const QString& key) const {
    const auto app = package(key);
    switch (python::fixedReason(app)) {
    case python::Fixed::Command:
        return tr("Nothing can be added now, because another program has put its own command in place of one of its commands (%1), and uv would write over that.").arg(app.lost.join(", "_L1));
    case python::Fixed::Request:
        return tr("Nothing can be added from here, because it was installed with options that would get lost. Use uv in a terminal for that.");
    case python::Fixed::Root:
    case python::Fixed::Broken:
    case python::Fixed::No: break;
    }
    return {};
}

bool PythonClient::canAdd(const QString& key, const QString& name) const {
    const auto role = part(key, name).role;
    return canExtend(key) && (role.isEmpty() || (host(key).origin != "pipx"_L1 && role != "app"_L1 && role != "added"_L1));
}

bool PythonClient::canTake(const QString& key, const QString& name) const {
    return host(key).origin == "project"_L1 ? m_environments.canTake(key, name) : canExtend(key) && part(key, name).role == "added"_L1;
}

PythonPackage PythonClient::host(const QString& key) const {
    auto app = package(key);
    if (const auto environment = app.name.isEmpty() ? m_environments.environment(key) : PythonEnvironment(); !environment.key.isEmpty()) {
        app.key    = key;
        app.name   = environment.name;
        app.origin = u"project"_s;
    }
    return app;
}

QList<PythonPart> PythonClient::parts(const QString& key) const {
    const auto app = package(key);
    return app.name.isEmpty() ? m_environments.environment(key).inside : app.inside;
}

PythonPart PythonClient::part(const QString& key, const QString& name) const {
    const auto parts = package(key).inside;
    const auto found = std::ranges::find(parts, python::normalized(name), &PythonPart::id);
    return found != parts.end() ? *found : m_environments.part(key, name);
}

QString PythonClient::consequences(const QStringList& keys, bool replaced) const {
    constexpr qsizetype SHOWN = 12;
    const auto listed = [](const QStringList& names) {
        return names.size() > SHOWN ? tr("%1 and %2 more").arg(names.first(SHOWN).join(", "_L1)).arg(names.size() - SHOWN) : names.join(", "_L1);
    };
    const auto result = removal(keys);
    QStringList broken;
    for (const auto& link : result.breaks) {
        broken << (link.packaged ? tr("%1 (from pacman)").arg(link.name) : link.name);
    }
    broken << result.alsoBreaks;

    QStringList lines;
    if (!result.usedBy.isEmpty()) {
        lines << tr("These files of your own import what is removed, and can't do that afterwards: %1.").arg(listed(shortPaths(result.usedBy)));
    }
    lines << (broken.isEmpty() ? (result.usedBy.isEmpty() ? tr("No other installed package needs what is removed. Scripts of your own still might.") : tr("No other installed package needs what is removed."))
                               : tr("These stay installed but stop working, or lose a part: %1.").arg(listed(broken)));
    if (!result.commands.isEmpty()) {
        lines << (replaced ? tr("These commands disappear, or come back from another place: %1.") : tr("These commands disappear: %1.")).arg(listed(result.commands));
    }
    if (!result.leftovers.isEmpty()) {
        lines << tr("Nothing needs these afterwards, and they are kept as leftovers: %1.").arg(listed(result.leftoverNames));
    }
    QStringList folders;
    QStringList fallbacks;
    for (const auto& package : m_packages) {
        if (keys.contains(package.key)) {
            if (package.origin == "folder"_L1) {
                folders << package.address;
            }
            if (!package.fallback.isEmpty()) {
                fallbacks << tr("%1 %2").arg(package.name, package.fallback);
            }
        }
    }
    if (!fallbacks.isEmpty()) {
        lines << tr("The copies in the system's folder are used from then on: %1.").arg(listed(fallbacks));
    }
    if (!folders.isEmpty()) {
        lines << tr("The folders they were installed from are kept: %1.").arg(listed(folders));
    }
    lines << (replaced ? tr("Settings and data of the packages are kept.")
                       : tr("This frees up %1. Settings and data of the packages are kept.").arg(qt_utils::format_size(result.size)));
    return lines.join("\n\n"_L1);
}

QString PythonClient::updateConsequences(const QStringList& keys) const {
    QStringList refused;
    QStringList pinned;
    QList<python::Release> releases;
    bool pip = false;
    for (const auto& update : m_updates) {
        if (!keys.contains(update.key)) {
            continue;
        }
        releases.append({.name = update.name, .version = update.latest});
        pip = pip || (update.origin != "pipx"_L1 && update.origin != "uv"_L1);
        if (!update.refusedBy.name.isEmpty() && !keys.contains(update.refusedBy.key)) {
            refused << tr("%1 %2 is not accepted by %3, which asks for %4").arg(update.name, update.latest, update.refusedBy.name, update.refusedBy.wanted);
        }
        if (!update.pin.isEmpty()) {
            pinned << update.name;
        }
    }
    auto lines = warnings(releases);
    if (!refused.isEmpty()) {
        lines << tr("pip will probably refuse this: %1.").arg(refused.join("; "_L1));
    }
    if (pip) {
        lines << tr("Packages of pip share what they need. pip is told which versions the others accept, and changes nothing if the new ones don't fit.");
    }
    if (!pinned.isEmpty()) {
        lines << tr("You asked for a certain version of these before. They get the newest one, and are updated with the others from then on: %1.").arg(pinned.join(", "_L1));
    }
    lines << tr("The new versions are downloaded and installed for your user. Nobody has checked them, and installing a package can run its code.");
    return lines.join("\n\n"_L1);
}

PythonPackage PythonClient::installed(const QString& name) const {
    const auto wanted = python::normalized(name);
    const auto found  = std::ranges::find_if(m_packages, [&wanted](const PythonPackage& package) {
        return !package.system && package.status != "stranded"_L1 && python::normalized(package.name) == wanted;
    });
    return found != m_packages.end() ? *found : PythonPackage();
}
