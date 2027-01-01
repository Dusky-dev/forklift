// SPDX-License-Identifier: GPL-3.0-or-later
#include "session.hpp"
#include "filescan.hpp"
#include "firststart.hpp"
#include "iconprovider.hpp"
#include "pythonrules.hpp"

#include <QApplication>
#include <QEventLoop>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <ranges>
#include <utility>

using namespace Qt::StringLiterals;

namespace terminal {

namespace {

using Tone = Console::Tone;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(terminal)
};

constexpr int DONE        = 0;
constexpr int FAILED      = 1;
constexpr int WRONG_USE   = 2;
constexpr int INTERRUPTED = 130;  // as shells say it

/// More results of one source than this bury those of the others when one is to be picked.
constexpr qsizetype MAX_NUMBERED = 40;

QString helpText() {
    return Text::tr("Forklift installs, removes and updates apps from every source that is turned on in its settings.\n"
                    "\n"
                    "  forklift                     opens the window\n"
                    "  forklift <words>             searches and lets you pick what to install\n"
                    "  forklift search <words>      searches (-Ss)\n"
                    "  forklift install <name>...   installs (-S)\n"
                    "  forklift remove <name>...    removes, with what nothing else needs (-R)\n"
                    "  forklift update [name]...    updates everything, or only what you name (-Syu)\n"
                    "  forklift updates             lists the updates (-Qu)\n"
                    "  forklift menu                does all of that from a menu\n"
                    "  forklift help | version\n"
                    "\n"
                    "  -y, --noconfirm              answers every question with its default\n"
                    "\n"
                    "A name can say where to look: extra/gimp, aur/yay, flatpak/org.gimp.GIMP, python/ruff.\n"
                    "The link of a project on GitHub, Codeberg or GitLab.com can be installed from too.\n"
                    "What you do here is in the History of the window, and built packages are scanned the same way.");
}

/// Package lists can be long, so their entries share lines.
QString listed(const QStringList& entries) {
    return entries.join("  "_L1);
}

QString withNumber(qsizetype number, qsizetype count) {
    return QString::number(number).rightJustified(QString::number(count).size()) + u' ';
}

}  // namespace

