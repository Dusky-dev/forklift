// SPDX-License-Identifier: GPL-3.0-or-later
#include "sourceclient.hpp"
#include "alpmdb.hpp"
#include "aurclient.hpp"
#include "gitrun.hpp"
#include "recipe.hpp"
#include "sandbox.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype MAX_TREE_BYTES    = 32 * 1024 * 1024;
constexpr qsizetype MAX_OUTLINE_BYTES = 1024 * 1024;
/// How long a project may take to arrive, and a recipe to say what it makes. In milliseconds.
constexpr int CLONE_TIMEOUT   = 20 * 60 * 1000;
constexpr int OUTLINE_TIMEOUT = 60 * 1000;

const QString& outputFolder() {
    static const auto folder = u"/out"_s;
    return folder;
}

struct Built {
    QString path;
    QByteArray sha256;
    QStringList names;  ///< all that was built
};

/// The one package in the folder a build wrote to.
Built findBuilt(const QString& folder) {
    Built built;
    // a link could point at any file of the user
    for (const auto& file : QDir(folder).entryInfoList(QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDir::Name)) {
        if (file.fileName().contains(".pkg.tar"_L1) && !file.fileName().endsWith(".sig"_L1) && !file.fileName().contains("-debug-"_L1)) {
            built.names << file.fileName();
            built.path = file.filePath();
        }
    }
    if (built.names.size() != 1) {
        built.path.clear();
        return built;
    }
    QFile file(built.path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        built.path.clear();
    }
    built.sha256 = hash.result();
    return built;
}

/// The recipe of an installed package, as it was reviewed.
QList<pkgscan::ScriptFile> readKept(const QString& folder) {
    QList<pkgscan::ScriptFile> files;
    for (const auto& name : QDir(folder).entryList(QDir::Files | QDir::Hidden, QDir::Name)) {
        if (auto text = pkgscan::readText(folder + u'/' + name)) {
            files << pkgscan::ScriptFile{name, *std::move(text)};
        }
    }
    return files;
}

}  // namespace

SourceClient::SourceClient(const PackageList* packages, QObject* parent) : QObject(parent), m_packages(packages) {
    connect(&m_download, &AssetDownload::finished, this, [this](const QString& path, const QByteArray&, const QString& error) {
        if (m_subject.isEmpty()) {
            return;  // stopped
        }
        if (path.isEmpty()) {
            fail(error);
            return;
        }
        m_review.recipes.prepend(RELEASE_RECIPE);
        show();
    });
}

void SourceClient::endJob() {
    ++m_run;
    if (m_job != nullptr) {
        // it may be the one that is just answering
        m_job->deleteLater();
        m_job = nullptr;
    }
}

void SourceClient::newJob() {
    endJob();
    m_job = new QObject(this);
}

void SourceClient::setSubject(const QString& subject) {
    if (std::exchange(m_subject, subject) != subject) {
        emit subjectChanged();
    }
}

void SourceClient::setChecking(bool checking) {
    if (std::exchange(m_checking, checking) != checking) {
        emit checkingChanged();
    }
}

void SourceClient::setProblem(const QString& problem) {
    setChecking(false);
    if (std::exchange(m_problem, problem) != problem) {
        emit problemChanged();
    }
}

void SourceClient::clearError() {
    if (!std::exchange(m_error, {}).isEmpty()) {
        emit errorChanged();
    }
}

void SourceClient::fail(const QString& error) {
    const auto run = HistoryRun::failure(tr("Build %1").arg(m_request.package.isEmpty() ? m_request.source.repo : m_request.package), error);
    end();
    m_error = error;
    emit errorChanged();
    emit done(run);
}

void SourceClient::end() {
    endJob();
    setSubject({});
    m_download.cancel();
    setProblem({});
    m_asked.clear();
    if (!m_folder.isEmpty()) {
        // may be large
        QThreadPool::globalInstance()->start([folder = std::exchange(m_folder, {})] { CacheFolder::remove(folder); });
    }
    m_work.clear();
    m_request = {};
    if (!m_review.page.isEmpty()) {
        m_review = {};
        emit reviewChanged();
    }
}

