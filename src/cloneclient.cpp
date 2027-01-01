// SPDX-License-Identifier: GPL-3.0-or-later
#include "cloneclient.hpp"
#include "process.hpp"
#include "projectrecord.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

#include <algorithm>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;
using gitprojects::Clone;
using gitprojects::Record;

namespace {

constexpr qint64 CHECK_INTERVAL    = 6 * 60 * 60;     ///< seconds between two looks for new commits
constexpr int CHECK_TIMEOUT        = 10 * 60 * 1000;  ///< milliseconds; a check waits for nobody
constexpr qsizetype MESSAGES_LIMIT = 64 * 1024;

const auto LAST_CHECK  = u"git/lastCloneCheck"_s;
const auto TRACKING    = u"git/trackClones"_s;
const auto LAST_FOLDER = u"git/cloneFolder"_s;

QString displayPath(const QString& path) {
    const auto home = QDir::homePath();
    return path == home ? u"~"_s : path.startsWith(home + u'/') ? u"~"_s + path.mid(home.size()) : path;
}

/// The folder a user typed; empty when it is not a full path.
QString fullPath(const QString& text) {
    auto path = text.trimmed();
    if (path == "~"_L1 || path.startsWith("~/"_L1)) {
        path.replace(0, 1, QDir::homePath());
    }
    return path.startsWith(u'/') ? QDir::cleanPath(path) : QString();
}

/// Git looks for a repository in the folders above as well, so the folder has to have its own.
bool isClone(const QString& path) {
    return QFileInfo::exists(path + u"/.git"_s);
}

QProcessEnvironment environment(const QString& directory) {
    auto env = plainEnvironment();
    for (const auto& name : {u"GIT_DIR"_s, u"GIT_WORK_TREE"_s, u"GIT_INDEX_FILE"_s, u"SSH_ASKPASS"_s}) {
        env.remove(name);
    }
    // nobody is there to answer: a window with a question would come up at every check
    env.insert(u"GIT_ASKPASS"_s, QString());
    env.insert(u"GIT_TERMINAL_PROMPT"_s, u"0"_s);
    env.insert(u"SSH_ASKPASS_REQUIRE"_s, u"never"_s);
    env.insert(u"GIT_HTTP_LOW_SPEED_LIMIT"_s, u"1000"_s);
    env.insert(u"GIT_HTTP_LOW_SPEED_TIME"_s, u"30"_s);
    // reading how a clone stands does not get in the way of a git the user runs there
    env.insert(u"GIT_OPTIONAL_LOCKS"_s, u"0"_s);
    if (!directory.isEmpty()) {
        env.insert(u"GIT_CEILING_DIRECTORIES"_s, QFileInfo(directory).path());
    }
    return env;
}

QString describe(const QString& messages) {
    if (messages.contains("terminal prompts disabled"_L1) || messages.contains("Authentication failed"_L1)) {
        return CloneClient::tr("There is no such public project, or git needs a login for it that it does not have.");
    }
    const auto reason = clones::reason(messages);
    return reason.isEmpty() ? CloneClient::tr("git failed without saying why.") : reason;
}

}  // namespace

CloneClient::CloneClient(QObject* parent) : QObject(parent) {
    QSettings settings;
    if (settings.contains(TRACKING)) {
        m_tracking = settings.value(TRACKING).toBool();
    } else if (const auto record = projectrecord::read(); record && !record->clones.empty()) {
        // cloned before there was a switch: they stay, and so does the choice once the last one is gone
        m_tracking = true;
        settings.setValue(TRACKING, true);
    }
}

CloneClient::~CloneClient() {
    if (m_process == nullptr) {
        return;
    }
    m_process->disconnect(this);
    if (m_replacing) {
        m_process->waitForFinished(60000);  // half an update would be left in the folder
    } else {
        terminate();  // git takes away what it cloned so far
        m_process->waitForFinished(5000);
    }
}