int run(const Command& command) {
    const Console console(command.yes);
    if (!command.error.isEmpty()) {
        console.fail(command.error);
        return WRONG_USE;
    }
    if (command.action == Action::Help) {
        console.print(helpText());
        return DONE;
    }
    if (command.action == Action::Version) {
        console.print(u"Forklift "_s + QCoreApplication::applicationVersion());
        return DONE;
    }
    if (command.action == Action::Menu && !Console::interactive()) {
        console.fail(Text::tr("The menu needs a terminal."));
        return WRONG_USE;
    }
    Console::catchInterrupts();
    QGuiApplication::setQuitOnLastWindowClosed(false);
    {
        // the window still has its first start to come
        QSettings settings;
        (void)firststart::pending(settings, QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
    }
    IconProvider icons;
    Backend backend(&icons, Backend::Checks::OnRequest);
    backend.transaction()->setInTerminal();
    Session session(backend, console);
    QTimer::singleShot(0, &session, [&] { QCoreApplication::exit(session.perform(command)); });
    return QApplication::exec();
}

Session::Session(Backend& backend, const Console& console) : m_backend(backend), m_console(console) {
    connect(&m_backend, &Backend::notice, this, [this](const QString& text) { m_choosing ? void(m_held << text) : m_console.warn(text); });
    auto* transaction = m_backend.transaction();
    connect(transaction, &Transaction::logChanged, this, [this](const QString& added) { m_console.print(harmless(added)); });
    connect(transaction, &Transaction::finished, this, [this](bool success) { m_result = success; });

    // what is being downloaded or scanned
    const auto tell = [this](auto* client, auto signal, auto text) {
        connect(client, signal, this, [this, client, text, last = QString()]() mutable {
            if (const auto now = text(client); now != std::exchange(last, now) && !now.isEmpty() && !m_choosing) {
                m_console.status(now);
            }
        });
    };
    const auto fetching = [](const auto* client) {
        return client->subject().isEmpty() ? QString() : Text::tr("Getting %1…").arg(client->subject());
    };
    tell(m_backend.appImages(), &AppImageClient::busyChanged, fetching);
    tell(m_backend.binaries(), &BinaryClient::fetchChanged, fetching);
    tell(m_backend.git(), &GitClient::fetchChanged, fetching);
    tell(m_backend.source(), &SourceClient::subjectChanged, fetching);
    tell(m_backend.clones(), &CloneClient::activityChanged, fetching);
    const auto scanning = [](const FileScanner* scan) { return scan->running() && filescan::enabled() && filescan::available() ? Text::tr("Scanning for known malware…") : QString(); };
    tell(m_backend.appImages()->scan(), &FileScanner::changed, scanning);
    tell(m_backend.binaries()->scan(), &FileScanner::changed, scanning);
    tell(m_backend.git()->scan(), &FileScanner::changed, scanning);
}

int Session::perform(const Command& command) {
    try {
        waitForPackages();
        if (!m_backend.error().isEmpty()) {
            m_console.fail(m_backend.error());
            // a refresh is what helps against empty databases
            if (command.action != Action::Update) {
                return FAILED;
            }
        }
        const auto words = command.names.join(u' ');
        switch (command.action) {
        case Action::Find: return find(words) ? DONE : FAILED;
        case Action::Search: return printSearch(words) ? DONE : FAILED;
        case Action::Install: return install(command.names) ? DONE : FAILED;
        case Action::Remove: return remove(command.names) ? DONE : FAILED;
        case Action::Update: return update(command.names) ? DONE : FAILED;
        case Action::Updates: return listUpdates() ? DONE : FAILED;
        case Action::Menu: return menu() ? DONE : FAILED;
        case Action::Help:
        case Action::Version: break;
        }
        return DONE;
    } catch (const Interrupted&) {
        m_console.warn(Text::tr("Stopped."));
        return INTERRUPTED;
    }
}

void Session::waitFor(const std::function<bool()>& done) {
    auto& transaction = *m_backend.transaction();
    QEventLoop loop;
    QTimer timer;
    int good = 0;
    timer.setInterval(10);
    connect(&timer, &QTimer::timeout, &loop, [&] {
        if (Console::takeInterrupt()) {
            // what runs got the key press as well, and ends by itself if it can be stopped
            if (transaction.state() != Transaction::Running) {
                good = -1;
                loop.quit();
            } else if (transaction.cancellable() || transaction.isPython()) {
                transaction.cancel();
            } else if (transaction.elevated()) {
                m_console.warn(Text::tr("This is not interrupted, as the system could be left half done. It ends by itself."));
            }
            return;
        }
        // one step often leads to the next a moment later
        good = done() ? good + 1 : 0;
        if (good > 1) {
            loop.quit();
        }
    });
    timer.start();
    loop.exec();
    if (good < 0) {
        throw Interrupted{};
    }
}

void Session::waitForPackages() {
    waitFor([this] { return !m_backend.loading() && m_backend.revision() > 0; });
}

bool Session::needSource(bool enabled, const QString& name) const {
    if (!enabled) {
        m_console.fail(Text::tr("%1 is turned off. Turn it on in the window of Forklift, under Settings, Sources.").arg(name));
    }
    return enabled;
}

// ---- searching

Session::Results Session::search(const QString& query) {
    auto& aur     = *m_backend.aur();
    auto& flatpak = *m_backend.flatpak();
    auto& index   = *m_backend.python()->index();
    const bool askPython = m_backend.pythonEnabled() && !query.contains(u' ');
    if (m_backend.aurEnabled()) {
        aur.search(query);
    }
    if (m_backend.flatpakEnabled()) {
        flatpak.refresh();
    }
    if (askPython) {
        index.lookUp(query);  // it only knows whole names
    }
    waitFor([&] { return !aur.searching() && !flatpak.loading() && !index.busy(); });
    auto results = collect(query);
    if (m_backend.aurEnabled() && !aur.error().isEmpty()) {
        m_console.warn(aur.error());
        results.complete = false;
    }
    return results;
}

Session::Results Session::collect(const QString& query) {
    Results results;
    auto& aur     = *m_backend.aur();
    auto& flatpak = *m_backend.flatpak();
    const auto& list     = m_backend.packageList();
    const auto& packages = list.packages();
    for (const auto* package : TextSearch(query).find(packages, [&](const Package& each) { return list.searchKey(&each - packages.constData()); })) {
        // what is installed from elsewhere is found there
        if (!package->foreign()) {
            results.hits.append({package->repo, package->name, package->version, package->description, package->installed()});
        }
    }
    if (m_backend.aurEnabled()) {
        for (const auto& package : aur.results()) {
            if (!package.inRepos) {
                auto summary = package.description;
                if (package.outOfDate) {
                    summary.prepend(Text::tr("(out of date) "));
                }
                results.hits.append({u"aur"_s, package.name, package.version, summary, package.installed});
            }
        }
    }
    if (m_backend.flatpakEnabled()) {
        flatpak.search(query);
        for (const auto& app : flatpak.results()) {
            results.hits.append({u"flatpak"_s, app.id, app.version, app.title + (app.summary.isEmpty() ? QString() : u": "_s + app.summary), app.installed});
        }
    }
    if (const auto project = m_backend.python()->index()->project(); m_backend.pythonEnabled() && !query.contains(u' ') && !project.name.isEmpty()) {
        results.hits.append({u"python"_s, project.name, project.version, project.summary, false});
    }
    return results;
}

void Session::show(const Results& results, bool numbered) {
    const auto line = [&](qsizetype i) {
        const auto& hit = results.hits.at(i);
        m_console.print((numbered ? m_console.paint(withNumber(i + 1, results.hits.size()), Tone::Warning) : QString())
            + m_console.paint(hit.source + u'/', Tone::Accent) + m_console.paint(hit.id, Tone::Bold)
            + (hit.version.isEmpty() ? QString() : u' ' + m_console.paint(hit.version, Tone::Good))
            + (hit.installed ? u' ' + m_console.paint(Text::tr("(installed)"), Tone::Warning) : QString()));
        if (!hit.summary.isEmpty()) {
            m_console.print(u"    "_s + m_console.paint(QString(hit.summary).replace(u'\n', u' '), Tone::Plain));
        }
    };
    for (qsizetype i = 0; i < results.hits.size(); ++i) {
        // the best ones next to the question
        line(numbered ? results.hits.size() - 1 - i : i);
    }
}

bool Session::printSearch(const QString& query) {
    const auto results = search(query);
    show(results, false);
    if (results.hits.isEmpty()) {
        m_console.status(Text::tr("Nothing found."));
    }
    return !results.hits.isEmpty();
}

bool Session::find(const QString& query) {
    auto results = search(query);
    QHash<QString, int> counts;
    const auto before = results.hits.size();
    results.hits.removeIf([&](const Hit& hit) {
        const bool other = hit.source == "aur"_L1 || hit.source == "flatpak"_L1 || hit.source == "python"_L1;
        return ++counts[other ? hit.source : QString()] > MAX_NUMBERED;
    });
    if (results.hits.isEmpty()) {
        m_console.say(Text::tr("Nothing found."));
        return false;
    }
    show(results, true);
    if (before > results.hits.size()) {
        m_console.status(Text::tr("%1 more are not shown. “forklift search” lists all of them.").arg(before - results.hits.size()));
    }
    if (m_console.yes()) {
        return true;  // the default is none
    }
    while (true) {
        const auto answer = m_console.read(m_console.paint(Text::tr("Numbers to install, such as 1 3-5 (nothing to leave):"), Tone::Bold));
        if (!answer || answer->isEmpty()) {
            return true;
        }
        if (const auto numbers = parseNumbers(*answer, results.hits.size())) {
            QStringList names;
            for (const int number : *numbers) {
                names << results.hits.at(number).source + u'/' + results.hits.at(number).id;
            }
            return install(names);
        }
        m_console.say(Text::tr("Give numbers from 1 to %1.").arg(results.hits.size()));
    }
}

// ---- installing

bool Session::queueFromRepository(const Target& target) {
    const auto& list    = m_backend.packageList();
    const auto* package = list.find(target.name);
    if (package != nullptr && !target.source.isEmpty() && package->repo != target.source) {
        m_console.fail(Text::tr("%1 is not in %2, but in %3.").arg(target.name, target.source, package->foreign() ? Text::tr("no repository") : package->repo));
        return false;
    }
    if (package != nullptr) {
        if (package->installed()) {
            m_console.say(Text::tr("%1 is installed already.").arg(target.name));
        } else {
            m_backend.queueMany({target.name}, false);
        }
        return true;
    }
    // a group stands for what is in it
    QStringList members;
    for (const auto& each : list.packages()) {
        if (each.groups.contains(target.name) && !each.foreign() && (target.source.isEmpty() || each.repo == target.source)) {
            members << each.name;
        }
    }
    if (members.isEmpty()) {
        if (!target.source.isEmpty()) {
            m_console.fail(Text::tr("There is no %1 in %2.").arg(target.name, target.source));
        }
        return false;
    }
    m_console.say(Text::tr("%1 is a group of: %2").arg(target.name, members.join(u' ')));
    m_backend.queueMany(members, false);
    return true;
}

bool Session::queueFlatpak(const QString& id) {
    auto& flatpak = *m_backend.flatpak();
    if (flatpak.app(id, {}).installed) {
        m_console.say(Text::tr("%1 is installed already.").arg(id));
        return true;
    }
    if (flatpak.installArguments(id).isEmpty()) {
        m_console.fail(flatpak.available() ? Text::tr("There is no %1 in %2.").arg(id, u"Flatpak"_s) : Text::tr("This needs the package “%1”, which is not installed.").arg(u"flatpak"_s));
        return false;
    }
    if (!m_backend.isFlatpakPending(id, {})) {
        m_backend.toggleFlatpakPending(id, {});
    }
    return true;
}

bool Session::queuePython(const QString& name) {
    auto& python = *m_backend.python();
    auto& index  = *python.index();
    python.refresh();
    index.lookUp(name);
    waitFor([&] { return !python.loading() && !index.busy(); });
    const auto project = index.project();
    if (project.name.isEmpty()) {
        m_console.fail(index.error());
        return false;
    }
    if (const auto present = python.installed(project.name); !present.name.isEmpty()) {
        m_console.say(Text::tr("%1 is installed already, with %2.").arg(present.name, present.origin));
        return true;
    }
    if (!python.uvAvailable()) {
        m_console.fail(Text::tr("This needs the package “%1”, which is not installed.").arg(u"uv"_s));
        return false;
    }
    m_console.print(m_console.paint(project.request + u' ' + project.version, Tone::Bold) + u"  "_s + m_console.paint(project.summary, Tone::Plain));
    m_console.say(Text::tr("Anyone can publish on PyPI, and some names are made to look like others. Check that this is the project you mean."), Tone::Warning);
    m_backend.queuePythonApp(project);
    return true;
}

bool Session::install(const QStringList& names) {
    QStringList fromAur;
    QStringList anywhere;  // in no repository
    QStringList links;
    QList<Target> flatpaks;
    bool good = true;
    for (const auto& name : names) {
        const auto target = parseTarget(name);
        if (target.source == "git"_L1) {
            links << target.name;
        } else if (target.source == "aur"_L1) {
            if (!needSource(m_backend.aurEnabled(), u"AUR"_s)) {
                return false;
            }
            fromAur << target.name;
        } else if (target.source == "flatpak"_L1) {
            if (!needSource(m_backend.flatpakEnabled(), u"Flatpak"_s)) {
                return false;
            }
            flatpaks << target;
        } else if (target.source == "python"_L1) {
            if (!needSource(m_backend.pythonEnabled(), u"Python"_s)) {
                return false;
            }
            good = queuePython(target.name) && good;
        } else if (!queueFromRepository(target)) {
            if (target.source.isEmpty()) {
                anywhere << target.name;
            } else {
                good = false;
            }
        }
    }
    const auto looksLikeFlatpak = [this](const QString& name) { return m_backend.flatpakEnabled() && name.count(u'.') >= 2; };
    if (!flatpaks.isEmpty() || std::ranges::any_of(anywhere, looksLikeFlatpak)) {
        m_backend.flatpak()->refresh();
        waitFor([this] { return !m_backend.flatpak()->loading(); });
        for (const auto& target : std::as_const(flatpaks)) {
            good = queueFlatpak(target.name) && good;
        }
        anywhere.removeIf([&](const QString& name) { return looksLikeFlatpak(name) && !m_backend.flatpak()->installArguments(name).isEmpty() && queueFlatpak(name); });
    }

    QList<AurPackage> again;  // the queue only takes what is not installed
    if (const auto wanted = m_backend.aurEnabled() ? fromAur + anywhere : QStringList(); !wanted.isEmpty()) {
        std::optional<QList<AurPackage>> found;
        bool failed = false;
        m_backend.aur()->lookUp(wanted, [&](const QList<AurPackage>& packages, bool unreachable) {
            failed = unreachable;
            found  = packages;
        });
        waitFor([&] { return found.has_value(); });
        for (const auto& package : std::as_const(*found)) {
            fromAur.removeAll(package.name);
            anywhere.removeAll(package.name);
            if (package.installed) {
                again << package;
            } else if (!m_backend.isAurPending(package.name)) {
                m_backend.toggleAurPending(package);
            }
        }
        anywhere += fromAur;
        if (failed) {
            m_console.fail(Text::tr("Could not ask the AUR about %1. Try again later.").arg(wanted.join(", "_L1)));
            anywhere.clear();
            good = false;
        }
    }
    if (!anywhere.isEmpty()) {
        m_console.fail(m_backend.aurEnabled() ? Text::tr("Neither the repositories nor the AUR have %1.").arg(anywhere.join(", "_L1))
                                              : Text::tr("The repositories do not have %1. The AUR is turned off in the settings of Forklift.").arg(anywhere.join(", "_L1)));
        good = false;
    }
    // what was not meant that way should not be half done
    if (!good) {
        m_console.say(Text::tr("Nothing was installed."));
        return false;
    }
    if (!applyQueue() || (!again.isEmpty() && !reviewAur(again))) {
        return false;
    }
    return std::ranges::all_of(links, [this](const QString& link) { return installFromProject(link); });
}

bool Session::applyQueue() {
    m_backend.beginQueue();
    if (!m_backend.pendingInstall().isEmpty() || !m_backend.pendingRemove().isEmpty()) {
        m_backend.applyPending();
        if (!runTransaction()) {
            return false;
        }
    }
    if (!m_backend.pendingFlatpak().isEmpty()) {
        m_backend.applyPendingFlatpak();
        if (!runTransaction()) {
            return false;
        }
    }
    if (!m_backend.pendingPython().isEmpty()) {
        m_backend.applyPendingPython();
        if (!runTransaction()) {
            return false;
        }
    }
    return m_backend.pendingAur().isEmpty() || reviewAur(m_backend.pendingAur());
}

// ---- operations

void Session::printPlan() const {
    const auto& transaction = *m_backend.transaction();
    m_console.print();
    m_console.say(transaction.title(), Tone::Bold);
    m_console.say(transaction.summary());
    QStringList added;
    QStringList updated;
    QStringList removed;
    for (const auto& entry : transaction.plan()) {
        const auto text = entry.version.isEmpty() ? entry.name : entry.name + u'-' + entry.version;
        (entry.removing ? removed : entry.installed ? updated : added) << m_console.paint(text, entry.requested ? Tone::Bold : Tone::Plain);
    }
    const auto group = [this](const QString& title, const QStringList& entries, Tone tone) {
        if (!entries.isEmpty()) {
            m_console.print(m_console.paint(u"%1 (%2)"_s.arg(title).arg(entries.size()), tone) + u"  "_s + listed(entries));
        }
    };
    group(Text::tr("Install"), added, Tone::Good);
    group(Text::tr("Update"), updated, Tone::Good);
    group(Text::tr("Remove"), removed, Tone::Danger);
    if (!transaction.replacements().isEmpty()) {
        m_console.warn(Text::tr("Conflicting packages to remove: %1").arg(transaction.replacements().join(", "_L1)));
    }
    const auto optionals = transaction.optionals();
    if (!optionals.isEmpty()) {
        m_console.say(Text::tr("Optional add-ons"), Tone::Bold);
        for (qsizetype i = 0; i < optionals.size(); ++i) {
            const auto& addon = optionals.at(i);
            m_console.print(m_console.paint(withNumber(i + 1, optionals.size()), Tone::Warning) + (transaction.selectedOptionals().contains(addon.name) ? u"[x] "_s : u"[ ] "_s)
                + m_console.paint(addon.name, Tone::Bold) + u"  "_s + m_console.paint(addon.description, Tone::Muted));
        }
    }
}

bool Session::confirmPlan() {
    auto& transaction = *m_backend.transaction();
    while (true) {
        const auto optionals = transaction.optionals();
        // pacman's own default, when it is an installation, is to keep what is there
        const bool byDefault = transaction.replacements().isEmpty() || transaction.kind() == Transaction::Upgrade;
        const auto question  = Text::tr("%1?").arg(transaction.confirmLabel());
        if (optionals.isEmpty() || m_console.yes()) {
            return m_console.ask(question, byDefault);
        }
        const auto answer = m_console.read(m_console.paint(question, Tone::Bold) + (byDefault ? u" [Y/n] "_s : u" [y/N] "_s)
            + m_console.paint(Text::tr("or the numbers of add-ons to switch on or off:"), Tone::Muted));
        if (!answer) {
            return false;
        }
        const auto low = answer->toLower();
        if (low.isEmpty() || low == "y"_L1 || low == "yes"_L1 || low == "n"_L1 || low == "no"_L1) {
            return low.isEmpty() ? byDefault : low.startsWith(u'y');
        }
        const auto numbers = parseNumbers(*answer, optionals.size());
        if (!numbers) {
            m_console.say(Text::tr("Give numbers from 1 to %1.").arg(optionals.size()));
            continue;
        }
        for (const int number : *numbers) {
            transaction.toggleOptional(optionals.at(number).name);
            waitFor([&] { return transaction.state() != Transaction::Planning; });
        }
        if (!transaction.planError().isEmpty()) {
            return true;  // runTransaction() says so
        }
        printPlan();
    }
}

bool Session::runTransaction(bool agreed) {
    auto& transaction = *m_backend.transaction();
    auto& notice      = *m_backend.updateNotice();
    waitFor([&] {
        return transaction.state() != Transaction::Planning && !(transaction.state() == Transaction::Confirm && transaction.kind() == Transaction::Upgrade && notice.checking());
    });
    if (transaction.state() == Transaction::Idle) {
        return true;  // it came to nothing
    }
    const auto cancel = [&] {
        transaction.cancel();
        m_console.say(Text::tr("Nothing was changed."));
        return false;
    };
    if (transaction.planError().isEmpty()) {
        printPlan();
        if (transaction.kind() == Transaction::Upgrade && !notice.text().isEmpty()) {
            m_console.warn(Text::tr("Update notice: %1").arg(notice.text()));
        }
        try {
            if (!agreed && !confirmPlan()) {
                return cancel();
            }
        } catch (const Interrupted&) {
            transaction.cancel();
            throw;
        }
    }
    if (!transaction.planError().isEmpty()) {
        m_console.fail(transaction.planError());
        return cancel();
    }

    m_result.reset();
    transaction.confirm();
    waitFor([this] { return m_result.has_value(); });
    bool success = *m_result;
    if (!success && !transaction.failureReason().isEmpty()) {
        m_console.fail(transaction.failureReason());
    }
    if (!transaction.remark().isEmpty()) {
        m_console.warn(Text::tr("The rest was done, but this was skipped:\n%1").arg(transaction.remark()));
    }
    if (!transaction.unseenText().isEmpty()) {
        m_console.print(harmless(transaction.unseenText()));
    }
    if ((!transaction.scanHits().isEmpty() || !transaction.unseenScripts().isEmpty()) && m_console.ask(Text::tr("Install it anyway?"), false)) {
        m_result.reset();
        transaction.installAnyway();
        waitFor([this] { return m_result.has_value(); });
        success = *m_result;
    }
    // everything is read again, which is when it gets into the history
    const auto& python = *m_backend.python();
    waitFor([&] { return !m_backend.loading() && !m_backend.flatpak()->loading() && !python.loading() && !m_backend.python()->environments()->loading(); });
    if (success && !m_backend.secondCopies().isEmpty()) {
        m_console.warn(Text::tr("There is another copy in your home folder, which stays as it is:\n%1").arg(m_backend.secondCopies().join(u'\n')));
    }
    transaction.dismiss();
    if (!success) {
        m_console.fail(Text::tr("The operation did not complete."));
    }
    return success;
}

// ---- reviews

void Session::printFindings(const QList<pkgscan::Finding>& findings) const {
    if (findings.isEmpty()) {
        m_console.say(Text::tr("The automatic check found nothing unusual. It only knows common tricks, so still read the files."));
        return;
    }
    m_console.say(Text::tr("Things to check:"), Tone::Bold);
    for (const auto& finding : findings) {
        const auto tone  = finding.severity == pkgscan::Severity::Danger ? Tone::Danger : finding.severity == pkgscan::Severity::Warning ? Tone::Warning : Tone::Muted;
        const auto place = finding.file.isEmpty() ? QString() : finding.line > 0 ? u"  %1:%2"_s.arg(finding.file).arg(finding.line) : u"  "_s + finding.file;
        m_console.print(u"  "_s + m_console.paint((finding.fresh ? Text::tr("New: %1").arg(finding.title) : finding.title) + place, tone));
        m_console.print(u"      "_s + m_console.paint(QString(finding.detail).replace(u'\n', u' '), Tone::Plain));
        if (!finding.excerpt.isEmpty()) {
            m_console.print(u"      "_s + m_console.paint(finding.excerpt, Tone::Muted));
        }
    }
}

QString Session::recipeText(const QString& changes, const QList<git::DiffRun>& runs, const QString& installed, const QString& pkgbuild,
    const QList<pkgscan::ScriptFile>& files, const QList<pkgscan::Finding>& findings) const {
    QStringList text;
    const auto title = [&](const QString& name) { text << m_console.paint(u"━━━ %1 ━━━"_s.arg(name), Tone::Accent); };
    if (!changes.isEmpty()) {
        title(Text::tr("Changes since version %1").arg(installed));
        const auto lines = changes.split(u'\n');
        QList<Tone> tones(lines.size(), Tone::Plain);
        for (const auto& run : runs) {
            for (qsizetype line = std::max(run.line - 1, 0); line < std::min<qsizetype>(run.line - 1 + run.count, lines.size()); ++line) {
                tones[line] = run.kind == git::DiffRun::Kind::Added ? Tone::Good : run.kind == git::DiffRun::Kind::Removed ? Tone::Danger : Tone::Accent;
            }
        }
        for (qsizetype i = 0; i < lines.size(); ++i) {
            text << m_console.paint(lines.at(i), tones.at(i));
        }
        text << QString();
    }
    const auto file = [&](const QString& name, const QString& content) {
        title(name);
        const auto lines = content.split(u'\n');
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const bool marked = std::ranges::any_of(findings, [&](const pkgscan::Finding& finding) { return finding.file == name && finding.line == i + 1; });
            text << m_console.paint(withNumber(i + 1, lines.size()), Tone::Muted) + m_console.paint(lines.at(i), marked ? Tone::Warning : Tone::Plain);
        }
        text << QString();
    };
    file(u"PKGBUILD"_s, pkgbuild);
    for (const auto& script : files) {
        file(script.name, script.text);
    }
    return text.join(u'\n');
}