void SourceClient::stop() {
    if (!m_subject.isEmpty()) {
        end();
    }
}

void SourceClient::fetch(const Request& request) {
    if (m_held) {
        m_error = tr("Another package is still being built or installed. Try again when that is done.");
        emit errorChanged();
        return;
    }
    end();
    clearError();
    m_request       = request;
    m_review.page   = request.source.page();
    m_review.release          = request.release;
    m_review.installedVersion = request.version;
    m_folder = u"%1/%2"_s.arg(m_cache.path()).arg(++m_count);
    newJob();
    setSubject(request.source.repo);
    // Nothing of the project runs while it is downloaded. Only the commit of the release is.
    git::read(m_job,
        {u"-c"_s, u"protocol.allow=never"_s, u"-c"_s, u"protocol.https.allow=always"_s, u"clone"_s, u"--quiet"_s, u"--no-tags"_s,
            u"--depth=1"_s, u"--branch="_s + request.release, u"--"_s, u"https://%1.git"_s.arg(request.source.page()), m_folder + u"/project"_s},
        MAX_OUTLINE_BYTES,
        answer<git::Output>([this](const git::Output& output) {
            if (output) {
                onCloned();
            } else {
                fail(tr("The source code of %1 could not be downloaded at release %2.").arg(m_request.source.page(), m_request.release));
            }
        }),
        CLONE_TIMEOUT);
}

void SourceClient::onCloned() {
    const auto project = m_folder + u"/project"_s;
    m_review.revision  = git::headCommit(project);
    git::read(m_job, {u"-C"_s, project, u"ls-tree"_s, u"-r"_s, u"-z"_s, u"--name-only"_s, u"HEAD"_s}, MAX_TREE_BYTES, answer<git::Output>([this](const git::Output& tree) {
        m_review.recipes = tree ? recipe::find(*tree) : QStringList();
        if (m_request.asset) {
            fetchAsset();
        } else if (m_review.recipes.isEmpty()) {
            fail(tr("%1 has no PKGBUILD in release %2, so there is no recipe to build it with.").arg(m_request.source.page(), m_request.release));
        } else {
            show();
        }
    }));
}

void SourceClient::fetchAsset() {
    const auto folder = m_folder + u"/release"_s;
    if (!QDir().mkpath(folder) || !m_download.start(*m_request.asset, m_request.source.forge, folder + u"/PKGBUILD"_s)) {
        fail(tr("Could not write to %1.").arg(folder));
    }
}

SourceClient::Place SourceClient::place(const QString& recipe) const {
    if (recipe == RELEASE_RECIPE) {
        return {.root = m_folder + u"/release"_s, .directory = {}};
    }
    const auto slash = recipe.lastIndexOf(u'/');
    return {.root = m_folder + u"/project"_s, .directory = slash < 0 ? QString() : recipe.first(slash)};
}

void SourceClient::show() {
    setSubject({});
    m_review.name = m_request.source.repo;
    auto first    = m_review.recipes.first();
    if (m_review.recipes.contains(m_request.recipe)) {
        first = m_request.recipe;
    } else {
        // one that builds the release is meant rather than one for the newest code
        for (const auto& recipe : std::as_const(m_review.recipes)) {
            const auto at = place(recipe);
            if (!recipe::buildsNewest(pkgscan::readText(at.root + u'/' + at.directory + u"/PKGBUILD"_s).value_or(QString()))) {
                first = recipe;
                break;
            }
        }
    }
    choose(first);
    emit reviewReady();
}

