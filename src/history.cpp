// SPDX-License-Identifier: GPL-3.0-or-later
#include "history.hpp"
#include "textsearch.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

#include <algorithm>
#include <array>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

/// The texts of an item and what they are called in the file.
constexpr std::array FIELDS{
    std::pair{"kind"_L1, &HistoryItem::kind},
    std::pair{"name"_L1, &HistoryItem::name},
    std::pair{"title"_L1, &HistoryItem::title},
    std::pair{"summary"_L1, &HistoryItem::summary},
    std::pair{"source"_L1, &HistoryItem::source},
    std::pair{"version"_L1, &HistoryItem::version},
    std::pair{"previous"_L1, &HistoryItem::previous},
    std::pair{"page"_L1, &HistoryItem::page},
    std::pair{"request"_L1, &HistoryItem::request},
    std::pair{"place"_L1, &HistoryItem::place},
    std::pair{"environment"_L1, &HistoryItem::environment},
    std::pair{"kept"_L1, &HistoryItem::kept},
};

QList<HistoryItem> readItems(const QJsonValue& value) {
    QList<HistoryItem> items;
    for (const auto& entry : value.toArray()) {
        const auto object = entry.toObject();
        HistoryItem item;
        for (const auto& [key, field] : FIELDS) {
            item.*field = object.value(key).toString();
        }
        item.requested = !object.value("along"_L1).toBool();
        if (!item.kind.isEmpty() && !item.name.isEmpty()) {
            items << item;
        }
    }
    return items;
}

QJsonArray writeItems(const QList<HistoryItem>& items) {
    QJsonArray array;
    for (const auto& item : items) {
        QJsonObject object;
        for (const auto& [key, field] : FIELDS) {
            if (const auto& text = item.*field; !text.isEmpty()) {
                object.insert(key, text);
            }
        }
        if (!item.requested) {
            object.insert("along"_L1, true);
        }
        array << object;
    }
    return array;
}

HistoryRun readRun(const QJsonObject& object) {
    HistoryRun run{.time = object.value("time"_L1).toInteger(), .added = readItems(object.value("added"_L1)), .removed = readItems(object.value("removed"_L1))};
    run.updated = readItems(object.value("updated"_L1));
    run.missed  = readItems(object.value("missed"_L1));
    run.id      = object.value("id"_L1).toInteger();
    for (const auto& action : object.value("actions"_L1).toArray()) {
        run.actions << action.toString();
    }
    for (const auto& entry : object.value("failures"_L1).toArray()) {
        const auto failure = entry.toObject();
        run.failures << HistoryFailure{.title = failure.value("title"_L1).toString(), .reason = failure.value("reason"_L1).toString(), .output = failure.value("output"_L1).toString()};
    }
    return run;
}

QJsonObject writeRun(const HistoryRun& run) {
    QJsonObject object{{"time"_L1, run.time}};
    if (run.id != 0) {
        object.insert("id"_L1, run.id);
    }
    if (!run.actions.isEmpty()) {
        object.insert("actions"_L1, QJsonArray::fromStringList(run.actions));
    }
    for (const auto& [key, items] : {std::pair{"added"_L1, &run.added}, std::pair{"removed"_L1, &run.removed}, std::pair{"updated"_L1, &run.updated}, std::pair{"missed"_L1, &run.missed}}) {
        if (!items->isEmpty()) {
            object.insert(key, writeItems(*items));
        }
    }
    QJsonArray failures;
    for (const auto& failure : run.failures) {
        failures << QJsonObject{{"title"_L1, failure.title}, {"reason"_L1, failure.reason}, {"output"_L1, failure.output}};
    }
    if (!failures.isEmpty()) {
        object.insert("failures"_L1, failures);
    }
    return object;
}

bool isEmpty(const HistoryRun& run) {
    return !run.failed() && !run.effective() && run.actions.isEmpty();
}

bool contains(const QList<HistoryItem>& items, const HistoryItem& item) {
    return std::ranges::any_of(items, [&item](const HistoryItem& other) { return other.same(item); });
}