Session::Verdict Session::review(const QList<pkgscan::Finding>& findings, const QStringList& hosts, const QString& text, const QString& question) {
    printFindings(findings);
    if (!hosts.isEmpty()) {
        m_console.say(Text::tr("Downloads its sources from: %1").arg(hosts.join(", "_L1)));
    }
    const bool dangerous = std::ranges::contains(findings, pkgscan::Severity::Danger, &pkgscan::Finding::severity);
    if (m_console.yes()) {
        if (dangerous) {
            m_console.fail(Text::tr("The check found something dangerous, so this is not done without asking. Run it again without --noconfirm to decide."));
            return Verdict::Quit;
        }
        return Verdict::Accept;
    }
    bool viewed = false;
    while (true) {
        // Enter shows the files first, and then agrees unless there is something dangerous
        const auto answer = m_console.read(m_console.paint(question, Tone::Bold)
            + (viewed ? (dangerous ? Text::tr(" [y]es, [v]iew, [s]kip, [q]uit:") : Text::tr(" [Y]es, [v]iew, [s]kip, [q]uit:")) : Text::tr(" [y]es, [V]iew the files, [s]kip, [q]uit:")));
        const auto key = !answer ? u"q"_s : answer->isEmpty() ? (viewed ? (dangerous ? QString() : u"y"_s) : u"v"_s) : answer->toLower().first(1);
        if (key == "y"_L1) {
            return Verdict::Accept;
        }
        if (key == "s"_L1 || key == "n"_L1) {
            return Verdict::Skip;
        }
        if (key == "q"_L1) {
            return Verdict::Quit;
        }
        if (key == "v"_L1) {
            m_console.page(text);
            viewed = true;
        }
    }
}

