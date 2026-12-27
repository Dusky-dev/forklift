// SPDX-License-Identifier: GPL-3.0-or-later
#include "history.hpp"
#include "textsearch.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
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

bool contains(const QList<HistoryItem>& items, const HistoryItem& item) {
    return std::ranges::any_of(items, [&item](const HistoryItem& other) { return other.same(item); });
}

}  // namespace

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

History::History(QString path, QObject* parent) : QObject(parent), m_path(std::move(path)) {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    for (const auto& entry : QJsonDocument::fromJson(file.readAll()).object().value("runs"_L1).toArray()) {
        const auto object = entry.toObject();
        const HistoryRun run{.time = object.value("time"_L1).toInteger(), .added = readItems(object.value("added"_L1)), .removed = readItems(object.value("removed"_L1))};
        if (!run.added.isEmpty() || !run.removed.isEmpty()) {
            m_runs << run;
        }
    }
}

void History::record(HistoryRun run, bool join) {
    if (run.added.isEmpty() && run.removed.isEmpty()) {
        return;
    }
    if (join && !m_runs.isEmpty()) {
        auto& last = m_runs.first();
        // what one step removed and the next one added again was not removed
        for (const auto& item : std::as_const(run.added)) {
            if (last.removed.removeIf([&item](const HistoryItem& other) { return other.same(item); }) == 0) {
                last.added << item;
            }
        }
        for (const auto& item : std::as_const(run.removed)) {
            if (last.added.removeIf([&item](const HistoryItem& other) { return other.same(item); }) == 0 && !contains(last.removed, item)) {
                last.removed << item;
            }
        }
        if (last.added.isEmpty() && last.removed.isEmpty()) {
            m_runs.removeFirst();
        }
    } else {
        m_runs.prepend(std::move(run));
        if (m_runs.size() > MAX_RUNS) {
            m_runs.resize(MAX_RUNS);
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

bool History::matches(const HistoryItem& item, const QString& query) {
    const TextSearch::Key key{.name = TextSearch::fold(item.name), .title = TextSearch::fold(item.title), .summary = TextSearch::fold(item.summary), .description = {}};
    return TextSearch(query).rank(key, false) != TextSearch::None;
}

void History::save() const {
    QJsonArray runs;
    for (const auto& run : m_runs) {
        runs << QJsonObject{{"time"_L1, run.time}, {"added"_L1, writeItems(run.added)}, {"removed"_L1, writeItems(run.removed)}};
    }
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(QJsonObject{{"runs"_L1, runs}}).toJson(QJsonDocument::Compact)) < 0 || !file.commit()) {
        qWarning("cannot save the history: %s", qPrintable(file.errorString()));
    }
}
