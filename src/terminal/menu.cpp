// SPDX-License-Identifier: GPL-3.0-or-later
// The menu of Session: lists to pick from with the keyboard, in front of what the commands do.
#include "picklist.hpp"
#include "session.hpp"
#include "textsearch.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace terminal {

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(terminal)
};

using Tone = Console::Tone;

/// Nobody goes through more than that by hand, and each key press would have to sort them.
constexpr qsizetype MAX_ROWS = 2000;

QString dateOf(qint64 seconds) {
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds), QLocale::ShortFormat);
}

/// Lines such as "Version: 1.2", without those that have nothing to say.
class Details {
 public:
    explicit Details(const QString& title) : m_lines{title} { }
    Details& text(const QString& text) {
        if (!text.isEmpty()) {
            m_lines << QString() << text;
        }
        return *this;
    }
    Details& line(const QString& label, const QString& value) {
        if (!value.isEmpty()) {
            m_facts << u"%1: %2"_s.arg(label, value);
        }
        return *this;
    }
    [[nodiscard]] QStringList lines() const { return m_facts.isEmpty() ? m_lines : m_lines + QStringList{QString()} + m_facts; }

 private:
    QStringList m_lines;
    QStringList m_facts;
};

QStringList aboutPackage(const Package& package) {
    const auto size = [](qint64 bytes) { return bytes > 0 ? QLocale().formattedDataSize(bytes) : QString(); };
    Details details(package.title.isEmpty() || package.title == package.name ? package.name : u"%1 (%2)"_s.arg(package.title, package.name));
    details.text(package.summary.isEmpty() ? package.description : package.summary)
        .line(Text::tr("Version"), package.version)
        .line(Text::tr("Installed version"), package.installedVersion)
        .line(Text::tr("Repository"), package.foreign() ? QString() : package.repo)
        .line(Text::tr("Download size"), package.installed() ? QString() : size(package.downloadSize))
        .line(Text::tr("Installed size"), size(package.installSize))
        .line(Text::tr("Installed on"), package.installDate > 0 ? dateOf(package.installDate) : QString())
        .line(Text::tr("Installed as"), !package.installed() ? QString() : package.orphan ? Text::tr("a dependency that nothing needs any more")
                : package.dependency ? Text::tr("a dependency") : Text::tr("an app of its own"))
        .line(Text::tr("Licences"), package.licenses.join(", "_L1))
        .line(Text::tr("Website"), package.url)
        .line(Text::tr("Needs"), package.depends.join(", "_L1))
        .line(Text::tr("Optional"), package.optionalDepends.join("; "_L1));
    return details.lines();
}

QString namesOf(const QList<HistoryItem>& items) {
    QStringList names;
    for (const auto& item : items) {
        names << (item.title.isEmpty() ? item.name : item.title);
    }
    return names.join(", "_L1);
}

QString outlineOf(const HistoryRun& run) {
    QStringList parts;
    for (const auto& [what, items] : {std::pair(Text::tr("Installed"), run.added), std::pair(Text::tr("Updated"), run.updated),
             std::pair(Text::tr("Removed"), run.removed), std::pair(Text::tr("Not done"), run.missed)}) {
        if (!items.isEmpty()) {
            parts << what + u": "_s + namesOf(items);
        }
    }
    return parts.isEmpty() ? run.actions.join(", "_L1) : parts.join(" · "_L1);
}

QStringList aboutRun(const HistoryRun& run, bool output) {
    QStringList lines{dateOf(run.time)};
    for (const auto& [what, items] : {std::pair(Text::tr("Installed"), run.added), std::pair(Text::tr("Updated"), run.updated),
             std::pair(Text::tr("Removed"), run.removed), std::pair(Text::tr("Not done"), run.missed)}) {
        if (!items.isEmpty()) {
            lines << QString() << what + u':';
            for (const auto& item : items) {
                lines << u"  %1 %2"_s.arg(item.title.isEmpty() ? item.name : item.title, item.change());
            }
        }
    }
    for (const auto& failure : run.failures) {
        lines << QString() << Text::tr("Failed: %1").arg(failure.title);
        if (!failure.reason.isEmpty()) {
            lines << failure.reason;
        }
        if (output && !failure.output.isEmpty()) {
            lines << QString() << failure.output;
        }
    }
    return lines;
}