bool Session::reviewAur(const QList<AurPackage>& packages) {
    auto& aur = *m_backend.aur();
    if (!m_backend.paruAvailable()) {
        m_console.say(Text::tr("Packages from the AUR are built with paru, which is not installed."));
        if (m_backend.packageList().find(u"paru"_s) == nullptr) {
            return false;
        }
        m_backend.install(u"paru"_s);
        if (!runTransaction()) {
            return false;
        }
        waitFor([this] { return m_backend.paruAvailable(); });
    }
    auto queue = packages;
    QStringList names;
    for (const auto& package : packages) {
        names << package.name;
    }
    m_console.status(Text::tr("Checking which other AUR packages are needed…"));
    aur.resolve(names);
    waitFor([&] { return !aur.resolving(); });
    for (const auto& problem : aur.problems()) {
        m_console.fail(problem);
    }
    for (const auto& needed : aur.plan()) {
        if (!names.contains(needed.name)) {
            queue << needed;
        }
    }

    QStringList accepted;
    for (qsizetype i = 0; i < queue.size(); ++i) {
        const auto& package = queue.at(i);
        m_console.status(Text::tr("Getting %1…").arg(package.name));
        aur.loadDetails(package.name, package.pkgbase, package.upgradable);
        waitFor([&] { return !aur.loadingDetails(); });
        const auto info = aur.details().name == package.name ? aur.details() : package;
        m_console.print();
        m_console.print((queue.size() > 1 ? Text::tr("Package %1 of %2: ").arg(i + 1).arg(queue.size()) : QString()) + m_console.paint(u"aur/"_s, Tone::Accent)
            + m_console.paint(info.name, Tone::Bold) + u' '
            + m_console.paint(package.newSource ? Text::tr("%1 → newest commit").arg(package.installedVersion)
                      : package.upgradable     ? package.installedVersion + u" → "_s + info.version
                                               : info.version, Tone::Good));
        m_console.say(info.description);
        m_console.say(Text::tr("Maintainer: %1, votes: %2, %3").arg(info.maintainer.isEmpty() ? Text::tr("none") : info.maintainer).arg(info.votes).arg(info.pageUrl()), Tone::Muted);
        if (!package.neededBy.isEmpty()) {
            m_console.say(Text::tr("Needed by: %1").arg(package.neededBy.join(", "_L1)));
        }
        if (info.outOfDate) {
            m_console.warn(Text::tr("This package is flagged as out of date by AUR users."));
        }
        if (aur.pkgbuild().isEmpty()) {
            m_console.fail(Text::tr("The PKGBUILD could not be loaded, so this package cannot be built."));
            return false;
        }
        if (!aur.changesNote().isEmpty()) {
            m_console.say(aur.changesNote());
        }
        const auto text = recipeText(aur.changes(), aur.changeRuns(), package.installedVersion, aur.pkgbuild(), aur.files(), aur.findings());
        switch (review(aur.findings(), aur.sourceHosts(), text, Text::tr("Trust these files and build %1?").arg(info.name))) {
        case Verdict::Accept:
            aur.accept(package.name);
            accepted << package.name;
            break;
        case Verdict::Skip: break;
        case Verdict::Quit: m_console.say(Text::tr("Nothing was built.")); return false;
        }
    }
    if (accepted.isEmpty()) {
        m_console.say(Text::tr("Nothing was built."));
        return false;
    }
    if (const auto blocked = aur.blockedReason(accepted); !blocked.isEmpty()) {
        m_console.fail(blocked);
        return false;
    }
    m_backend.installManyFromAur(accepted);
    // what was just read and accepted is not asked about once more
    return m_backend.transaction()->state() != Transaction::Idle && runTransaction(true);
}