void CloneClient::setTracking(bool tracking) {
    if (tracking == m_tracking) {
        return;
    }
    m_tracking = tracking;
    QSettings().setValue(TRACKING, tracking);
    emit trackingChanged();
    if (tracking) {
        refresh();
        checkUpdates(false);
        return;
    }
    // what the user asked for is finished, looking by itself is not
    m_waiting.removeIf([](const Job& job) { return !job.wanted(); });
    if (m_current && m_current->kind == Job::Kind::Check) {
        terminate();
    }
    rebuild();
    emit activityChanged();
}

int CloneClient::updateCount() const {
    return static_cast<int>(std::ranges::count_if(m_clones, [](const CloneItem& item) { return item.behind > 0 && item.ahead == 0; }));
}

const CloneClient::Job* CloneClient::wantedJob() const {
    if (m_current && m_current->wanted()) {
        return &*m_current;
    }
    const auto found = std::ranges::find_if(m_waiting, &Job::wanted);
    return found == m_waiting.end() ? nullptr : &*found;
}

QString CloneClient::subject() const {
    const auto* job = wantedJob();
    return job == nullptr ? QString() : QFileInfo(job->path).fileName();
}

bool CloneClient::updating() const {
    const auto* job = wantedJob();
    return job != nullptr && job->kind == Job::Kind::Update;
}

bool CloneClient::checking() const {
    return (m_current && m_current->kind == Job::Kind::Check) || std::ranges::contains(m_waiting, Job::Kind::Check, &Job::kind);
}

QString CloneClient::lastFolder() const {
    return QSettings().value(LAST_FOLDER, u"~/Projects"_s).toString();
}

void CloneClient::setError(const QString& error) {
    if (std::exchange(m_error, error) != error) {
        emit errorChanged();
    }
}

HistoryItem CloneClient::historyItem(const QString& path) const {
    const auto clones = projectrecord::read().value_or(Record()).clones;
    const auto known  = std::ranges::find(clones, path, &Clone::path);
    HistoryItem item;
    item.kind    = u"clone"_s;
    item.name    = path;
    item.title   = QFileInfo(path).fileName();
    item.summary = displayPath(path);
    item.source  = item.kind;
    item.page    = known != clones.end() ? clones::displayRemote(known->url) : QString();
    return item;
}

void CloneClient::fail(const QString& path, const QString& error) {
    setError(error);
    const bool update = m_current && m_current->kind == Job::Kind::Update;
    auto run = HistoryRun::failure((update ? tr("Update %1") : tr("Clone %1")).arg(displayPath(path)), error);
    run.missed << historyItem(path);
    emit done(run);
}

void CloneClient::clearError() {
    setError({});
}

void CloneClient::setProgress(int progress) {
    if (std::exchange(m_progress, progress) != progress) {
        emit progressChanged();
    }
}

bool CloneClient::change(const std::function<void(Record&)>& change) {
    const auto saved = projectrecord::change(change);
    if (!saved) {
        setError(saved.error());
    }
    rebuild();
    return saved.has_value();
}

bool CloneClient::usable(const QString& link) const {
    return clones::parseLink(link).has_value();
}

QString CloneClient::target(const QString& link, const QString& folder) const {
    const auto parsed = clones::parseLink(link);
    const auto parent = fullPath(folder);
    return !parsed || parent.isEmpty() ? QString() : displayPath(QDir(parent).filePath(parsed->name));
}

QString CloneClient::folderText(const QUrl& folder) const {
    return displayPath(folder.toLocalFile());
}