/// The rows with `query` in their name or description, the best first.
QList<Row> matching(const QList<Row>& rows, const QString& query) {
    const TextSearch search(query);
    if (search.isEmpty()) {
        return rows;
    }
    QList<std::pair<int, Row>> found;
    for (const auto& row : rows) {
        const TextSearch::Key key{TextSearch::fold(row.name), {}, TextSearch::fold(row.summary + u' ' + row.source), {}};
        if (const int rank = search.rank(key, false); rank != TextSearch::None) {
            found.append({rank, row});
        }
    }
    std::ranges::stable_sort(found, {}, &std::pair<int, Row>::first);
    QList<Row> result;
    for (const auto& [rank, row] : std::as_const(found)) {
        result << row;
    }
    return result;
}

}  // namespace

QStringList Session::choose(Picker& picker) {
    // what would be printed now would end up in the middle of the list
    m_choosing       = true;
    const auto chosen = picker.run();
    m_choosing       = false;
    for (const auto& text : std::exchange(m_held, {})) {
        m_console.warn(text);
    }
    return chosen;
}

bool Session::menu() {
    const QList<Row> entries{
        {u"u"_s, {}, Text::tr("Update"), {}, {}, Text::tr("everything that has a newer version")},
        {u"i"_s, {}, Text::tr("Install"), {}, {}, Text::tr("search every source that is turned on")},
        {u"r"_s, {}, Text::tr("Remove"), {}, {}, Text::tr("what is installed")},
        {u"o"_s, {}, Text::tr("Orphans"), {}, {}, Text::tr("dependencies that nothing needs any more")},
        {u"h"_s, {}, Text::tr("History"), {}, {}, Text::tr("what was installed, updated and removed")},
        {u"q"_s, {}, Text::tr("Quit"), {}, {}, {}},
    };
    QString last;
    while (true) {
        PickList list(PickList::Kind::Menu, u"Forklift"_s, Text::tr("open"));
        list.setRows(entries);
        for (const auto& entry : entries) {
            if (entry.key == last) {
                break;
            }
            if (!last.isEmpty()) {
                list.press({Key::Down, {}});
            }
        }
        Picker picker(m_console, std::move(list), {.rows = [&](const QString&) { return entries; }});
        const auto chosen = choose(picker);
        if (chosen.isEmpty() || chosen.first() == "q"_L1) {
            return true;
        }
        last = chosen.first();
        try {
            waitForPackages();
            const bool shown = last == "u"_L1 ? (void(update({})), true)
                : last == "i"_L1              ? menuInstall()
                : last == "h"_L1              ? menuHistory()
                                              : menuRemove(last == "o"_L1);
            if (shown) {
                (void)m_console.read(m_console.paint(Text::tr("Enter goes back to the menu."), Tone::Muted));
            }
        } catch (const Interrupted&) {
            m_console.warn(Text::tr("Stopped."));
        }
        // what was declined is not wanted the next time either
        m_backend.clearPending();
    }
}

