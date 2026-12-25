// SPDX-License-Identifier: GPL-3.0-or-later
#include "neededby.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>
#include <limits>
#include <utility>

namespace {

/// The requested packages above `package`: an app is what people remember, not the
/// library in between. Optional dependencies are not followed further up.
QStringList requestedAbove(const QString& package, const NeededBy::Needs& needs) {
    QStringList found;
    QSet<QString> visited{package};
    QStringList queue;
    const auto visit = [&](const QString& name) {
        if (!visited.contains(name)) {
            visited.insert(name);
            (needs.contains(name) ? queue : found).append(name);
        }
    };
    for (const auto& needer : needs.value(package)) {
        visit(needer.name);
    }
    for (qsizetype i = 0; i < queue.size(); ++i) {
        for (const auto& needer : needs.value(queue.at(i))) {
            if (!needer.optional) {
                visit(needer.name);
            }
        }
    }
    found.sort();
    return found;
}

}  // namespace

NeededBy::NeededBy(QString path) : m_path(std::move(path)) {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const auto packages = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = packages.begin(); it != packages.end(); ++it) {
        QStringList names;
        for (const auto& name : it.value().toArray()) {
            names.append(name.toString());
        }
        m_seen.insert(it.key(), names);
    }
}

NeededBy::Removals NeededBy::removalsIn(const QString& logPath) {
    Removals removals;
    QFile file(logPath);
    if (!file.open(QIODevice::ReadOnly)) {
        return removals;
    }
    // "[2026-12-25T22:00:00+0100] [ALPM] removed name (1.0-1)"
    constexpr QByteArrayView MARK = "] [ALPM] removed ";
    while (!file.atEnd()) {
        const auto line = file.readLine();
        const auto mark = line.indexOf(MARK);
        if (mark < 1 || line.front() != '[') {
            continue;
        }
        const auto name = line.sliced(mark + MARK.size());
        const auto end  = name.indexOf(' ');
        const auto time = QDateTime::fromString(QString::fromLatin1(line.sliced(1, mark - 1)), Qt::ISODate);
        if (end > 0 && time.isValid()) {
            removals.insert(QString::fromUtf8(name.first(end)), time.toSecsSinceEpoch());
        }
    }
    return removals;
}

void NeededBy::record(const Needs& needs, const Removals& removals) {
    m_removals = removals;
    QHash<QString, QStringList> seen;
    m_now.clear();
    for (const auto& [package, needers] : needs.asKeyValueRange()) {
        QStringList names = requestedAbove(package, needs);
        auto& now         = m_now[package];
        for (const auto& needer : needers) {
            now.insert(needer.name);
            names.append(needer.name);
        }
        for (const auto& name : std::as_const(names)) {
            now.insert(name);
        }
        // in the order first seen, so that the oldest is the first to go from a long list
        names = m_seen.value(package) + names;
        names.removeDuplicates();
        names.remove(0, std::max(names.size() - MAX_NAMES, qsizetype{0}));
        if (!names.isEmpty()) {
            seen.insert(package, names);
        }
    }
    if (seen == m_seen) {
        return;
    }
    m_seen = std::move(seen);

    QJsonObject packages;
    for (const auto& [package, names] : std::as_const(m_seen).asKeyValueRange()) {
        packages.insert(package, QJsonArray::fromStringList(names));
    }
    // a record that cannot be saved only means less to show next time
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(packages).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

QStringList NeededBy::former(const QString& package) const {
    QStringList names = m_seen.value(package);
    const auto now    = m_now.value(package);
    names.removeIf([&](const QString& name) { return now.contains(name); });
    // those still installed only dropped the dependency, and go last
    std::ranges::stable_sort(names, {}, [this](const QString& name) { return m_removals.value(name, std::numeric_limits<qint64>::max()); });
    return names;
}
