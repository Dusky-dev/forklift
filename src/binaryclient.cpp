// SPDX-License-Identifier: GPL-3.0-or-later
#include "binaryclient.hpp"
#include "appimagedesktop.hpp"
#include "pi/alpm.hpp"
#include "projectrecord.hpp"
#include "pythonpackages.hpp"
#include "strays.hpp"
#include "wrapper.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QSet>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;
using gitprojects::Binary;
using gitprojects::Record;

namespace {

QString displayPath(const QString& path) {
    const auto home = QDir::homePath() + u'/';
    return path.startsWith(home) ? u"~/"_s + path.mid(home.size()) : path;
}

QString displaySize(qint64 size) {
    return QLocale().formattedDataSize(size, 1, QLocale::DataSizeIecFormat);
}

QString baseName(const QString& path) {
    return path.section(u'/', -1);
}

bool isSystem(const QString& path) {
    return binaries::systemFolders().contains(QFileInfo(path).path());
}

/// Which of `paths` installed packages own. All of them when the packages can't be read, as
/// everything would look like nobody's then. Reads the file list of every package.
QSet<QString> ownedOf(const QSet<QString>& paths) {
    const auto handle = pi::alpm::Handle::open();
    if (!handle) {
        return paths;
    }
    QSet<QString> names;
    for (const auto& path : paths) {
        names << baseName(path);
    }
    QHash<QString, QString> real;  // a package may name a folder through a link, like usr/sbin
    QSet<QString> owned;
    bool any = false;
    handle->for_each_installed_file([&](std::string_view file, std::string_view) {
        any              = true;
        const auto slash = file.rfind('/');
        if (slash == std::string_view::npos || slash + 1 == file.size()) {
            return;  // a folder
        }
        const auto name = QString::fromUtf8(file.data() + slash + 1, static_cast<qsizetype>(file.size() - slash - 1));
        if (!names.contains(name)) {
            return;
        }
        const auto parent = u'/' + QString::fromUtf8(file.data(), static_cast<qsizetype>(slash));
        auto found        = real.find(parent);
        if (found == real.end()) {
            found = real.insert(parent, QFileInfo(parent).canonicalFilePath());
        }
        owned << *found + u'/' + name;
    });
    return any ? owned : paths;
}

/// What newer releases are compared with. A file something else changed is of no known release.
appimage::Tracking tracking(const Binary& binary) {
    const bool known = !binary.release.isEmpty() && binary.stamp == binaries::stamp(binary.path);
    return {.source = binary.source, .asset = known ? binary.asset : 0, .variant = binary.variant, .release = known ? binary.release : QString(),
        .preReleases = binary.preReleases};
}

std::optional<ReleaseChecker::Question> question(const Binary& binary) {
    const auto source = appimage::sourceFromValue(binary.source);
    return source ? std::optional{ReleaseChecker::Question{.source = *source, .preReleases = binary.preReleases}} : std::nullopt;
}

/// The program of a download that is installed as `name` and was called `program` in the one
/// before, if that is known; null when it is not clear.
const binaries::Program* match(const QList<binaries::Program>& programs, const QString& name, const QString& program) {
    const auto wanted = program.isEmpty() ? name : program;
    const auto found  = std::ranges::find(programs, wanted, &binaries::Program::name);
    if (found != programs.end()) {
        return &*found;
    }
    // one the user linked may have been given a name of their own
    return program.isEmpty() && programs.size() == 1 ? &programs.first() : nullptr;
}

HistoryItem historyItem(const Binary& binary) {
    const auto source = appimage::sourceFromValue(binary.source);
    HistoryItem item;
    item.kind    = u"program"_s;
    item.name    = binary.path;
    item.title   = baseName(binary.path);
    item.summary = displayPath(binary.path);
    item.source  = item.kind;
    item.version = binary.release;
    item.page    = source ? source->page() : QString();
    return item;
}

}  // namespace

