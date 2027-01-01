// SPDX-License-Identifier: GPL-3.0-or-later
#include "updatepace.hpp"

#include <QDateTime>
#include <QLocale>
#include <QStringList>

#include <algorithm>
#include <chrono>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

/// A list of "7 pacman:yay".
constexpr auto SETTING = "updates/everyDays"_L1;

}  // namespace

UpdatePace::UpdatePace(QSettings& settings, LastUpdate lastUpdate, QObject* parent)
  : QObject(parent), m_settings(settings), m_lastUpdate(std::move(lastUpdate)) {
    for (const auto& entry : m_settings.value(SETTING).toStringList()) {
        const auto space = entry.indexOf(u' ');
        const int days   = entry.left(space).toInt();
        if (space > 0 && days > 0) {
            m_days.insert(entry.sliced(space + 1), std::min(days, maxDays()));
        }
    }
    // the app may stay open past midnight
    m_nextDay.setInterval(std::chrono::minutes(10));
    connect(&m_nextDay, &QTimer::timeout, this, &UpdatePace::refresh);
    m_nextDay.start();
}

QVariantMap UpdatePace::days() const {
    QVariantMap result;
    for (const auto& [key, days] : m_days.asKeyValueRange()) {
        result.insert(key, days);
    }
    return result;
}

QVariantMap UpdatePace::waiting() const {
    QVariantMap result;
    for (const auto& [key, due] : m_waiting.asKeyValueRange()) {
        result.insert(key, QLocale().toString(due, u"d MMMM"_s));
    }
    return result;
}

void UpdatePace::setDays(const QString& key, int days) {
    days = std::clamp(days, 0, maxDays());
    if (key.isEmpty() || days == m_days.value(key)) {
        return;
    }
    if (days == 0) {
        m_days.remove(key);
    } else {
        m_days.insert(key, days);
    }
    QStringList entries;
    for (const auto& [app, every] : m_days.asKeyValueRange()) {
        entries << QString::number(every) + u' ' + app;
    }
    m_settings.setValue(SETTING, entries);
    emit daysChanged();
    refresh();
}

void UpdatePace::refresh() {
    const auto today = QDate::currentDate();
    QMap<QString, QDate> waiting;
    for (const auto& [key, days] : m_days.asKeyValueRange()) {
        const auto last = m_lastUpdate(key);
        if (last <= 0) {
            continue;
        }
        if (const auto due = dueDate(QDateTime::fromSecsSinceEpoch(last).date(), days, today); due.isValid()) {
            waiting.insert(key, due);
        }
    }
    if (waiting != m_waiting) {
        m_waiting = std::move(waiting);
        emit waitingChanged();
    }
}

QDate UpdatePace::dueDate(const QDate& last, int days, const QDate& today) {
    // a date in the future comes from a clock that was wrong
    if (!last.isValid() || days <= 0 || last > today) {
        return {};
    }
    const auto due = last.addDays(days);
    return due > today ? due : QDate();
}