// ---- projects

bool Session::projectsBusy() const {
    return m_backend.appImages()->busy() || !m_backend.binaries()->subject().isEmpty() || !m_backend.binaries()->review().file.isEmpty()
        || !m_backend.git()->subject().isEmpty() || !m_backend.git()->review().name.isEmpty() || !m_backend.source()->subject().isEmpty()
        || !m_backend.source()->review().name.isEmpty() || m_backend.source()->checking() || m_backend.loading()
        || m_backend.transaction()->state() != Transaction::Idle;
}

bool Session::followProjects(const std::function<bool()>& done) {
    auto& transaction = *m_backend.transaction();
    auto& appImages   = *m_backend.appImages();
    auto& binaries    = *m_backend.binaries();
    auto& git         = *m_backend.git();
    auto& source      = *m_backend.source();
    bool good         = true;
    m_recipeAccepted  = false;
    const auto endReviews = [&] {
        m_backend.leavePackageReview();
        m_backend.leaveRecipe();
        m_recipeAccepted = false;
    };
    const auto packageWaits = [&] { return !git.review().name.isEmpty() && !git.scan()->running(); };
    // an accepted one only waits again when there is a problem with it
    const auto recipeWaits = [&] { return !source.review().name.isEmpty() && !source.checking() && (!m_recipeAccepted || !source.problem().isEmpty()); };
    const auto programsWait = [&] { return !binaries.review().file.isEmpty() && !binaries.scan()->running(); };
    m_backend.openPackageReview();
    m_backend.openRecipe();
    while (true) {
        waitFor([&] { return transaction.state() != Transaction::Idle || appImages.undecided() || packageWaits() || recipeWaits() || programsWait() || done(); });
        if (transaction.state() != Transaction::Idle) {
            if (!runTransaction(transaction.kind() == Transaction::BuildSource)) {
                endReviews();
                good = false;
            }
        } else if (appImages.undecided()) {
            m_console.fail(Text::tr("The malware scan recognised something in %1: %2. Do not add it unless you are sure that it is a false alarm.")
                               .arg(appImages.subject(), appImages.scan()->hits().join(", "_L1)));
            const bool add = m_console.ask(Text::tr("Add it anyway?"), false);
            good           = good && add;
            appImages.decide(add);
        } else if (packageWaits()) {
            if (!reviewPackage()) {
                endReviews();
                good = false;
            }
        } else if (recipeWaits()) {
            if (!reviewRecipe()) {
                endReviews();
                good = false;
            }
        } else if (programsWait()) {
            good = pickPrograms() && good;
        } else {
            return good;
        }
    }
}

bool Session::reviewPackage() {
    auto& git      = *m_backend.git();
    const auto info = git.review();
    m_console.print();
    m_console.print(m_console.paint(info.name, Tone::Bold) + u' '
        + m_console.paint(info.installedVersion.isEmpty() ? info.version : info.installedVersion + u" → "_s + info.version, Tone::Good));
    m_console.say(info.description);
    m_console.say(Text::tr("From %1, release %2").arg(info.page, info.release), Tone::Muted);
    if (!info.fromSource && !info.wrapped) {
        m_console.say(Text::tr("Built by: %1").arg(info.packager), Tone::Muted);
    }
    if (!info.problem.isEmpty()) {
        m_console.fail(info.problem);
        return false;
    }
    for (const auto& warning : info.warnings + info.exposures) {
        m_console.warn(warning);
    }
    for (const auto& hit : git.scan()->hits()) {
        m_console.fail(Text::tr("The malware scan recognised: %1").arg(hit));
    }
    if (!git.scan()->note().isEmpty()) {
        m_console.say(git.scan()->note(), Tone::Muted);
    }
    m_console.say(Text::tr("Installing a package writes to the system as root. Nobody at CachyOS or Arch has checked this one."));
    if (info.script.isEmpty()) {
        m_console.say(Text::tr("It has no install script."));
    } else {
        m_console.say(Text::tr("pacman runs its install script as root:"), Tone::Bold);
        printFindings(info.findings);
        m_console.print(harmless(info.changes.isEmpty() ? info.script : info.changes));
    }
    QStringList given;
    for (const auto& stray : info.strays) {
        const bool inTheWay = stray.startsWith("/usr/bin/"_L1);
        if (m_console.ask((inTheWay ? Text::tr("%1 is there already and belongs to no package. Replace it for good?")
                                    : Text::tr("%1 would be started instead of the new program. Delete it for good?")).arg(stray), false)) {
            given << stray;
        } else if (inTheWay) {
            m_console.fail(Text::tr("The package cannot be installed next to %1.").arg(stray));
            return false;
        }
    }
    const bool dangerous = !git.scan()->hits().isEmpty() || std::ranges::contains(info.findings, pkgscan::Severity::Danger, &pkgscan::Finding::severity);
    if (dangerous && !m_console.ask(Text::tr("Install %1 all the same?").arg(info.name), false)) {
        return false;
    }
    m_backend.installReviewed(given);
    return m_backend.transaction()->state() != Transaction::Idle && runTransaction();
}