BinaryClient::BinaryClient(QObject* parent) : QObject(parent), m_checker(u"binaries"_s, u"binaries/lastUpdateCheck"_s) {
    connect(&m_checker, &ReleaseChecker::checkingChanged, this, &BinaryClient::checkingChanged);
    connect(&m_checker, &ReleaseChecker::finished, this, [this](bool now, const QString& error) {
        if (now) {
            setError(error);
        }
        list();
    });
    connect(&m_download, &AssetDownload::progressChanged, this, &BinaryClient::progressChanged);
    connect(&m_download, &AssetDownload::finished, this, [this](const QString& path, const QByteArray& sha256, const QString& error) {
        if (path.isEmpty()) {
            if (error.isEmpty()) {
                discard();  // the user stopped it
                setError({});
            } else {
                fail(error);
            }
            return;
        }
        m_sha256 = QString::fromLatin1(sha256.toHex());
        emit fetchChanged();  // not downloading any more
        m_reading.setFuture(QtConcurrent::run(binaries::unpack, path, m_subject, m_work));
    });
    connect(&m_reading, &QFutureWatcher<binaries::Contents>::finished, this, [this] { onUnpacked(m_reading.result()); });
    connect(&m_wrapping, &QFutureWatcher<std::expected<QByteArray, QString>>::finished, this, [this] {
        const auto made     = m_wrapping.result();
        const auto package  = m_package;
        const bool verified = m_verified;
        if (made) {
            discard();
            emit packaged(m_packagePath, *made, package, verified);
        } else {
            fail(made.error());
        }
    });
    connect(&m_scanning, &QFutureWatcher<System>::finished, this, [this] {
        auto found = m_scanning.result();
        m_system   = std::move(found.strays);
        m_python   = std::move(found.python);
        m_scanned  = true;
        list();
        if (std::exchange(m_scanAgain, false)) {
            scanSystem();
        }
    });
}

BinaryClient::~BinaryClient() {
    m_reading.disconnect(this);
    m_reading.waitForFinished();
    m_wrapping.disconnect(this);
    m_wrapping.waitForFinished();
    m_scanning.disconnect(this);
    m_scanning.waitForFinished();
}

bool BinaryClient::outsidePath() {
    const auto path = qEnvironmentVariable("PATH").split(u':');
    return std::ranges::none_of(path, [](const QString& entry) { return QDir::cleanPath(entry) == binaries::folders().constFirst(); });
}

QString BinaryClient::folder() {
    return displayPath(binaries::folders().constFirst());
}

int BinaryClient::updateCount() const {
    return static_cast<int>(std::ranges::count_if(m_tracked, [](const BinaryItem& item) { return !item.release.isEmpty() && !item.update.isEmpty(); }));
}

void BinaryClient::setError(const QString& error) {
    if (std::exchange(m_error, error) != error) {
        emit errorChanged();
    }
}

void BinaryClient::fail(const QString& error) {
    auto run = HistoryRun::failure(tr("Install or update %1").arg(m_subject), error);
    for (const auto& binary : std::as_const(m_updating)) {
        run.missed << historyItem(binary);
    }
    discard();
    setError(error);
    emit done(run);
}

void BinaryClient::clearError() {
    setError({});
}

void BinaryClient::setSubject(const QString& subject) {
    m_subject = subject;
    emit fetchChanged();
}

bool BinaryClient::change(const std::function<void(Record&)>& change) {
    const auto saved = projectrecord::change(change);
    setError(saved ? QString() : saved.error());
    list();
    return saved.has_value();
}

bool BinaryClient::changeEntry(const QString& path, const std::function<void(Binary&)>& change) {
    return this->change([&](Record& record) {
        for (auto& binary : record.binaries) {
            if (binary.path == path) {
                change(binary);
            }
        }
    });
}

const appimage::Release* BinaryClient::newest(const Binary& binary) const {
    const auto asked = question(binary);
    return asked ? m_checker.release(*asked) : nullptr;
}

void BinaryClient::scanSystem() {
    if (m_scanning.isRunning()) {
        m_scanAgain = true;
        return;
    }
    m_scanning.setFuture(QtConcurrent::run([] {
        const auto places = python::places();
        return System{.strays = binaries::scanStrays(binaries::systemFolders(), ownedOf),
            .python           = python::commandFiles({places.user, u"/usr/local"_s, places.system})};
    }));
}

void BinaryClient::refresh() {
    list();
    scanSystem();
}

