// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonenvironments.hpp"
#include "process.hpp"
#include "pythonchanges.hpp"
#include "pythoninstall.hpp"
#include "pythonrules.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype MAX_OUTPUT = 8 * 1024 * 1024;
constexpr int TIMEOUT          = 120'000;
constexpr qint64 MAX_PROJECT   = 4 * 1024 * 1024;

namespace fs = std::filesystem;

fs::path pathOf(const QString& path) {
    return fs::path(QFile::encodeName(path).toStdString());
}
QString textOf(const fs::path& path) {
    return QFile::decodeName(QByteArray::fromStdString(path.string()));
}

bool isEnvironment(const QString& folder) {
    return QFileInfo(folder + "/pyvenv.cfg"_L1).isFile();
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(MAX_PROJECT) : QByteArray();
}

/// Every start of a Python in there reads this file, so the time of that is the best sign of
/// use, where the file system keeps it. It is not read here: that would leave the same sign.
qint64 lastSign(const QString& path) {
    struct stat info {};
    return stat(QFile::encodeName(path).constData(), &info) == 0 ? std::max<qint64>(info.st_atim.tv_sec, info.st_mtim.tv_sec) : 0;
}

qint64 lastChange(const QString& path) {
    struct stat info {};
    return stat(QFile::encodeName(path).constData(), &info) == 0 ? info.st_mtim.tv_sec : 0;
}

bool isOnNetwork(const QString& path) {
    const auto type = QStorageInfo(path).fileSystemType();
    return type.startsWith("nfs") || type.startsWith("fuse") || type.startsWith("smb") || type == "cifs" || type == "9p" || type == "autofs";
}

/// What Python, uv and virtualenv put into the folder of an environment.
bool isPartOfEnvironment(const QString& name) {
    static const QSet<QString> PARTS{u"bin"_s, u"include"_s, u"lib"_s, u"lib64"_s, u"share"_s, u"etc"_s, u"man"_s, u"src"_s, u"pyvenv.cfg"_s, u"CACHEDIR.TAG"_s, u"pip-selfcheck.json"_s};
    // the hidden ones are notes of the tools, such as .gitignore, .lock and .project
    return PARTS.contains(name) || name == ".gitignore"_L1 || name == ".lock"_L1 || name == ".project"_L1 || name == ".python-version"_L1 || name == ".hash"_L1;
}

void measure(PythonEnvironment& environment) {
    std::error_code error;
    for (fs::recursive_directory_iterator at(pathOf(environment.key), fs::directory_options::skip_permission_denied, error), end; !error && at != end; at.increment(error)) {
        struct stat info {};
        if (lstat(at->path().c_str(), &info) == 0 && S_ISREG(info.st_mode)) {
            environment.size += info.st_size;
            environment.shared += info.st_nlink > 1 ? info.st_size : 0;
        }
    }
}

QString managerOf(const PythonEnvironment& environment) {
    if (environment.key.contains("/pypoetry/"_L1)) {
        return u"poetry"_s;
    }
    if (environment.key.contains("/hatch/env/"_L1)) {
        return u"hatch"_s;
    }
    const auto has = [&environment](const char* name) { return !environment.project.isEmpty() && QFileInfo::exists(environment.project + u'/' + QLatin1StringView(name)); };
    // uv only takes this one for its projects
    if (has("uv.lock") && environment.key == environment.project + "/.venv"_L1) {
        return u"uv"_s;
    }
    return has("poetry.lock") ? u"poetry"_s : has("pdm.lock") ? u"pdm"_s : has("Pipfile") ? u"pipenv"_s : u"pip"_s;
}

}  // namespace