bool Session::reviewRecipe() {
    auto& source = *m_backend.source();
    if (!source.problem().isEmpty()) {
        m_console.fail(source.problem());
        return false;
    }
    if (const auto recipes = source.review().recipes; recipes.size() > 1 && !m_console.yes()) {
        m_console.say(Text::tr("This project has several recipes:"), Tone::Bold);
        for (qsizetype i = 0; i < recipes.size(); ++i) {
            const auto& recipe = recipes.at(i);
            m_console.print(m_console.paint(withNumber(i + 1, recipes.size()), Tone::Warning) + m_console.paint(recipe == SourceClient::RELEASE_RECIPE ? Text::tr("PKGBUILD of the release files") : recipe, Tone::Plain)
                + (recipe == source.review().recipe ? u" *"_s : QString()));
        }
        const auto answer  = m_console.read(m_console.paint(Text::tr("Which one to build (nothing for the one with a star):"), Tone::Bold));
        const auto numbers = answer ? parseNumbers(*answer, recipes.size()) : std::nullopt;
        if (!numbers) {
            return false;
        }
        if (!numbers->isEmpty() && recipes.at(numbers->first()) != source.review().recipe) {
            source.choose(recipes.at(numbers->first()));
            waitFor([&] { return !source.checking() && source.subject().isEmpty(); });
        }
    }
    const auto info = source.review();
    m_console.print();
    m_console.print(m_console.paint(info.name, Tone::Bold) + u' ' + Text::tr("from %1, release %2").arg(m_console.paint(info.page, Tone::Plain), m_console.paint(info.release, Tone::Good)));
    if (info.newest) {
        m_console.say(Text::tr("This recipe builds the newest source code of the project, which can be newer than release %1.").arg(info.release));
    }
    if (info.unchanged) {
        m_console.say(Text::tr("The recipe is the one you built that version with. The source code it builds is another one."));
    }
    const auto text = recipeText(info.changes, info.changeRuns, info.installedVersion, info.pkgbuild, info.files, info.findings);
    if (review(info.findings, info.hosts, text, Text::tr("Trust these files and build %1?").arg(info.name)) != Verdict::Accept) {
        return false;
    }
    m_recipeAccepted = true;
    m_console.status(Text::tr("Checking what the build needs…"));
    source.accept();
    return true;
}

bool Session::pickPrograms() {
    auto& binaries  = *m_backend.binaries();
    const auto info = binaries.review();
    for (const auto& warning : info.warnings) {
        m_console.warn(warning);
    }
    for (const auto& hit : binaries.scan()->hits()) {
        m_console.fail(Text::tr("The malware scan recognised: %1").arg(hit));
    }
    QStringList chosen;
    for (const auto& program : info.programs) {
        if (program.preferred) {
            chosen << program.name;
        }
    }
    const auto show = [&] {
        m_console.say(Text::tr("Programs in %1, for %2").arg(info.file, BinaryClient::folder()), Tone::Bold);
        for (qsizetype i = 0; i < info.programs.size(); ++i) {
            const auto& program = info.programs.at(i);
            m_console.print(m_console.paint(withNumber(i + 1, info.programs.size()), Tone::Warning) + (chosen.contains(program.name) ? u"[x] "_s : u"[ ] "_s)
                + m_console.paint(program.name, Tone::Bold) + u"  "_s + m_console.paint(program.size, Tone::Muted) + u"  "_s + m_console.paint(program.warning, Tone::Warning));
        }
    };
    const auto toggle = [&](int i) {
        if (const auto& name = info.programs.at(i).name; !chosen.removeOne(name)) {
            chosen << name;
        }
    };
    const bool wanted = pick(show, info.programs.size(), toggle, Text::tr("Install the ticked ones?")) && !chosen.isEmpty()
        && (binaries.scan()->hits().isEmpty() || m_console.ask(Text::tr("Install it anyway?"), false));
    if (wanted) {
        binaries.install(chosen);
    } else {
        binaries.endReview();
    }
    return wanted;
}

bool Session::installFromProject(const QString& link) {
    if (!needSource(m_backend.gitEnabled() || m_backend.appImagesEnabled(), u"Git"_s)) {
        return false;
    }
    auto& appImages = *m_backend.appImages();
    appImages.refresh();
    m_console.status(Text::tr("Looking up %1…").arg(link));
    appImages.lookUp(link);
    waitFor([&] { return !appImages.lookingUp(); });
    const auto offer = appImages.offer();

    struct Choice {
        QString text;
        std::function<void()> start;
    };
    QList<Choice> choices;
    const auto add = [&](const QList<AppImageChoice>& files, const QString& what, const std::function<void(int)>& start) {
        for (int i = 0; i < files.size(); ++i) {
            choices.append({u"%1  %2  %3"_s.arg(m_console.paint(files.at(i).name, Tone::Bold), m_console.paint(what, Tone::Accent), m_console.paint(files.at(i).size, Tone::Muted)), [start, i] { start(i); }});
        }
    };
    add(offer.files, u"AppImage"_s, [&](int i) { appImages.addOffered(i); });
    if (m_backend.gitEnabled()) {
        add(offer.packages, Text::tr("Arch package"), [this](int i) { m_backend.fetchOffered(i); });
        add(offer.programs, Text::tr("program"), [this](int i) { m_backend.fetchProgram(i); });
        if (!offer.release.isEmpty()) {
            choices.append({m_console.paint(Text::tr("Build from source"), Tone::Bold), [this] { m_backend.fetchSource(); }});
        }
    }
    if (choices.isEmpty()) {
        m_console.fail(offer.error.isEmpty() ? Text::tr("There is nothing to install at %1.").arg(link) : offer.error);
        return false;
    }
    m_console.print(m_console.paint(offer.source, Tone::Bold) + u' ' + m_console.paint(offer.release, Tone::Good));
    const qsizetype preferred = offer.files.isEmpty() ? 0 : std::clamp<qsizetype>(offer.preferred, 0, offer.files.size() - 1);
    for (qsizetype i = 0; i < choices.size(); ++i) {
        m_console.print(m_console.paint(withNumber(i + 1, choices.size()), Tone::Warning) + choices.at(i).text + (i == preferred ? u" *"_s : QString()));
    }
    qsizetype chosen = preferred;
    if (!m_console.yes()) {
        const auto answer  = m_console.read(m_console.paint(Text::tr("Which one to install (nothing for the one with a star, q to leave):"), Tone::Bold));
        const auto numbers = answer ? parseNumbers(*answer, choices.size()) : std::nullopt;
        if (!numbers || numbers->size() > 1) {
            m_console.say(Text::tr("Nothing was installed."));
            return false;
        }
        chosen = numbers->isEmpty() ? preferred : numbers->first();
    }
    choices.at(chosen).start();
    const bool good = followProjects([this] { return !projectsBusy(); });
    for (const auto& error : {appImages.error(), m_backend.binaries()->error(), m_backend.git()->error(), m_backend.source()->error()}) {
        if (!error.isEmpty()) {
            m_console.fail(error);
            return false;
        }
    }
    if (good) {
        m_console.say(appImages.added().isEmpty() ? Text::tr("Done.") : appImages.added(), Tone::Good);
    }
    return good;
}