void CloneClient::rebuild() {
    const auto record = projectrecord::read();
    if (!record) {
        setError(projectrecord::damaged());
        return;
    }
    QList<CloneItem> items;
    for (const auto& clone : m_tracking ? record->clones : decltype(record->clones){}) {
        const Job update{.kind = Job::Kind::Update, .path = clone.path};
        const auto known = m_known.constFind(clone.path);
        const bool there = isClone(clone.path);
        CloneItem item{
            .path     = clone.path,
            .name     = QFileInfo(clone.path).fileName(),
            .location = displayPath(clone.path),
            .folder   = QUrl::fromLocalFile(clone.path),
            .page     = clones::displayRemote(clone.url),
            .branch   = {},
            .missing  = !there,
            .problem  = {},
            .made     = clone.made,
            .busy     = m_current == update || m_waiting.contains(update),
        };
        if (there && known != m_known.cend()) {
            item.known   = true;
            item.branch  = known->state.branch;
            item.follows = known->state.follows;
            item.behind  = known->state.behind;
            item.ahead   = known->state.ahead;
            item.changed = known->state.changed;
            item.problem = known->problem;
        }
        items << std::move(item);
    }
    std::ranges::sort(items, [](const CloneItem& a, const CloneItem& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    if (items != m_clones) {
        m_clones = std::move(items);
        emit changed();
    }
}

void CloneClient::queue(const Job& job) {
    if (m_waiting.contains(job) || (m_current == job && job.wanted())) {
        return;
    }
    if (job.wanted()) {
        const auto first = std::ranges::find_if_not(m_waiting, &Job::wanted);
        m_waiting.insert(first, job);
        if (m_current && m_current->kind == Job::Kind::Check) {
            m_waiting << *m_current;  // looked at again later
            terminate();
        }
    } else {
        m_waiting << job;
    }
    next();
}

void CloneClient::next() {
    if (!m_current && !m_waiting.isEmpty()) {
        m_current = m_waiting.takeFirst();
        switch (m_current->kind) {
        case Job::Kind::Refresh: readStatus(m_current->path, [this](bool) { finish(); }); break;
        case Job::Kind::Check: check(m_current->path); break;
        case Job::Kind::Add: startAdd(*m_current); break;
        case Job::Kind::Update: startUpdate(m_current->path); break;
        case Job::Kind::Clone: startClone(*m_current); break;
        }
    }
    emit activityChanged();
}

void CloneClient::finish() {
    m_current.reset();
    m_replacing = false;
    setProgress(-1);
    rebuild();
    // not from within the answer of the process that just ended
    QMetaObject::invokeMethod(this, &CloneClient::next, Qt::QueuedConnection);
}

void CloneClient::git(const QString& directory, const QStringList& arguments, std::function<void(const Answer&)> done, int timeout) {
    auto* process = new QProcess(this);
    m_process     = process;
    m_stopped     = false;
    process->setProcessEnvironment(environment(directory));
    process->setStandardInputFile(QProcess::nullDevice());
    // a group of its own, so that the helpers it starts are stopped with it
    process->setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
    auto messages = std::make_shared<QByteArray>();
    connect(process, &QProcess::readyReadStandardError, this, [this, process, messages] {
        *messages += process->readAllStandardError();
        if (messages->size() > MESSAGES_LIMIT) {
            *messages = messages->last(MESSAGES_LIMIT / 2);
        }
        setProgress(clones::downloadProgress(QString::fromUtf8(*messages)));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {  // finished() is not emitted then
            process->deleteLater();
            m_process = nullptr;
            m_waiting.clear();
            if (const auto text = tr("git could not be started. Is it installed?"); m_current && m_current->kind >= Job::Kind::Update) {
                fail(m_current->path, text);
            } else {
                setError(text);
            }
            finish();
        }
    });
    connect(process, &QProcess::finished, this, [this, process, messages, done](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        m_process = nullptr;
        *messages += process->readAllStandardError();
        if (m_stopped) {
            if (m_current && m_current->wanted() && isClone(m_current->path)) {
                m_waiting << Job{.kind = Job::Kind::Refresh, .path = m_current->path};
            }
            finish();
            return;
        }
        done({.ok = status == QProcess::NormalExit && code == 0, .output = QString::fromUtf8(process->readAllStandardOutput()), .messages = QString::fromUtf8(*messages)});
    });
    if (timeout > 0) {
        QTimer::singleShot(timeout, process, [process] {
            if (const auto pid = process->processId(); pid > 0) {
                ::kill(-static_cast<pid_t>(pid), SIGTERM);
            }
        });
    }
    // submodules are updated in a step of their own
    QStringList all{u"-c"_s, u"core.hooksPath=/dev/null"_s, u"-c"_s, u"core.fsmonitor=false"_s, u"-c"_s, u"core.quotePath=false"_s, u"-c"_s, u"submodule.recurse=false"_s};
    if (!directory.isEmpty()) {
        all << u"-C"_s << directory;
    }
    process->start(u"git"_s, all + arguments);
}

void CloneClient::terminate() {
    if (m_process == nullptr) {
        return;
    }
    if (const auto pid = m_process->processId(); pid > 0) {
        m_stopped = true;
        ::kill(-static_cast<pid_t>(pid), SIGTERM);
    }
}

void CloneClient::stop() {
    m_waiting.removeIf([](const Job& job) { return job.wanted(); });
    if (m_current && m_current->wanted() && !m_replacing) {
        terminate();
    }
    rebuild();
    emit activityChanged();
}

void CloneClient::readStatus(const QString& path, std::function<void(bool)> done) {
    if (!isClone(path)) {
        m_known.remove(path);
        done(false);
        return;
    }
    git(path, {u"status"_s, u"--porcelain=v2"_s, u"--branch"_s, u"--ahead-behind"_s, u"--untracked-files=no"_s}, [this, path, done = std::move(done)](const Answer& answer) {
        auto& known = m_known[path];
        if (answer.ok) {
            known.state = clones::parseStatus(answer.output);
        } else {
            known = {.state = {}, .problem = describe(answer.messages)};
        }
        done(answer.ok);
    });
}

void CloneClient::check(const QString& path) {
    if (!isClone(path)) {
        finish();
        return;
    }
    git(
        path, {u"fetch"_s, u"--quiet"_s, u"--recurse-submodules=no"_s},
        [this, path](const Answer& fetched) {
            const auto problem = fetched.ok ? QString() : describe(fetched.messages);
            readStatus(path, [this, path, problem](bool ok) {
                if (ok) {
                    m_known[path].problem = problem;
                }
                finish();
            });
        },
        CHECK_TIMEOUT);
}

void CloneClient::refresh() {
    rebuild();
    for (const auto& item : std::as_const(m_clones)) {
        queue({.kind = Job::Kind::Refresh, .path = item.path});
    }
}

void CloneClient::checkUpdates(bool now) {
    QSettings settings;
    const auto last = settings.value(LAST_CHECK).toDateTime();
    const auto age  = last.secsTo(QDateTime::currentDateTimeUtc());
    if (checking() || (!now && last.isValid() && age >= 0 && age <= CHECK_INTERVAL)) {
        return;
    }
    rebuild();
    if (m_clones.isEmpty()) {
        return;
    }
    settings.setValue(LAST_CHECK, QDateTime::currentDateTimeUtc());
    for (const auto& item : std::as_const(m_clones)) {
        queue({.kind = Job::Kind::Check, .path = item.path});
    }
}

void CloneClient::add(const QUrl& folder) {
    clearError();
    const auto path = QFileInfo(folder.toLocalFile()).canonicalFilePath();
    if (path.isEmpty() || !isClone(path)) {
        setError(tr("%1 is not a clone of a git project. Pick the folder that has the project in it, not one above or below it.").arg(folderText(folder)));
        return;
    }
    queue({.kind = Job::Kind::Add, .path = path});
}

void CloneClient::startAdd(const Job& job) {
    git(job.path, {u"config"_s, u"--local"_s, u"--get-regexp"_s, u"^remote\\..*\\.url$"_s}, [this, path = job.path](const Answer& answer) {
        // "remote.<name>.url <address>"
        const auto remotes = answer.output.split(u'\n', Qt::SkipEmptyParts);
        if (remotes.isEmpty()) {
            setError(answer.messages.isEmpty() ? tr("%1 has no address to get updates from.").arg(displayPath(path)) : describe(answer.messages));
            finish();
            return;
        }
        const auto origin = std::ranges::find_if(remotes, [](const QString& line) { return line.startsWith("remote.origin.url "_L1); });
        // kept without a password that may be in it
        const auto url = clones::displayRemote((origin == remotes.end() ? remotes.constFirst() : *origin).section(u' ', 1));
        change([&](Record& record) {
            if (!std::ranges::contains(record.clones, path, &Clone::path)) {
                record.clones << Clone{.path = path, .url = url, .made = false};
            }
        });
        check(path);
    });
}

void CloneClient::clone(const QString& link, const QString& folder) {
    clearError();
    const auto parsed = clones::parseLink(link);
    const auto parent = fullPath(folder);
    if (!parsed || parent.isEmpty()) {
        return;
    }
    const auto path = QDir(parent).filePath(parsed->name);
    if (const QFileInfo there(path); (there.exists() || there.isSymLink()) && (!there.isDir() || !QDir(path).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))) {
        setError(isClone(path) ? tr("%1 is there already. Use “Add a folder I have…” to track it.").arg(displayPath(path))
                               : tr("%1 is there already. Pick another folder.").arg(displayPath(path)));
        return;
    }
    QSettings().setValue(LAST_FOLDER, displayPath(parent));
    emit lastFolderChanged();
    queue({.kind = Job::Kind::Clone, .path = path, .url = parsed->url});
}

void CloneClient::startClone(const Job& job) {
    git({}, {u"clone"_s, u"--progress"_s, u"--no-recurse-submodules"_s, u"--"_s, job.url, job.path}, [this, job](const Answer& answer) {
        if (!answer.ok) {
            fail(job.path, tr("%1 could not be cloned: %2").arg(clones::displayRemote(job.url), describe(answer.messages)));
            finish();
            return;
        }
        const auto path = QFileInfo(job.path).canonicalFilePath();
        change([&](Record& record) {
            record.clones.removeIf([&path](const Clone& other) { return other.path == path; });
            record.clones << Clone{.path = path, .url = job.url, .made = true};
        });
        auto run = HistoryRun::now();
        run.added << historyItem(path);
        emit this->done(run);
        const auto done = [this, path] { readStatus(path, [this](bool) { finish(); }); };
        if (!QFileInfo::exists(path + u"/.gitmodules"_s)) {
            done();
            return;
        }
        git(path, {u"submodule"_s, u"update"_s, u"--init"_s, u"--recursive"_s, u"--progress"_s}, [this, path, done](const Answer& submodules) {
            if (!submodules.ok) {
                setError(tr("%1 was cloned, but other projects it includes could not be downloaded: %2").arg(displayPath(path), describe(submodules.messages)));
            }
            done();
        });
    });
}

void CloneClient::update(const QString& path) {
    if (std::ranges::contains(m_clones, path, &CloneItem::path)) {
        clearError();
        queue({.kind = Job::Kind::Update, .path = path});
        rebuild();
    }
}

void CloneClient::updateAll() {
    const auto items = m_clones;
    for (const auto& item : items) {
        if (item.behind > 0 && item.ahead == 0) {
            update(item.path);
        }
    }
}

void CloneClient::startUpdate(const QString& path) {
    if (!isClone(path)) {
        finish();
        return;
    }
    git(path, {u"fetch"_s, u"--progress"_s, u"--recurse-submodules=no"_s}, [this, path](const Answer& fetched) {
        if (!fetched.ok) {
            fail(path, tr("%1 was not updated: %2").arg(displayPath(path), describe(fetched.messages)));
            finish();
            return;
        }
        readStatus(path, [this, path](bool ok) {
            const auto& known = m_known[path];
            if (ok) {
                m_known[path].problem.clear();
            }
            // with commits of the user it is for them to say how the two go together
            if (!ok || !known.state.follows || known.state.behind == 0 || known.state.ahead > 0) {
                finish();
                return;
            }
            forward(path);
        });
    });
}

void CloneClient::forward(const QString& path) {
    const auto done = [this, path] { readStatus(path, [this](bool) { finish(); }); };
    // Submodules are only touched when each is at the commit the project asks for: at another
    // one, marked with '+', the user is working on it. '-' is one that was left out.
    git(path, {u"submodule"_s, u"status"_s, u"--recursive"_s}, [this, path, done](const Answer& before) {
        const auto lines   = before.output.split(u'\n', Qt::SkipEmptyParts);
        const auto has     = [&lines](QChar mark) { return std::ranges::any_of(lines, [mark](const QString& line) { return line.startsWith(mark); }); };
        const bool own     = !before.ok || has(u'+') || has(u'U');
        const bool partial = has(u'-');
        const int behind   = m_known.value(path).state.behind;
        m_replacing        = true;
        emit activityChanged();
        // Files the project ignores count as the user's too: git would replace them without a word.
        git(path, {u"merge"_s, u"--ff-only"_s, u"--no-autostash"_s, u"--no-overwrite-ignore"_s, u"--no-stat"_s, u"@{upstream}"_s},
            [this, path, done, own, partial, behind](const Answer& merged) {
                if (!merged.ok) {
                    const auto files = clones::blockingFiles(merged.messages);
                    fail(path, files.isEmpty() ? tr("%1 was not updated: %2").arg(displayPath(path), describe(merged.messages))
                                             : tr("%1 was not updated, because files of yours are in the way: %2. Nothing was changed.")
                                                   .arg(displayPath(path), files.size() > 3 ? files.first(3).join(u", "_s) + u" …"_s : files.join(u", "_s)));
                    done();
                    return;
                }
                auto run     = HistoryRun::now();
                auto item    = historyItem(path);
                item.version = tr("%n new commit(s)", nullptr, behind);
                run.updated << item;
                emit this->done(run);
                if (!QFileInfo::exists(path + u"/.gitmodules"_s)) {
                    done();
                    return;
                }
                if (own) {
                    setError(tr("%1 was updated, but not the projects inside it, because you changed one of them.").arg(displayPath(path)));
                    done();
                    return;
                }
                QStringList submodules{u"submodule"_s, u"update"_s, u"--recursive"_s};
                if (!partial) {
                    submodules << u"--init"_s;
                }
                git(path, submodules, [this, path, done](const Answer& answer) {
                    if (!answer.ok) {
                        setError(tr("%1 was updated, but not all of the projects inside it: %2").arg(displayPath(path), describe(answer.messages)));
                    }
                    done();
                });
            });
    });
}

void CloneClient::remove(const QString& path, bool trash) {
    const auto found = std::ranges::find(m_clones, path, &CloneItem::path);
    if (found == m_clones.end() || found->busy) {
        return;
    }
    clearError();
    // a folder the user made themselves is never deleted
    const bool gone = trash && found->made && !found->missing;
    auto run        = HistoryRun::now();
    if (gone) {
        if (!QFile::moveToTrash(path)) {
            setError(tr("%1 could not be moved to the trash.").arg(displayPath(path)));
            emit done(HistoryRun::failure(tr("Remove %1").arg(displayPath(path)), m_error));
            return;
        }
        run.removed << historyItem(path);
    }
    m_waiting.removeIf([&path](const Job& job) { return job.path == path; });
    m_known.remove(path);
    change([&path](Record& record) { record.clones.removeIf([&path](const Clone& clone) { return clone.path == path; }); });
    emit done(run);  // only taken off the list, it stays what it is
}