bool Session::menuInstall() {
    auto& aur     = *m_backend.aur();
    auto& flatpak = *m_backend.flatpak();
    auto& index   = *m_backend.python()->index();
    if (m_backend.flatpakEnabled()) {
        flatpak.refresh();
    }
    const auto keyOf = [](const Hit& hit) { return hit.source + u'/' + hit.id; };
    const auto rows  = [&](const QString& query) {
        if (parseTarget(query).source == "git"_L1) {
            return QList<Row>{{query, u"git"_s, query, {}, {}, Text::tr("the releases of this project")}};
        }
        const TextSearch search(query);
        QList<std::pair<int, Row>> found;
        const auto hits = collect(query).hits;
        for (const auto& hit : hits.first(std::min(hits.size(), MAX_ROWS))) {
            const TextSearch::Key key{TextSearch::fold(hit.source == "flatpak"_L1 ? hit.summary.section(u':', 0, 0) : hit.id), {}, TextSearch::fold(hit.summary), {}};
            const int rank = search.isEmpty() ? 1 : search.rank(key, false);
            // the AUR and PyPI may still have what an earlier query found
            if (rank == TextSearch::None && hit.source != "flatpak"_L1 && (hit.source == "aur"_L1 || hit.source == "python"_L1)) {
                continue;
            }
            found.append({rank == TextSearch::None ? TextSearch::WHOLE_TYPO : rank, {keyOf(hit), hit.source, hit.id, hit.version, hit.installed ? Text::tr("(installed)") : QString(), hit.summary}});
        }
        std::ranges::stable_sort(found, {}, &std::pair<int, Row>::first);
        QList<Row> sorted;
        for (const auto& [rank, row] : std::as_const(found)) {
            sorted << row;
        }
        return sorted;
    };
    const auto details = [&](const Row& row) {
        if (row.source == "aur"_L1) {
            const auto packages = aur.results();
            const auto found    = std::ranges::find(packages, row.name, &AurPackage::name);
            if (found == packages.cend()) {
                return QStringList{row.name};
            }
            return Details(found->name)
                .text(found->description)
                .text(found->outOfDate ? Text::tr("Someone marked it as out of date.") : QString())
                .line(Text::tr("Version"), found->version)
                .line(Text::tr("Installed version"), found->installedVersion)
                .line(Text::tr("Maintainer"), found->maintainer.isEmpty() ? Text::tr("nobody") : found->maintainer)
                .line(Text::tr("Votes"), QString::number(found->votes))
                .line(Text::tr("Popularity"), QString::number(found->popularity, 'f', 2))
                .line(Text::tr("Last change"), found->lastModified > 0 ? dateOf(found->lastModified) : QString())
                .line(Text::tr("Website"), found->url)
                .line(Text::tr("In the AUR"), found->pageUrl())
                .lines();
        }
        if (row.source == "flatpak"_L1) {
            const auto app = flatpak.app(row.name, {});
            return Details(app.title)
                .text(app.summary)
                .line(Text::tr("Version"), app.version)
                .line(Text::tr("Developer"), app.developer)
                .line(Text::tr("Licences"), app.license)
                .line(Text::tr("Website"), app.homepage)
                .line(Text::tr("From"), app.remote)
                .lines();
        }
        const auto* package = row.source == "python"_L1 || row.source == "git"_L1 ? nullptr : m_backend.packageList().find(row.name);
        return package == nullptr ? Details(row.name).text(row.summary).line(Text::tr("Version"), row.version).lines() : aboutPackage(*package);
    };
    const auto settled = [&](const QString& query) {
        const bool link = parseTarget(query).source == "git"_L1;
        if (m_backend.aurEnabled()) {
            aur.search(link ? QString() : query);
        }
        if (m_backend.pythonEnabled() && !link && query.size() > 1 && !query.contains(u' ')) {
            index.lookUp(query);
        }
    };
    const auto status = [&] {
        return aur.searching() || index.busy() || flatpak.loading() ? Text::tr("Searching…") : aur.error();
    };
    Picker picker(m_console, PickList(PickList::Kind::Many, Text::tr("Install"), Text::tr("install")), {rows, details, settled, status});
    QObject here;
    connect(&aur, &AurClient::resultsChanged, &here, [&] { picker.refresh(); });
    connect(&index, &PythonIndex::changed, &here, [&] { picker.refresh(); });
    connect(&flatpak, &FlatpakClient::changed, &here, [&] { picker.refresh(); });
    const auto chosen = choose(picker);
    return !chosen.isEmpty() && (void(install(chosen)), true);
}