/// Adds what a later step did to what the ones before it did.
void join(HistoryRun& run, const HistoryRun& step) {
    // what one step removed and the next one added again was not removed
    for (const auto& item : step.added) {
        if (run.removed.removeIf([&item](const HistoryItem& other) { return other.same(item); }) == 0) {
            run.added << item;
        }
    }
    for (const auto& item : step.removed) {
        if (run.added.removeIf([&item](const HistoryItem& other) { return other.same(item); }) == 0 && !contains(run.removed, item)) {
            run.removed << item;
        }
    }
    for (const auto& item : step.updated) {
        const auto before = std::ranges::find_if(run.updated, [&item](const HistoryItem& other) { return other.same(item); });
        if (before == run.updated.end()) {
            run.updated << item;
        } else {
            before->version = item.version;
        }
    }
    for (const auto& item : step.missed) {
        if (!contains(run.missed, item)) {
            run.missed << item;
        }
    }
    run.failures += step.failures;
    for (const auto& action : step.actions) {
        if (!run.actions.contains(action)) {
            run.actions << action;
        }
    }
}

}  // namespace

QString HistoryItem::icon() const {
    if (kind == "package"_L1) {
        return name;
    }
    return kind == "program"_L1 || kind == "clone"_L1 ? title : kind + u'/' + name;
}

QString HistoryItem::change() const {
    if (previous.isEmpty() || version.isEmpty() || previous == version) {
        return version.isEmpty() ? previous : version;
    }
    return previous + u" → "_s + version;
}

bool HistoryItem::isCopy(const QString& origin, const QString& location) const {
    if (!place.isEmpty() && location == place) {
        return true;
    }
    if (source != "uv"_L1 && source != "pipx"_L1) {
        return false;
    }
    // apps are installed again with uv, also those that were of pipx
    if (place.isEmpty()) {
        return origin == source || origin == "uv"_L1;
    }
    return origin == "uv"_L1 && !kept.split(u'\n').contains(location);
}

HistoryRun HistoryRun::now() {
    return {.time = QDateTime::currentSecsSinceEpoch(), .added = {}, .removed = {}};
}

HistoryRun HistoryRun::failure(const QString& title, const QString& reason, const QString& output) {
    auto run = now();
    run.actions << title;
    run.failures << HistoryFailure{.title = title, .reason = reason, .output = output};
    return run;
}

History::History(QString path, QObject* parent) : QObject(parent), m_path(std::move(path)) {
    load();
}

void History::load() {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    m_runs.clear();
    for (const auto& entry : QJsonDocument::fromJson(file.readAll()).object().value("runs"_L1).toArray()) {
        if (auto run = readRun(entry.toObject()); !isEmpty(run)) {
            m_runs << std::move(run);
        }
    }
}

void History::record(HistoryRun run) {
    if (isEmpty(run)) {
        return;
    }
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QLockFile lock(m_path + ".lock"_L1);
    lock.tryLock(2000);  // without it, at worst an entry of another Forklift is lost
    load();
    const auto known = run.id == 0 ? m_runs.end() : std::ranges::find(m_runs, run.id, &HistoryRun::id);
    if (known == m_runs.end()) {
        m_runs.prepend(std::move(run));
        if (m_runs.size() > MAX_RUNS) {
            m_runs.resize(MAX_RUNS);
        }
    } else {
        join(*known, run);
        if (isEmpty(*known)) {
            m_runs.erase(known);
        }
    }
    save();
    emit changed();
}

void History::clear() {
    if (!m_runs.isEmpty()) {
        m_runs.clear();
        save();
        emit changed();
    }
}

QList<HistoryRun> History::find(const QString& query, const QString& show) const {
    const TextSearch search(query);
    const auto matches = [&search](const HistoryItem& item) {
        const TextSearch::Key key{.name = TextSearch::fold(item.name), .title = TextSearch::fold(item.title), .summary = TextSearch::fold(item.summary), .description = {}};
        return search.rank(key, false) != TextSearch::None;
    };
    QList<HistoryRun> found;
    for (const auto& run : m_runs) {
        if ((show == "failed"_L1 && !run.failed()) || (show == "successful"_L1 && run.failed())) {
            continue;
        }
        if (query.isEmpty() || std::ranges::any_of(run.added, matches) || std::ranges::any_of(run.removed, matches) || std::ranges::any_of(run.updated, matches)
            || std::ranges::any_of(run.missed, matches)) {
            found << run;
        }
    }
    return found;
}

void History::save() const {
    QJsonArray runs;
    for (const auto& run : m_runs) {
        runs << writeRun(run);
    }
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(QJsonObject{{"runs"_L1, runs}}).toJson(QJsonDocument::Compact)) < 0 || !file.commit()) {
        qWarning("cannot save the history: %s", qPrintable(file.errorString()));
    }
}