// ---- removing

QList<Session::Removal> Session::removalsOf(const Target& target) {
    QList<Removal> found;
    const auto& name  = target.name;
    const auto& wants = target.source;
    const auto from   = [&wants](QLatin1StringView source) { return wants.isEmpty() || wants == source; };
    const bool other  = wants == "flatpak"_L1 || wants == "python"_L1 || wants == "appimage"_L1 || wants == "program"_L1;
    if (const auto* package = other ? nullptr : m_backend.packageList().find(name); package != nullptr && package->installed()) {
        found.append({package->foreign() ? u"pacman"_s : package->repo, name, name, package->installedVersion, [this, name] {
                          m_backend.queueMany({name}, true);
                          return true;
                      }});
        return found;
    }
    if (from("flatpak"_L1) && m_backend.flatpakEnabled()) {
        m_backend.flatpak()->refresh();
        waitFor([this] { return !m_backend.flatpak()->loading(); });
        for (const auto& app : m_backend.flatpak()->installed()) {
            if (app.id.compare(name, Qt::CaseInsensitive) == 0 || app.title.compare(name, Qt::CaseInsensitive) == 0) {
                found.append({u"flatpak"_s, app.key, app.id, app.title + u" · "_s + app.installation, [this, app] {
                                  m_backend.toggleFlatpakPending(app.id, app.key);
                                  return true;
                              }});
            }
        }
    }
    if (from("python"_L1) && m_backend.pythonEnabled()) {
        auto& python = *m_backend.python();
        python.refresh();
        waitFor([&] { return !python.loading(); });
        for (const auto& package : python.packages()) {
            if (python::normalized(package.name) == python::normalized(name)) {
                found.append({u"python"_s, package.key, package.name, package.origin + u" · "_s + package.version, [this, &python, package] {
                                  if (!python.canRemove(package.key)) {
                                      const auto reason = python.obstacle(package.key);
                                      m_console.fail(reason.isEmpty() ? Text::tr("%1 was installed as root, so it cannot be removed here.").arg(package.name) : reason);
                                      return false;
                                  }
                                  m_backend.setPythonPending({package.key}, u"remove"_s);
                                  return true;
                              }});
            }
        }
    }
    if (from("appimage"_L1)) {
        auto& appImages = *m_backend.appImages();
        appImages.refresh();
        for (const auto& app : appImages.apps()) {
            if (app.id == name || app.name.compare(name, Qt::CaseInsensitive) == 0) {
                found.append({u"appimage"_s, app.id, app.name, app.path, [this, &appImages, app] {
                                  if (!m_console.ask(Text::tr("Delete %1 and its menu entry?").arg(app.path), true)) {
                                      return false;
                                  }
                                  appImages.remove(app.id, app.path);
                                  waitFor([&] { return !appImages.busy(); });
                                  if (!appImages.error().isEmpty()) {
                                      m_console.fail(appImages.error());
                                  }
                                  return appImages.error().isEmpty();
                              }});
            }
        }
    }
    if (from("program"_L1)) {
        auto& binaries = *m_backend.binaries();
        binaries.refresh();
        for (const auto& program : binaries.tracked()) {
            if (program.name == name && !program.system) {
                found.append({u"program"_s, program.path, program.name, program.location, [this, &binaries, program] {
                                  if (!m_console.ask(Text::tr("Delete %1?").arg(program.location), true)) {
                                      return false;
                                  }
                                  binaries.remove(program.path);
                                  if (!binaries.error().isEmpty()) {
                                      m_console.fail(binaries.error());
                                  }
                                  return binaries.error().isEmpty();
                              }});
            }
        }
    }
    return found;
}

bool Session::remove(const QStringList& names) {
    QList<Removal> removals;
    bool foreign = false;
    for (const auto& name : names) {
        const auto found = removalsOf(parseTarget(name));
        if (found.isEmpty()) {
            m_console.fail(Text::tr("%1 is not installed.").arg(name));
            return false;
        }
        qsizetype chosen = 0;
        if (found.size() > 1) {
            m_console.say(Text::tr("%1 is installed more than once:").arg(name), Tone::Bold);
            for (qsizetype i = 0; i < found.size(); ++i) {
                m_console.print(m_console.paint(withNumber(i + 1, found.size()), Tone::Warning) + m_console.paint(found.at(i).source + u'/', Tone::Accent)
                    + m_console.paint(found.at(i).name, Tone::Bold) + u"  "_s + m_console.paint(found.at(i).detail, Tone::Muted));
            }
            const auto answer  = m_console.yes() ? std::nullopt : m_console.read(m_console.paint(Text::tr("Which one to remove:"), Tone::Bold));
            const auto numbers = answer ? parseNumbers(*answer, found.size()) : std::nullopt;
            if (!numbers || numbers->size() != 1) {
                m_console.say(Text::tr("Nothing was removed."));
                return false;
            }
            chosen = numbers->first();
        }
        foreign = foreign || found.at(chosen).source == "pacman"_L1;
        removals << found.at(chosen);
    }
    if (foreign && m_backend.aurEnabled()) {
        // the history notes what came from the AUR, to put it back from there
        m_backend.aur()->checkUpdates();
        waitFor([this] { return !m_backend.aur()->checkingUpdates(); });
    }
    for (const auto& removal : std::as_const(removals)) {
        if (!removal.queue()) {
            return false;
        }
    }
    return applyQueue();
}

// ---- updating

bool Session::pick(const std::function<void()>& show, qsizetype count, const std::function<void(int)>& toggle, const QString& question) {
    while (true) {
        show();
        if (m_console.yes()) {
            return true;
        }
        const auto answer = m_console.read(m_console.paint(question, Tone::Bold) + u" [Y/n] "_s + m_console.paint(Text::tr("or numbers to switch on or off:"), Tone::Muted));
        if (!answer) {
            return false;
        }
        const auto low = answer->toLower();
        if (low.isEmpty() || low == "y"_L1 || low == "yes"_L1) {
            return true;
        }
        if (low == "n"_L1 || low == "no"_L1 || low == "q"_L1) {
            return false;
        }
        if (const auto numbers = parseNumbers(*answer, count)) {
            std::ranges::for_each(*numbers, toggle);
        } else {
            m_console.say(Text::tr("Give numbers from 1 to %1.").arg(count));
        }
    }
}