bool Session::menuRemove(bool orphans) {
    auto& flatpak = *m_backend.flatpak();
    auto& python  = *m_backend.python();
    if (!orphans) {
        if (m_backend.flatpakEnabled()) {
            flatpak.refresh();
        }
        if (m_backend.pythonEnabled()) {
            python.refresh();
        }
        m_backend.appImages()->refresh();
        m_backend.binaries()->refresh();
    }
    QList<Row> everything;
    const auto gather = [&] {
        everything.clear();
        for (const auto& package : m_backend.packageList().packages()) {
            if (package.installed() && (!orphans || package.orphan)) {
                everything.append({package.name, package.foreign() ? u"local"_s : package.repo, package.name, package.installedVersion,
                    package.orphan ? Text::tr("(orphan)") : package.dependency ? Text::tr("(dependency)") : QString(), package.description});
            }
        }
        if (orphans) {
            return;
        }
        if (m_backend.flatpakEnabled()) {
            for (const auto& app : flatpak.installed()) {
                everything.append({u"flatpak/"_s + app.id, u"flatpak"_s, app.id, app.installedVersion, {}, app.title});
            }
        }
        if (m_backend.pythonEnabled()) {
            for (const auto& package : python.packages()) {
                if (!package.system && python.canRemove(package.key)) {
                    everything.append({u"python/"_s + package.name, u"python"_s, package.name, package.version, {}, package.summary});
                }
            }
        }
        for (const auto& app : m_backend.appImages()->apps()) {
            everything.append({u"appimage/"_s + app.id, u"appimage"_s, app.name, app.version, {}, app.summary});
        }
        for (const auto& program : m_backend.binaries()->tracked()) {
            if (!program.system) {
                everything.append({u"program/"_s + program.name, u"program"_s, program.name, program.release, {}, program.page});
            }
        }
        // what was installed for itself comes first
        std::ranges::stable_sort(everything, [](const Row& a, const Row& b) {
            return std::pair(!a.note.isEmpty(), a.name.toLower()) < std::pair(!b.note.isEmpty(), b.name.toLower());
        });
    };
    gather();
    if (orphans && everything.isEmpty()) {
        m_console.say(Text::tr("There are no orphans."));
        return true;
    }
    const auto details = [&](const Row& row) {
        const auto* package = row.key.contains(u'/') ? nullptr : m_backend.packageList().find(row.key);
        return package == nullptr ? Details(row.name).text(row.summary).line(Text::tr("Version"), row.version).line(Text::tr("From"), row.source).lines()
                                  : aboutPackage(*package);
    };
    const auto status = [&] { return !orphans && (flatpak.loading() || python.loading()) ? Text::tr("Still looking…") : QString(); };
    Picker picker(m_console, PickList(PickList::Kind::Many, orphans ? Text::tr("Orphans") : Text::tr("Remove"), Text::tr("remove")),
        {[&](const QString& query) { return matching(everything, query); }, details, {}, status});
    QObject here;
    const auto again = [&] {
        gather();
        picker.refresh();
    };
    connect(&flatpak, &FlatpakClient::changed, &here, again);
    connect(&python, &PythonClient::changed, &here, again);
    const auto chosen = choose(picker);
    return !chosen.isEmpty() && (void(remove(chosen)), true);
}

bool Session::menuHistory() {
    const auto runs = m_backend.history()->runs();
    if (runs.isEmpty()) {
        m_console.say(Text::tr("Nothing was done with Forklift yet."));
        return true;
    }
    QList<Row> rows;
    for (qsizetype i = 0; i < runs.size(); ++i) {
        rows.append({QString::number(i), {}, dateOf(runs.at(i).time), {}, runs.at(i).failed() ? Text::tr("(failed)") : QString(), outlineOf(runs.at(i))});
    }
    PickList list(PickList::Kind::One, Text::tr("History"), Text::tr("read all of it"));
    while (true) {
        Picker picker(m_console, list, {[&](const QString& query) { return matching(rows, query); }, [&](const Row& row) { return aboutRun(runs.at(row.key.toInt()), false); }});
        const auto chosen = choose(picker);
        if (chosen.isEmpty()) {
            return false;
        }
        m_console.page(harmless(aboutRun(runs.at(chosen.first().toInt()), true).join(u'\n')) + u'\n');
    }
}

}  // namespace terminal