namespace python {

QList<Declared> declaredIn(const QByteArray& pyproject) {
    static const QRegularExpression header(uR"re(^\s*\[\s*([^\[\]]+?)\s*\]\s*(?:#.*)?$)re"_s);
    static const QRegularExpression start(uR"re(^\s*(?:"([^"]+)"|'([^']+)'|([\w-]+))\s*=\s*\[)re"_s);
    QList<Declared> found;
    QString section;
    QStringList where;
    bool wanted   = false;  // the list that is open is one of those looked for
    qsizetype depth = 0;    // of the brackets of a list
    for (const auto& raw : pyproject.split('\n')) {
        const auto line = QString::fromUtf8(raw);
        qsizetype at    = 0;
        if (depth == 0) {
            if (const auto match = header.match(line); match.hasMatch()) {
                section = match.captured(1).remove(u'"').remove(u' ');
                continue;
            }
            const auto match = start.match(line);
            if (!match.hasMatch()) {
                continue;
            }
            const auto key = match.captured(1) + match.captured(2) + match.captured(3);
            wanted = true;
            where.clear();
            if (section == "project.optional-dependencies"_L1) {
                where = {u"--optional"_s, key};
            } else if (section == "dependency-groups"_L1) {
                where = {u"--group"_s, key};
            } else if (section == "tool.uv"_L1 && key == "dev-dependencies"_L1) {
                where = {u"--dev"_s};
            } else {
                wanted = section == "project"_L1 && key == "dependencies"_L1;
            }
            at    = match.capturedEnd();
            depth = 1;
        }
        for (; at < line.size() && depth > 0; ++at) {
            const auto c = line.at(at);
            if (c == u'#') {
                break;
            }
            if (c == u'"' || c == u'\'') {
                const auto end = line.indexOf(c, at + 1);
                if (end < 0) {
                    break;
                }
                // what is in braces inside is the name of another group
                if (const auto known = depth == 1 && wanted ? parseRequirement(line.sliced(at + 1, end - at - 1)) : std::nullopt) {
                    found << Declared{.id = known->key, .specifier = known->specifier, .where = where};
                }
                at = end;
            } else {
                depth += c == u'[' || c == u'{' ? 1 : c == u']' || c == u'}' ? -1 : 0;
            }
        }
    }
    return found;
}

QStringList findEnvironments(const QStringList& folders, bool everywhere, const QSet<QString>& skipped, const std::function<bool()>& stopped, std::atomic<int>* looked) {
    static const QSet<QString> SKIPPED{u"node_modules"_s, u"__pycache__"_s, u"site-packages"_s, u"dist-packages"_s, u".git"_s, u".snapshots"_s, u"Trash"_s};
    QStringList found;
    QStringList open;
    for (const auto& folder : folders) {
        if (const auto real = QFileInfo(folder).canonicalFilePath(); !real.isEmpty()) {
            open << real;
        }
    }
    QSet<QString> seen;
    while (!open.isEmpty() && !stopped()) {
        const auto folder = open.takeLast();
        if (seen.contains(folder)) {
            continue;
        }
        seen.insert(folder);
        if (looked != nullptr) {
            ++*looked;
        }
        struct stat here {};
        stat(QFile::encodeName(folder).constData(), &here);
        const bool environment = isEnvironment(folder);
        if (environment) {
            found << folder;
        }
        std::error_code error;
        for (fs::directory_iterator at(pathOf(folder), fs::directory_options::skip_permission_denied, error), end; !error && at != end; at.increment(error)) {
            std::error_code failed;
            if (at->is_symlink(failed) || !at->is_directory(failed)) {
                continue;
            }
            const auto path = textOf(at->path());
            const auto name = path.section(u'/', -1);
            if (SKIPPED.contains(name) || skipped.contains(path) || (environment && isPartOfEnvironment(name)) || (!everywhere && name.startsWith(u'.') && !isEnvironment(path))) {
                continue;
            }
            if (everywhere) {
                struct stat info {};
                if (stat(at->path().c_str(), &info) == 0 && info.st_dev != here.st_dev && isOnNetwork(path)) {
                    continue;
                }
            }
            open << path;
        }
    }
    found.sort();
    return found;
}

PythonEnvironment readEnvironment(const QString& path, bool full) {
    static const QSet<QString> PLAIN{u".venv"_s, u"venv"_s, u".env"_s, u"env"_s, u".virtualenv"_s, u"virtualenv"_s};
    PythonEnvironment environment;
    environment.key  = path;
    environment.gone = !isEnvironment(path);
    const auto name  = path.section(u'/', -1);
    const auto above = QFileInfo(path).path();
    if (const auto noted = QString::fromUtf8(readFile(path + "/.project"_L1)).trimmed(); QFileInfo(noted).isAbsolute() && QFileInfo(noted).isDir()) {
        environment.project = noted;  // from pipenv and virtualenvwrapper
    } else if (PLAIN.contains(name)) {
        environment.project = above;
    }
    environment.name = PLAIN.contains(name) || !environment.project.isEmpty() ? environment.project.section(u'/', -1) : name;
    if (environment.gone) {
        return environment;
    }
    for (const auto& entry : QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
        if (!isPartOfEnvironment(entry)) {
            environment.foreign << entry;
        }
    }
    // made in the folder of the project itself, or in one that was given a name
    const QStringList marks{u"pyproject.toml"_s, u"requirements*.txt"_s, u"setup.py"_s, u"setup.cfg"_s, u"Pipfile"_s};
    if (environment.project.isEmpty()) {
        environment.project = !QDir(path).entryList(marks, QDir::Files).isEmpty() ? path : !QDir(above).entryList(marks, QDir::Files).isEmpty() ? above : QString();
    }
    if (!environment.project.isEmpty()) {
        environment.lists = QDir(environment.project).entryList(marks, QDir::Files);
    }
    environment.manager = managerOf(environment);

    QList<Declared> declared;
    if (environment.manager == "uv"_L1) {
        declared = declaredIn(readFile(environment.project + "/pyproject.toml"_L1));
    }
    std::optional<QStringList> asked;
    if (environment.manager == "uv"_L1) {
        asked.emplace();
        for (const auto& entry : std::as_const(declared)) {
            *asked << entry.id;
        }
    }
    auto contents       = contentsOf(path, asked, environment.project, full);
    environment.python  = contents.python;
    environment.working = contents.working;
    environment.count   = contents.count;
    environment.inside  = contents.inside;
    environment.unmet   = contents.unmet;
    for (auto& part : environment.inside) {
        const auto entry = std::ranges::find(declared, part.id, &Declared::id);
        if (entry != declared.end() && !entry->specifier.isEmpty()) {
            part.limits << PythonLink{.name = {}, .key = {}, .wanted = entry->specifier, .version = {}};
        }
    }
    if (full) {
        auto files = environment.lists.filter(QRegularExpression(uR"(^requirements.*\.txt$)"_s));
        std::ranges::stable_partition(files, [](const QString& file) { return file == "requirements.txt"_L1; });
        environment.listed = requirementsIn(environment.project, files, contents.python);
        for (auto& entry : environment.listed) {
            const auto part = std::ranges::find(environment.inside, entry.id, &PythonPart::id);
            entry.version   = part != environment.inside.end() ? part->version : QString();
            entry.fits      = entry.version.isEmpty() ? entry.limitOnly : satisfies(entry.version, entry.wanted).value_or(true);
        }
    }
    measure(environment);
    environment.used = std::max({lastSign(path + "/pyvenv.cfg"_L1), lastChange(contents.folder), lastChange(path + "/bin"_L1)});
    return environment;
}

QString askedInsteadOf(const PythonEnvironment& environment, const QString& id, const QString& version) {
    QStringList all;
    for (const auto& entry : environment.listed) {
        if (entry.id == id && !satisfies(version, entry.wanted).value_or(true)) {
            all << PythonEnvironments::tr("%1 asks for %2").arg(entry.file, entry.wanted);
        }
    }
    all.removeDuplicates();
    return all.join(", "_L1);
}

PythonStanding standing(const PythonEnvironment& environment, const QString& id, const QString& newest) {
    QStringList files;
    QStringList above;
    QString version;
    for (const auto& entry : environment.listed) {
        if (entry.id != id || entry.version.isEmpty()) {
            continue;
        }
        version         = entry.version;
        const auto text = entry.wanted.isEmpty() ? entry.file : PythonEnvironments::tr("%1 (%2)").arg(entry.file, entry.wanted);
        files << text;
        if (isAbove(entry.version, entry.wanted)) {
            above << text;
        }
    }
    if (!above.isEmpty()) {
        return {.state = u"above"_s, .text = PythonEnvironments::tr("too new for %1").arg(above.join(", "_L1))};
    }
    if (const auto asked = version.isEmpty() ? QString() : askedInsteadOf(environment, id, newest.isEmpty() ? version : newest); !asked.isEmpty()) {
        return {.state = u"against"_s, .text = asked};
    }
    if (const auto part = std::ranges::find(environment.inside, id, &PythonPart::id); part != environment.inside.end() && !newest.isEmpty()) {
        if (const auto build = specialBuild(part->version); !build.isEmpty() && build != specialBuild(newest)) {
            return {.state = u"against"_s, .text = PythonEnvironments::tr("this is the special build “%1”, the update is the regular one").arg(build)};
        }
    }
    return files.isEmpty() || newest.isEmpty() ? PythonStanding() : PythonStanding{.state = u"fits"_s, .text = PythonEnvironments::tr("fits %1").arg(files.join(", "_L1))};
}

QString specialBuild(const QString& version) {
    return version.section(u'+', 1);
}

QStringList goingAlong(const PythonEnvironment& environment, const QStringList& changing) {
    auto going = changing;
    for (bool more = true; more;) {
        more = false;
        for (const auto& part : environment.inside) {
            if (!part.neededBy.isEmpty() && !going.contains(part.id) && std::ranges::all_of(part.neededBy, [&going](const QString& name) { return going.contains(normalized(name)); })) {
                going << part.id;
                more = true;
            }
        }
    }
    return going;
}

QByteArray environmentConstraints(const PythonEnvironment& environment, const QStringList& changing) {
    const auto going = goingAlong(environment, changing);
    QByteArray lines;
    for (const auto& part : environment.inside) {
        QStringList wanted;
        for (const auto& link : part.limits) {
            if (link.fits && !link.wanted.isEmpty() && !going.contains(normalized(link.name))) {
                wanted << link.wanted;
            }
        }
        // uv would take the regular one from PyPI if that suits the others better
        if (!specialBuild(part.version).isEmpty() && !changing.contains(part.id)) {
            wanted << "=="_L1 + part.version;
        }
        wanted.removeDuplicates();
        if (!wanted.isEmpty()) {
            lines += (part.id + wanted.join(u',') + u'\n').toUtf8();
        }
    }
    QHash<QString, QString> files;  // for what is missing, only the first file that names it, as others may be for something else
    for (const auto& entry : environment.listed) {
        const bool missing = entry.version.isEmpty();
        if (!entry.wanted.isEmpty() && !changing.contains(entry.id) && (missing ? files.value(entry.id, entry.file) == entry.file : entry.fits)) {
            files.insert(entry.id, entry.file);
            lines += (entry.id + entry.wanted + u'\n').toUtf8();
        }
    }
    return lines;
}

QByteArray saveEnvironments(const QList<PythonEnvironment>& environments) {
    QJsonArray all;
    for (const auto& environment : environments) {
        all << QJsonObject{{u"key"_s, environment.key}, {u"name"_s, environment.name}, {u"project"_s, environment.project},
            {u"manager"_s, environment.manager}, {u"python"_s, environment.python}, {u"working"_s, environment.working},
            {u"lists"_s, QJsonArray::fromStringList(environment.lists)}, {u"foreign"_s, QJsonArray::fromStringList(environment.foreign)},
            {u"count"_s, environment.count}, {u"size"_s, environment.size}, {u"shared"_s, environment.shared}, {u"used"_s, environment.used},
            {u"managed"_s, environment.managed}, {u"gone"_s, environment.gone}};
    }
    return QJsonDocument(all).toJson(QJsonDocument::Compact);
}

QList<PythonEnvironment> loadEnvironments(const QByteArray& saved) {
    const auto texts = [](const QJsonValue& value) {
        QStringList all;
        for (const auto& entry : value.toArray()) {
            all << entry.toString();
        }
        return all;
    };
    QList<PythonEnvironment> environments;
    for (const auto& value : QJsonDocument::fromJson(saved).array()) {
        const auto entry = value.toObject();
        PythonEnvironment environment;
        environment.key = entry.value("key"_L1).toString();
        if (environment.key.isEmpty()) {
            continue;
        }
        environment.name    = entry.value("name"_L1).toString();
        environment.project = entry.value("project"_L1).toString();
        environment.manager = entry.value("manager"_L1).toString();
        environment.python  = entry.value("python"_L1).toString();
        environment.working = entry.value("working"_L1).toBool();
        environment.lists   = texts(entry.value("lists"_L1));
        environment.foreign = texts(entry.value("foreign"_L1));
        environment.count   = entry.value("count"_L1).toInt();
        environment.size    = entry.value("size"_L1).toInteger();
        environment.shared  = entry.value("shared"_L1).toInteger();
        environment.used    = entry.value("used"_L1).toInteger();
        environment.managed = entry.value("managed"_L1).toBool();
        environment.gone    = entry.value("gone"_L1).toBool();
        environments << environment;
    }
    return environments;
}

QList<Run> projectRuns(const ProjectChange& change) {
    const auto& environment = change.environment;
    auto newer              = change.update.keys();
    newer.sort();
    QList<Run> runs;
    if (environment.manager == "uv"_L1) {
        // these change the project's own list, and then the environment to match
        const QStringList project{u"--project"_s, environment.project};
        QList<std::pair<QStringList, QStringList>> lists;
        for (const auto& entry : declaredIn(readFile(environment.project + "/pyproject.toml"_L1))) {
            if (!change.remove.contains(entry.id)) {
                continue;
            }
            const auto known = std::ranges::find(lists, entry.where, &std::pair<QStringList, QStringList>::first);
            if (known == lists.end()) {
                lists.emplaceBack(entry.where, QStringList{entry.id});
            } else if (!known->second.contains(entry.id)) {
                known->second << entry.id;
            }
        }
        for (const auto& [where, names] : std::as_const(lists)) {
            runs << Run{u"uv"_s, QStringList{u"remove"_s} + project + where + names, {}};
        }
        if (!change.add.isEmpty()) {
            runs << Run{u"uv"_s, QStringList{u"add"_s} + project + change.add, {}};
        }
        if (!newer.isEmpty()) {
            QStringList arguments = QStringList{u"sync"_s} + project + QStringList{u"--inexact"_s};
            for (const auto& name : std::as_const(newer)) {
                arguments << u"--upgrade-package"_s << name;
            }
            runs << Run{u"uv"_s, arguments, {}};
        }
        return runs;
    }
    const QStringList python{u"--python"_s, environment.key + "/bin/python"_L1};
    if (!change.remove.isEmpty()) {
        runs << Run{u"uv"_s, QStringList{u"pip"_s, u"uninstall"_s} + python + change.remove, {}};
    }
    QStringList install = change.add;
    for (const auto& name : std::as_const(newer)) {
        install << name + "=="_L1 + change.update.value(name);
    }
    if (!install.isEmpty()) {
        runs << Run{u"uv"_s, QStringList{u"pip"_s, u"install"_s} + python + QStringList{u"--constraint"_s, change.constraintsFile} + install, {}, false, std::make_shared<Install>(change)};
    }
    return runs;
}

}  // namespace python

PythonEnvironments::PythonEnvironments(QObject* parent) : QObject(parent) {
    connect(&m_reading, &QFutureWatcher<QList<PythonEnvironment>>::finished, this, [this] {
        const bool everywhere = std::exchange(m_everywhere, false);
        // a search that was stopped has not seen everything, so what was known stays
        if (!std::exchange(m_dropped, false) && !(everywhere && m_stopping)) {
            m_list = m_reading.result();
            if (everywhere) {
                m_searched = true;
                m_found.clear();
                for (const auto& environment : std::as_const(m_list)) {
                    m_found << environment.key;
                }
                emit foundChanged();
            }
            save();
            ++m_revision;
        }
        if (const auto next = std::exchange(m_next, Next::Nothing); next != Next::Nothing) {
            start(next == Next::Search);
        }
        emit changed();
        emit loadingChanged();
    });
    auto* ticks = new QTimer(this);
    ticks->setInterval(std::chrono::milliseconds(300));
    connect(ticks, &QTimer::timeout, this, &PythonEnvironments::lookedChanged);
    connect(this, &PythonEnvironments::loadingChanged, ticks, [this, ticks] { searching() ? ticks->start() : ticks->stop(); });
}

PythonEnvironments::~PythonEnvironments() {
    m_reading.disconnect(this);
    m_stopping = true;
    m_reading.waitForFinished();
}

void PythonEnvironments::start(bool everywhere) {
    if (m_reading.isRunning()) {
        m_next = everywhere || m_next == Next::Search ? Next::Search : Next::Refresh;
        return;
    }
    m_dropped    = false;
    m_everywhere = everywhere;
    m_stopping   = false;
    m_looked     = 0;
    m_reading.setFuture(QtConcurrent::run([this, everywhere, folders = m_folders, managed = m_managed, opened = m_opened, found = m_found, before = m_list.isEmpty() ? m_saved : m_list] {
        const auto stopped = [this] { return m_stopping.load(); };
        const auto places  = python::places();
        // those of the apps are with the apps
        const QStringList tools = places.uv + places.pipx + QStringList{QDir::homePath() + "/.cache/uv"_L1};
        const QSet<QString> skipped(tools.cbegin(), tools.cend());
        auto paths = managed + opened + found + python::findEnvironments(folders, false, skipped, stopped);
        if (everywhere) {
            paths << python::findEnvironments({QDir::homePath()}, true, skipped, stopped, &m_looked);
        }
        paths.removeDuplicates();
        QList<PythonEnvironment> all;
        for (const auto& path : std::as_const(paths)) {
            const bool chosen = managed.contains(path);
            if (stopped() && !chosen) {
                break;
            }
            // measuring takes a while, so the others are only read again when opened or searched for,
            // or when their Python went away or came back
            const auto known = std::ranges::find(before, path, &PythonEnvironment::key);
            if (!everywhere && !chosen && !opened.contains(path) && known != before.end() && isEnvironment(path)
                && (python::versionAt(path + "/bin/python"_L1) == known->python) == known->working) {
                all << *known;
                all.last().managed = false;
                continue;
            }
            auto environment  = python::readEnvironment(path, chosen || opened.contains(path));
            environment.managed = chosen;
            if (!environment.gone || chosen) {
                all << environment;
            }
        }
        std::ranges::stable_sort(all, [](const PythonEnvironment& a, const PythonEnvironment& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
        return all;
    }));
    emit loadingChanged();
}

void PythonEnvironments::save() {
    if (m_saved != m_list) {
        m_saved = m_list;
        emit savedChanged();
    }
}

void PythonEnvironments::refresh(const QStringList& folders) {
    m_folders = folders;
    start(false);
}

void PythonEnvironments::searchHome() {
    if (!searching()) {
        start(true);
    }
}

void PythonEnvironments::stop() {
    m_stopping = true;
}

void PythonEnvironments::clear() {
    m_stopping = true;
    m_next     = Next::Nothing;
    m_dropped  = m_reading.isRunning();
    m_searched = false;
    m_opened.clear();
    m_latest.clear();
    m_skipped.clear();
    m_list.clear();
    ++m_revision;
    emit changed();
}

PythonEnvironment PythonEnvironments::environment(const QString& key) const {
    const auto found = std::ranges::find(m_list, key, &PythonEnvironment::key);
    return found != m_list.end() ? *found : PythonEnvironment();
}

void PythonEnvironments::open(const QString& key) {
    if (!m_opened.contains(key)) {
        m_opened << key;
    }
    start(false);  // it may have changed since it was last read
}

void PythonEnvironments::manage(const QString& key, bool managed) {
    if (key.isEmpty() || managed == m_managed.contains(key)) {
        return;
    }
    if (managed) {
        m_managed << key;
    } else {
        m_managed.removeAll(key);
        m_opened.removeAll(key);
        m_opened << key;  // it stays in the list for now
    }
    for (auto& environment : m_list) {
        environment.managed = environment.key == key ? managed : environment.managed;
    }
    ++m_revision;
    emit managedChanged();
    save();
    emit changed();
    start(false);
}

void PythonEnvironments::addFolder(const QUrl& folder) {
    const auto path = QFileInfo(folder.toLocalFile()).canonicalFilePath();
    if (path.isEmpty()) {
        return;
    }
    if (isEnvironment(path)) {
        manage(path, true);
        return;
    }
    QStringList inside;
    for (const auto& entry : QDir(path).entryInfoList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (isEnvironment(entry.filePath())) {
            inside << entry.filePath();
        }
    }
    if (inside.isEmpty()) {
        emit notice(tr("There is no Python environment in %1.").arg(path));
    }
    for (const auto& found : std::as_const(inside)) {
        manage(found, true);
    }
}

void PythonEnvironments::moveToTrash(const QString& key) {
    // looked at again, as it may have changed since
    const auto now = python::readEnvironment(key, false);
    if (environment(key).key.isEmpty() || now.gone || QFileInfo(key).isSymLink() || !now.foreign.isEmpty()) {
        emit notice(tr("%1 was not moved: there is more in it than an environment.").arg(key));
        return;
    }
    if (!QFile::moveToTrash(key)) {
        emit notice(tr("%1 could not be moved to the trash.").arg(key));
        return;
    }
    const bool chosen = m_managed.removeAll(key) > 0;
    m_opened.removeAll(key);
    if (m_found.removeAll(key) > 0) {
        emit foundChanged();
    }
    m_latest.remove(key);
    m_skipped.remove(key);
    m_list.removeIf([&key](const PythonEnvironment& other) { return other.key == key; });
    ++m_revision;
    save();
    if (chosen) {
        emit managedChanged();
    }
    emit changed();
}

PythonPart PythonEnvironments::part(const QString& key, const QString& name) const {
    const auto parts = environment(key).inside;
    const auto found = std::ranges::find(parts, python::normalized(name), &PythonPart::id);
    return found != parts.end() ? *found : PythonPart();
}

bool PythonEnvironments::canChange(const QString& key) const {
    const auto found = environment(key);
    return found.managed && found.working && !found.gone && (found.manager == "uv"_L1 || found.manager == "pip"_L1);
}

bool PythonEnvironments::canTake(const QString& key, const QString& name) const {
    const auto found = part(key, name);
    if (!canChange(key) || (found.role != "added"_L1 && found.role != "stray"_L1)) {
        return false;
    }
    // uv works out itself what has to stay, but only for what is on the project's list
    return environment(key).manager == "uv"_L1 ? found.role == "added"_L1 : found.neededBy.isEmpty();
}

void PythonEnvironments::checkUpdates(const QString& key) {
    const auto wanted  = environment(key);
    const auto program = python::programFor({u"uv"_s, {}, {}});
    if (!m_checking.isEmpty() || !wanted.working) {
        return;
    }
    if (program.isEmpty()) {
        emit notice(tr("This needs the package “uv”, which is not installed."));
        return;
    }
    m_checking = key;
    ++m_revision;
    emit changed();
    auto environment = plainEnvironment();
    environment.insert(u"NO_COLOR"_s, u"1"_s);
    readOutput(this, program, {u"pip"_s, u"list"_s, u"--python"_s, key + "/bin/python"_L1, u"--outdated"_s, u"--format"_s, u"json"_s}, environment, MAX_OUTPUT,
        [this, key](std::expected<QByteArray, OutputFailure> output) {
            m_checking.clear();
            if (output) {
                m_latest.insert(key, python::parsePip(*output));
                m_skipped.remove(key);
            } else {
                emit notice(tr("uv could not look for newer versions."));
            }
            ++m_revision;
            emit changed();
        }, TIMEOUT);
}

QString PythonEnvironments::latest(const QString& key, const QString& name) const {
    const auto found  = part(key, name);
    const auto newest = m_latest.value(key).value(found.id);
    return newest.isEmpty() || found.role == "app"_L1 || python::satisfies(found.version, ">="_L1 + newest).value_or(found.version == newest) ? QString() : newest;
}

QString PythonEnvironments::heldBackBy(const QString& key, const QString& name) const {
    const auto newest = latest(key, name);
    for (const auto& link : part(key, name).limits) {
        if (!newest.isEmpty() && !python::satisfies(newest, link.wanted).value_or(true)) {
            return link.name.isEmpty() ? tr("the project (%1)").arg(link.wanted) : tr("%1 (%2)").arg(link.name, link.wanted);
        }
    }
    return {};
}

void PythonEnvironments::setSkipped(const QList<python::Skipped>& skipped) {
    for (const auto& entry : skipped) {
        m_skipped[entry.environment].insert(entry.id, entry);
    }
    if (!skipped.isEmpty()) {
        ++m_revision;
        emit changed();
    }
}

PythonStanding PythonEnvironments::standing(const QString& key, const QString& name) const {
    const auto id      = python::normalized(name);
    const auto newest  = latest(key, name);
    const auto skipped = m_skipped.value(key).value(id);
    if (!newest.isEmpty() && skipped.version == newest) {
        return {.state = u"against"_s, .text = tr("could not be updated: %1").arg(skipped.reason)};
    }
    return python::standing(environment(key), id, newest);
}