QList<Session::Update> Session::lookForUpdates() {
    auto& aur     = *m_backend.aur();
    auto& flatpak = *m_backend.flatpak();
    auto& python  = *m_backend.python();
    auto& git     = *m_backend.gitUpdates();
    m_console.status(Text::tr("Looking for updates…"));
    m_backend.checkSources();
    if (m_backend.pythonEnabled()) {
        python.checkUpdates(true);
    }
    // what was asked some hours ago may be answered from what was kept
    waitFor([&] { return !git.checking(); });
    git.check();
    waitFor([&] {
        return !m_backend.checkingUpdates() && !aur.checkingUpdates() && !(m_backend.flatpakEnabled() && (flatpak.loading() || flatpak.checkingUpdates()))
            && !python.loading() && !python.checkingUpdates() && !git.checking();
    });
    if (aur.updateCheckFailed()) {
        m_console.warn(Text::tr("The AUR could not be reached, so its updates may be missing."));
    }
    if (m_backend.flatpakEnabled() && flatpak.updateCheckFailed()) {
        m_console.warn(Text::tr("Flatpak could not look for updates, so its updates may be missing."));
    }
    if (const auto failed = python.updateFailures(); m_backend.pythonEnabled() && !failed.isEmpty()) {
        m_console.warn(Text::tr("Some Python updates may be missing, because this did not answer: %1").arg(failed.join(", "_L1)));
    }
    if (const auto failed = git.checkFailures(); !failed.isEmpty()) {
        m_console.warn(Text::tr("Some git updates may be missing: %1").arg(failed.join(u'\n')));
    }

    QList<Update> updates;
    for (const auto& package : m_backend.packageList().packages()) {
        if (package.upgradable) {
            updates.append({u"repository"_s, package.name, package.name, package.repo, package.installedVersion, package.version});
        }
    }
    const auto newest = Text::tr("newest commit");
    for (const auto& package : aur.updates()) {
        updates.append({u"aur"_s, package.name, package.name, u"aur"_s, package.installedVersion, package.newSource ? newest : package.version,
            !m_backend.skippedAurUpdates().contains(package.name), m_backend.pace()->waiting().value(TagStore::packageKey(package.name)).toString()});
    }
    if (m_backend.flatpakEnabled()) {
        for (const auto& app : flatpak.updates()) {
            updates.append({u"flatpak"_s, app.ref, app.isApp ? app.title : app.id, u"flatpak"_s, app.installedVersion, app.version});
        }
    }
    const auto safe = m_backend.chosenPythonUpdates();
    for (const auto& package : python.updates()) {
        updates.append({u"python"_s, package.key, package.name, package.origin, package.version, package.latest.isEmpty() ? newest : package.latest, safe.contains(package.key)});
    }
    for (const auto& item : git.items()) {
        if (item.kind == "release"_L1) {
            m_console.say(Text::tr("There is a newer Forklift, %1: %2").arg(item.release, item.id));
            continue;  // there is nothing to replace
        }
        // as on the Updates page, these are for the user to pick
        updates.append({u"git"_s, item.key, item.name, item.kind, item.installed, item.commits > 0 ? Text::tr("%1 new commits").arg(item.commits) : item.release, false,
            m_backend.pace()->waiting().value(item.pace).toString()});
    }
    return updates;
}

void Session::printUpdates(const QList<Update>& updates, bool ticks) const {
    for (qsizetype i = 0; i < updates.size(); ++i) {
        const auto& update = updates.at(i);
        m_console.print((ticks ? m_console.paint(withNumber(i + 1, updates.size()), Tone::Warning) + (update.chosen ? u"[x] "_s : u"[ ] "_s) : QString())
            + m_console.paint(update.source + u'/', Tone::Accent) + m_console.paint(update.name, Tone::Bold) + u' '
            + (update.from.isEmpty() ? QString() : m_console.paint(update.from, Tone::Muted) + u" → "_s)
            + m_console.paint(update.to.isEmpty() ? Text::tr("new version") : update.to, Tone::Good)
            + (update.waits.isEmpty() ? QString() : u' ' + m_console.paint(Text::tr("(waits until %1)").arg(update.waits), Tone::Muted)));
    }
}

bool Session::listUpdates() {
    const auto updates = lookForUpdates();
    printUpdates(updates, false);
    if (updates.isEmpty()) {
        m_console.status(Text::tr("Your system is up to date."));
    }
    return !updates.isEmpty();
}

bool Session::update(const QStringList& names) {
    auto updates = lookForUpdates();
    if (!names.isEmpty()) {
        QStringList missing;
        for (auto& update : updates) {
            update.chosen = false;
        }
        for (const auto& name : names) {
            const auto target = parseTarget(name);
            bool found        = false;
            for (auto& update : updates) {
                if (update.name.compare(target.name, Qt::CaseInsensitive) == 0 && (target.source.isEmpty() || target.source == update.source || target.source == update.kind)) {
                    update.chosen = found = true;
                }
            }
            if (!found) {
                missing << name;
            }
        }
        if (!missing.isEmpty()) {
            m_console.say(Text::tr("There is no update for %1.").arg(missing.join(", "_L1)));
        }
        updates.removeIf([](const Update& update) { return !update.chosen && update.kind != "repository"_L1; });
        if (std::ranges::none_of(updates, &Update::chosen)) {
            return missing.isEmpty();
        }
    }
    // without the command that asks the servers, only an update itself knows what is new
    const bool blind = names.isEmpty() && QStandardPaths::findExecutable(u"checkupdates"_s).isEmpty();
    if (updates.isEmpty() && !blind) {
        m_console.say(Text::tr("Your system is up to date."), Tone::Good);
        return true;
    }
    const auto toggle = [&](int i) { updates[i].chosen = !updates.at(i).chosen; };
    const auto partial = [&] {
        const auto isRepository = [](const Update& update) { return update.kind == "repository"_L1; };
        const auto all          = std::ranges::count_if(updates, isRepository);
        const auto chosen       = std::ranges::count_if(updates, [&](const Update& update) { return isRepository(update) && update.chosen; });
        return chosen > 0 && chosen < all;
    };
    const auto show = [&] {
        printUpdates(updates, true);
        if (partial()) {
            m_console.warn(Text::tr("Leaving out updates is not supported by Arch or CachyOS. Programs can stop working when only some packages are new, so update the rest soon."));
        }
    };
    if (!updates.isEmpty() && !pick(show, updates.size(), toggle, Text::tr("Update the ticked ones?"))) {
        m_console.say(Text::tr("Nothing was changed."));
        return false;
    }
    if (blind) {
        m_console.status(Text::tr("The package pacman-contrib is not installed, so new versions in the repositories show up once pacman has asked for them."));
        if (std::ranges::none_of(updates, [](const Update& update) { return update.kind == "repository"_L1; })) {
            updates.append({u"repository"_s, {}, {}, {}, {}, {}});
        }
    }
    return runUpdates(updates);
}

bool Session::runUpdates(const QList<Update>& updates) {
    const auto keys = [&updates](QLatin1StringView kind, bool chosen) {
        QStringList found;
        for (const auto& update : updates) {
            if (update.kind == kind && update.chosen == chosen) {
                found << update.key;
            }
        }
        return found;
    };
    m_backend.beginQueue();
    if (!keys("repository"_L1, true).isEmpty()) {
        m_backend.skipUpdates(keys("repository"_L1, false));
        m_backend.upgradeAll();
        // the list was shown already, and only what conflicts is new in the plan
        waitFor([this] { return m_backend.transaction()->state() != Transaction::Planning; });
        if (!runTransaction()) {
            return false;
        }
    }
    if (!keys("flatpak"_L1, true).isEmpty()) {
        m_backend.skipFlatpakUpdates(keys("flatpak"_L1, false));
        if (m_backend.updateChosenFlatpaks() && !runTransaction(true)) {
            return false;
        }
    }
    if (const auto chosen = keys("python"_L1, true); !chosen.isEmpty()) {
        m_backend.updatePython(chosen);
        if (!runTransaction()) {
            return false;
        }
    }
    if (const auto chosen = keys("git"_L1, true); !chosen.isEmpty()) {
        auto& git = *m_backend.gitUpdates();
        git.choose(keys("git"_L1, false), false);
        git.choose(chosen, true);
        git.updateChosen();
        const bool good = followProjects([&] { return !git.running(); });
        for (const auto& failure : git.failures()) {
            m_console.fail(failure);
        }
        if (!good || !git.failures().isEmpty()) {
            return false;
        }
    }
    const auto chosen = keys("aur"_L1, true);
    auto packages     = m_backend.aur()->updates();
    packages.removeIf([&chosen](const AurPackage& package) { return !chosen.contains(package.name); });
    if (!packages.isEmpty() && !reviewAur(packages)) {
        return false;
    }
    m_console.say(Text::tr("Everything you picked is up to date."), Tone::Good);
    return true;
}

}  // namespace terminal