void SourceClient::choose(const QString& recipe) {
    if (m_held || m_checking || recipe == m_review.recipe || !m_review.recipes.contains(recipe)) {
        return;
    }
    setProblem({});
    m_asked.clear();
    newJob();
    m_review.recipe      = recipe;
    const auto at        = place(recipe);
    const QDir directory(at.root + u'/' + at.directory);
    const auto text   = pkgscan::readText(directory.filePath(u"PKGBUILD"_s));
    m_review.pkgbuild = text.value_or(QString());
    m_review.newest   = recipe::buildsNewest(m_review.pkgbuild);
    // The .SRCINFO, if there is one, is not looked at: makepkg does not either.
    const auto read   = pkgscan::readRecipe(directory, m_review.pkgbuild);
    m_review.files    = read.files;
    m_review.hosts    = read.analysis.hosts;
    m_review.findings = read.analysis.findings;
    m_review.changes.clear();
    m_review.changeRuns.clear();
    m_review.unchanged = false;
    if (m_review.pkgbuild.isEmpty()) {
        setProblem(tr("This PKGBUILD cannot be read."));
    }
    emit reviewChanged();

    if (const auto kept = keptRecipe(m_request.package); !m_request.package.isEmpty() && QFileInfo::exists(kept)) {
        const auto now = QList{pkgscan::ScriptFile{u"PKGBUILD"_s, m_review.pkgbuild}} + m_review.files;
        struct Compared {
            bool same = false;
            git::Diff diff;
            QList<pkgscan::Finding> findings;
        };
        QtConcurrent::run([kept, now, read] {
            const auto before = readKept(kept);
            const bool same   = before.size() == now.size() && std::ranges::all_of(before, [&now](const pkgscan::ScriptFile& file) {
                return now.contains(file);
            });
            auto compared       = read;
            const auto pkgbuild = std::ranges::find(before, u"PKGBUILD"_s, &pkgscan::ScriptFile::name);
            QList<pkgscan::Finding> changes;
            if (pkgbuild != before.end()) {
                changes = pkgscan::compareRecipes(pkgscan::readRecipe(QDir(kept), pkgbuild->text), compared);
                // only the texts of a recipe are kept, so nothing is known about its other files
                for (auto& finding : compared.analysis.findings) {
                    finding.fresh = finding.fresh && finding.id != "bundled-program"_L1 && finding.id != "unreadable-file"_L1;
                }
            }
            auto findings = compared.analysis.findings + changes;
            pkgscan::sort(findings);
            return Compared{.same = same, .diff = same ? git::Diff() : git::textChanges(before, now), .findings = findings};
        }).then(m_job, answer<Compared>([this](const Compared& result) {
            m_review.unchanged  = result.same;
            m_review.changes    = result.diff.text;
            m_review.changeRuns = result.diff.runs;
            m_review.findings   = result.findings;
            emit reviewChanged();
        }));
    }
}

void SourceClient::accept() {
    if (m_held || m_checking || m_review.pkgbuild.isEmpty()) {
        return;
    }
    m_asked.clear();
    resume();
}

void SourceClient::resume() {
    if (m_checking || m_review.pkgbuild.isEmpty()) {
        return;
    }
    setProblem({});
    if (!sandbox::supported()) {
        setProblem(tr("Building needs Linux 6.12 or newer with Landlock, which shuts the build off from your programs. This system does not have it."));
        return;
    }
    newJob();
    setChecking(true);
    require({u"bubblewrap"_s, u"base-devel"_s, u"git"_s}, [this] { askOutline(); });
}

void SourceClient::require(const QStringList& depends, const std::function<void()>& next) {
    QtConcurrent::run(alpmdb::needs, depends).then(m_job, answer<std::expected<alpmdb::Needs, QString>>([this, next](const std::expected<alpmdb::Needs, QString>& needs) {
        if (!needs) {
            setProblem(needs.error());
        } else if (!needs->missing.isEmpty()) {
            setProblem(tr("It needs %1, which is neither installed nor in the repositories. Packages from the AUR are not built along with it; install that first.")
                           .arg(needs->missing.join(u", "_s)));
        } else if (needs->install.isEmpty()) {
            next();
        } else if (needs->install == m_asked) {
            setProblem(tr("%1 could not be installed, which is needed to build this.").arg(m_asked.join(u", "_s)));
        } else {
            m_asked = needs->install;
            setChecking(false);
            emit needsPackages(m_asked);
        }
    }));
}