void BinaryClient::list() {
    const auto record = projectrecord::read();
    if (!record) {
        setError(projectrecord::damaged());
        return;
    }
    // one that a package has taken over since is that package's
    const auto taken = [this](const QString& path) { return isSystem(path) && !std::ranges::contains(m_system, path, &binaries::Found::path); };
    QList<BinaryItem> tracked;
    QSet<QString> known;
    for (const auto& binary : record->binaries) {
        const QFileInfo file(binary.path);
        const auto asked = question(binary);
        if (!asked || !file.isFile() || taken(binary.path)) {
            continue;  // deleted by hand, or a package's now
        }
        known << binary.path;
        const auto compared = tracking(binary);
        const auto* release = m_checker.release(*asked);
        const bool newer    = release != nullptr && appimage::newerProgram(*release, compared) != nullptr;
        tracked << BinaryItem{
            .path     = binary.path,
            .name     = baseName(binary.path),
            .location = displayPath(binary.path),
            .size     = displaySize(file.size()),
            .target   = file.isSymLink() ? displayPath(file.symLinkTarget()) : QString(),
            .page     = asked->source.page(),
            .release  = compared.release,
            .update   = newer ? release->tag : QString(),
            .system   = isSystem(binary.path),
        };
    }
    std::ranges::sort(tracked, [](const BinaryItem& a, const BinaryItem& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    QList<BinaryItem> untracked;
    for (const auto& found : m_scanned ? binaries::scan(binaries::folders()) + m_system : QList<binaries::Found>{}) {
        // what a Python package installed is on the Python page, not a program on its own
        const bool python = found.target.isEmpty() && m_python.contains(QFileInfo(found.path).canonicalFilePath());
        if (!python && !known.contains(found.path)) {
            untracked << BinaryItem{
                .path     = found.path,
                .name     = baseName(found.path),
                .location = displayPath(found.path),
                .size     = found.target.isEmpty() ? displaySize(found.size) : QString(),
                .target   = found.target.isEmpty() ? QString() : displayPath(found.target),
                .page     = {},
                .release  = {},
                .update   = {},
                .system   = isSystem(found.path),
                .appImage = appimage::isAppImage(found.path),
            };
        }
    }
    if (tracked != m_tracked || untracked != m_untracked) {
        m_tracked   = std::move(tracked);
        m_untracked = std::move(untracked);
        emit changed();
    }
}

void BinaryClient::checkUpdates(bool now) {
    QList<ReleaseChecker::Question> questions;
    for (const auto& binary : projectrecord::read().value_or(Record()).binaries) {
        if (const auto asked = question(binary); asked && QFileInfo::exists(binary.path)) {
            questions << *asked;
        }
    }
    m_checker.check(questions, now);
}

void BinaryClient::discard() {
    m_scan.reset();
    if (!m_work.isEmpty()) {
        CacheFolder::remove(std::exchange(m_work, {}));
    }
    m_updating.clear();
    m_package = {};
    m_contents = {};
    if (!m_subject.isEmpty()) {
        setSubject({});
    }
    if (!m_review.file.isEmpty()) {
        m_review = {};
        emit reviewChanged();
    }
}

void BinaryClient::fetch(const appimage::Source& source, const appimage::Asset& asset, const QString& tag, bool preReleases) {
    if (!m_subject.isEmpty()) {
        return;
    }
    discard();
    clearError();
    m_work = u"%1/%2"_s.arg(m_cache.path()).arg(++m_count);
    if (!QDir().mkpath(m_work) || !m_download.start(asset, source.forge, m_work + u"/download"_s)) {
        discard();
        setError(tr("Could not write to %1.").arg(m_cache.path()));
        return;
    }
    m_repo    = source.repo;
    m_pending = {
        .path        = {},
        .program     = {},
        .source      = appimage::sourceValue(source),
        .preReleases = preReleases,
        .release     = tag,
        .asset       = asset.id,
        .variant     = appimage::variant(asset.name),
        .stamp       = {},
    };
    m_verified = !asset.sha256.isEmpty();
    setSubject(asset.name);
}

void BinaryClient::cancelFetch() {
    m_download.cancel();
}

void BinaryClient::onUnpacked(const binaries::Contents& contents) {
    const auto file = m_subject;
    if (contents.programs.isEmpty()) {
        fail(contents.foreign ? tr("%1 has no program for this kind of computer (x86_64).").arg(file)
                                  : tr("%1 has no program in it, or cannot be read.").arg(file));
        return;
    }
    const auto missing = [this, &file](const QString& name) {
        fail(tr("%1 has no program called %2, so nothing was updated.").arg(file, name));
    };
    if (!m_package.name.isEmpty()) {
        QList<std::pair<QString, gitprojects::Package::Program>> files;
        for (const auto& [name, called] : std::as_const(m_package.programs)) {
            const auto* program = match(contents.programs, name, called);
            if (program == nullptr) {
                missing(QString(called.isEmpty() ? name : called));
                return;
            }
            files.emplace_back(program->path, gitprojects::Package::Program{.name = name, .program = program->name});
        }
        wrap(files);
        return;
    }
    if (!m_updating.isEmpty()) {
        QList<std::pair<QString, Binary>> files;
        for (const auto& old : std::as_const(m_updating)) {
            const auto* program = match(contents.programs, baseName(old.path), old.program);
            if (program == nullptr) {
                missing(old.program.isEmpty() ? baseName(old.path) : QString(old.program));
                return;
            }
            auto entry    = m_pending;
            entry.path    = old.path;
            entry.program = program->name;
            files.emplace_back(program->path, entry);
        }
        // there is no review to show what it finds, so it comes first
        m_scan.start(m_work, [this, files, file] {
            if (const auto hits = m_scan.hits(); !hits.isEmpty()) {
                fail(tr("The malware scan recognised %1 in %2, so nothing was updated. If you are sure that it is a false alarm, install it again from the link of the project.")
                             .arg(hits.join(u", "_s), file));
                return;
            }
            put(files);
        });
        return;
    }
    m_contents = contents;
    m_review   = {.file = file, .page = {}, .release = m_pending.release, .sha256 = m_sha256, .programs = {}, .warnings = {}};
    if (const auto source = appimage::sourceFromValue(m_pending.source)) {
        m_review.page = source->page();
    }
    const auto isMain  = [this](const binaries::Program& program) { return program.name.compare(m_repo, Qt::CaseInsensitive) == 0; };
    const bool onlyOne = contents.programs.size() > 4 && std::ranges::any_of(contents.programs, isMain);
    const auto folder  = binaries::folders().constFirst();
    for (const auto& program : contents.programs) {
        QString warning;
        if (const QFileInfo there(folder + u'/' + program.name); there.exists() || there.isSymLink()) {
            warning = tr("Replaces the %1 that is there already.").arg(displayPath(there.filePath()));
        } else if (QFileInfo::exists(u"/usr/bin/"_s + program.name)) {
            warning = tr("The system has a program of this name, and this one may be started in its place.");
        }
        m_review.programs << BinaryChoice{.name = program.name, .size = displaySize(program.size), .warning = warning, .preferred = !onlyOne || isMain(program)};
    }
    if (!m_verified) {
        m_review.warnings << tr("No checksum is listed for this file, so a damaged or exchanged download would not be noticed.");
    }
    if (contents.extras) {
        m_review.warnings << tr("There are libraries or data files next to the programs. Only the programs are installed, so they may not work.");
    }
    setSubject({});
    emit reviewChanged();
    emit reviewReady();
    m_scan.start(m_work);
}

void BinaryClient::install(const QStringList& names, bool everyone) {
    if (everyone) {
        QList<std::pair<QString, gitprojects::Package::Program>> chosen;
        for (const auto& program : std::as_const(m_contents.programs)) {
            if (names.contains(program.name)) {
                chosen.emplace_back(program.path, gitprojects::Package::Program{.name = program.name, .program = program.name});
            }
        }
        if (chosen.isEmpty()) {
            return;
        }
        // named after the project if one of them is, else after the first
        const auto main = std::ranges::find_if(chosen, [this](const auto& file) { return file.second.name.compare(m_repo, Qt::CaseInsensitive) == 0; });
        m_package.name  = wrapper::packageName((main != chosen.end() ? *main : chosen.first()).second.name);
        setSubject(m_review.file);  // the review can end, the files are still needed
        wrap(chosen);
        return;
    }
    QList<std::pair<QString, Binary>> files;
    for (const auto& program : std::as_const(m_contents.programs)) {
        if (names.contains(program.name)) {
            auto entry    = m_pending;
            entry.path    = binaries::folders().constFirst() + u'/' + program.name;
            entry.program = program.name;
            files.emplace_back(program.path, entry);
        }
    }
    put(files);
}

void BinaryClient::wrap(const QList<std::pair<QString, gitprojects::Package::Program>>& files) {
    m_package = {
        .name        = m_package.name,
        .version     = {},
        .source      = m_pending.source,
        .preReleases = m_pending.preReleases,
        .release     = m_pending.release,
        .asset       = m_pending.asset,
        .variant     = m_pending.variant,
        .recipe      = {},
        .programs    = {},
    };
    const auto source = appimage::sourceFromValue(m_pending.source);
    const auto page   = source ? source->page() : QString();
    wrapper::Package made{
        .name        = m_package.name,
        .version     = wrapper::packageVersion(m_repo, m_pending.release),
        .description = u"%1 from %2, packaged by Forklift"_s.arg(m_pending.release, page),
        .url         = u"https://"_s + page,
        .programs    = {},
    };
    for (const auto& [file, program] : files) {
        m_package.programs << program;
        made.programs << wrapper::Program{.name = program.name, .file = file};
    }
    // the helper takes no file with another ending
    m_packagePath = u"%1/%2-%3-x86_64.pkg.tar.zst"_s.arg(m_cache.path()).arg(++m_count).arg(made.name);
    m_wrapping.setFuture(QtConcurrent::run(wrapper::write, made, m_packagePath));
}

void BinaryClient::put(const QList<std::pair<QString, Binary>>& files) {
    QList<Binary> done;
    QString failed;
    auto run          = HistoryRun::now();
    const auto before = projectrecord::read().value_or(Record()).binaries;
    for (auto [from, entry] : files) {
        auto item = historyItem(entry);
        if (!binaries::place(from, entry.path)) {
            failed = tr("%1 could not be written.").arg(displayPath(entry.path));
            run.missed << item;
            run.failures << HistoryFailure{.title = tr("Install or update %1").arg(item.title), .reason = failed, .output = {}};
            break;
        }
        if (const auto old = std::ranges::find(before, entry.path, &Binary::path); old != before.end()) {
            item.previous = old->release;
            run.updated << item;
        } else {
            run.added << item;
        }
        entry.stamp = binaries::stamp(entry.path);
        done << entry;
    }
    discard();
    // also what was put in place before a failure
    const bool saved = done.isEmpty() || change([&done](Record& record) {
        for (const auto& entry : done) {
            record.binaries.removeIf([&entry](const Binary& other) { return other.path == entry.path; });
            record.binaries << entry;
        }
    });
    if (saved && !failed.isEmpty()) {
        setError(failed);
    }
    emit this->done(run);
}

void BinaryClient::endReview() {
    if (m_subject.isEmpty()) {
        discard();
    }
}

void BinaryClient::update(const QString& path) {
    const auto record = projectrecord::read().value_or(Record());
    const auto found  = std::ranges::find(record.binaries, path, &Binary::path);
    if (found == record.binaries.end() || !m_subject.isEmpty()) {
        return;
    }
    const auto source   = appimage::sourceFromValue(found->source);
    const auto* release = newest(*found);
    const auto* asset   = release != nullptr ? appimage::newerProgram(*release, tracking(*found)) : nullptr;
    if (!source || asset == nullptr) {
        refresh();  // what the list showed is out of date
        return;
    }
    const bool system = isSystem(path);
    QList<Binary> together{*found};
    for (const auto& other : record.binaries) {
        // they were in one file, and may only work with each other
        if (other.path != path && found->asset != 0 && other.asset == found->asset && other.source == found->source && other.preReleases == found->preReleases
            && isSystem(other.path) == system && QFileInfo::exists(other.path)) {
            together << other;
        }
    }
    if (system) {
        gitprojects::Package package;
        package.name        = wrapper::packageName(baseName(path));
        package.preReleases = found->preReleases;
        for (const auto& binary : std::as_const(together)) {
            // the same one can be in both folders
            if (const auto name = baseName(binary.path); !std::ranges::contains(package.programs, name, &gitprojects::Package::Program::name)) {
                package.programs << gitprojects::Package::Program{.name = name, .program = binary.program};
            }
        }
        fetchPackage(package, *source, *asset, release->tag);
        return;
    }
    fetch(*source, *asset, release->tag, found->preReleases);
    if (!m_subject.isEmpty()) {
        m_updating = together;
    }
}

void BinaryClient::fetchPackage(const gitprojects::Package& package, const appimage::Source& source, const appimage::Asset& asset, const QString& tag) {
    if (!m_subject.isEmpty()) {
        return;
    }
    fetch(source, asset, tag, package.preReleases);
    if (!m_subject.isEmpty()) {
        m_package = package;
    }
}

void BinaryClient::forget(const QStringList& paths) {
    if (const auto record = projectrecord::read(); record && std::ranges::any_of(record->binaries, [&](const Binary& binary) { return paths.contains(binary.path); })) {
        change([&paths](Record& kept) { kept.binaries.removeIf([&paths](const Binary& binary) { return paths.contains(binary.path); }); });
    } else {
        refresh();
    }
}

StrayFacts BinaryClient::strayFacts(const QString& path) {
    const auto facts = strays::inspect(path, strays::places(), binaries::systemFolders());
    return {.target = facts.target, .rootRights = facts.rootRights, .usedBy = facts.usedBy};
}

void BinaryClient::link(const QString& path, const appimage::Source& source, const appimage::Asset& asset, const QString& tag, bool preReleases) {
    if (!std::ranges::contains(m_untracked, path, &BinaryItem::path)) {
        return;
    }
    Binary entry{
        .path        = path,
        .program     = {},
        .source      = appimage::sourceValue(source),
        .preReleases = preReleases,
        .release     = {},
        .asset       = 0,
        .variant     = appimage::variant(asset.name),
        .stamp       = {},
    };
    // a plain file with a listed checksum tells whether this is the very same one
    QFile file(path);
    if (QCryptographicHash hash(QCryptographicHash::Sha256);
        !asset.sha256.isEmpty() && asset.size == file.size() && file.open(QIODevice::ReadOnly) && hash.addData(&file) && hash.result() == asset.sha256) {
        entry.release = tag;
        entry.asset   = asset.id;
        entry.stamp   = binaries::stamp(path);
    }
    if (change([&entry](Record& record) {
            record.binaries.removeIf([&entry](const Binary& other) { return other.path == entry.path; });
            record.binaries << entry;
        })) {
        checkUpdates();
    }
}

void BinaryClient::markCurrent(const QString& path) {
    changeEntry(path, [this](Binary& binary) {
        const auto* release = newest(binary);
        const auto* asset   = release != nullptr ? appimage::newerProgram(*release, tracking(binary)) : nullptr;
        if (asset != nullptr) {
            binary.release = release->tag;
            binary.asset   = asset->id;
            binary.stamp   = binaries::stamp(binary.path);
        }
    });
}

void BinaryClient::unlink(const QString& path) {
    change([&path](Record& record) { record.binaries.removeIf([&path](const Binary& binary) { return binary.path == path; }); });
}

void BinaryClient::remove(const QString& path) {
    if (!std::ranges::contains(m_tracked, path, &BinaryItem::path) || isSystem(path)) {
        return;
    }
    const auto binaries = projectrecord::read().value_or(Record()).binaries;
    const auto known    = std::ranges::find(binaries, path, &Binary::path);
    auto run            = HistoryRun::now();
    if (!QFile::remove(path)) {
        setError(tr("%1 could not be deleted.").arg(displayPath(path)));
        run = HistoryRun::failure(tr("Remove %1").arg(baseName(path)), m_error);
        refresh();
        emit done(run);
        return;
    }
    if (known != binaries.end()) {
        run.removed << historyItem(*known);
    }
    unlink(path);
    emit done(run);
}