void SourceClient::askOutline() {
    const auto at = place(m_review.recipe);
    readOutput(m_job, u"/usr/bin/bwrap"_s, sandbox::outlineArguments({.recipe = at.root, .directory = at.directory, .work = {}}), sandbox::environment(),
        MAX_OUTLINE_BYTES,
        answer<git::Output>([this](const git::Output& output) {
            if (output) {
                readOutline(QString::fromUtf8(*output));
            } else {
                setProblem(tr("The PKGBUILD does not say what it makes, so it cannot be built."));
            }
        }),
        OUTLINE_TIMEOUT, [](QProcess& process) { sandbox::apply(process); });
}

void SourceClient::readOutline(const QString& srcinfo) {
    const auto outline = recipe::parse(srcinfo);
    if (outline.names.isEmpty() || outline.version.isEmpty()) {
        setProblem(tr("The PKGBUILD does not say what it makes, so it cannot be built."));
        return;
    }
    if (outline.names.size() > 1) {
        setProblem(tr("This recipe makes several packages at once (%1), which is not supported yet.").arg(outline.names.join(u", "_s)));
        return;
    }
    if (!outline.fits) {
        setProblem(tr("This recipe is not made for this kind of computer (x86_64)."));
        return;
    }
    // the finished package is checked again, this only saves the time of the build
    for (const auto& claim : outline.claims) {
        if (const auto* known = m_packages->find(claim); known != nullptr && !known->foreign()) {
            setProblem(tr("It makes a package that takes the place of %1 from the repositories, so it is not built.").arg(claim));
            return;
        }
    }
    require(outline.depends, [this, name = outline.names.first()] {
        setChecking(false);
        emit readyToBuild(name);
    });
}

QStringList SourceClient::startBuild() {
    m_work = u"%1/build%2"_s.arg(m_folder).arg(++m_count);
    QDir().mkpath(m_work);
    const auto at = place(m_review.recipe);
    return sandbox::buildArguments({.recipe = at.root, .directory = at.directory, .work = m_work});
}

void SourceClient::collect() {
    if (m_work.isEmpty() || m_review.recipe.isEmpty()) {
        return;
    }
    newJob();
    setChecking(true);
    QtConcurrent::run(findBuilt, m_work + outputFolder()).then(m_job, answer<Built>([this](const Built& built) {
        if (built.path.isEmpty()) {
            setProblem(built.names.size() > 1 ? tr("The build made several packages (%1), which is not supported yet.").arg(built.names.join(u", "_s))
                                              : tr("The build ended without a package."));
            return;
        }
        setChecking(false);
        emit packaged(built.path, built.sha256,
            {.name           = {},
                .version     = {},
                .source      = appimage::sourceValue(m_request.source),
                .preReleases = m_request.preReleases,
                .release     = m_request.release,
                .asset       = 0,
                .variant     = {},
                .recipe      = m_review.recipe});
    }));
}

QString SourceClient::keptRecipe(const QString& package) const {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/forklift/recipes/"_s + package;
}

void SourceClient::installed(const QString& name) {
    if (!name.isEmpty() && !name.contains(u'/') && !name.startsWith(u'.') && !m_review.pkgbuild.isEmpty()) {
        const auto folder = keptRecipe(name);
        QDir(folder).removeRecursively();
        QDir().mkpath(folder);
        for (const auto& [file, text] : QList{pkgscan::ScriptFile{u"PKGBUILD"_s, m_review.pkgbuild}} + m_review.files) {
            if (QSaveFile out(folder + u'/' + file); !file.contains(u'/') && out.open(QIODevice::WriteOnly)) {
                out.write(text.toUtf8());
                out.commit();
            }
        }
    }
    end();
}
