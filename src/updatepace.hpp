// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDate>
#include <QMap>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>

/// Apps the user wants to update only every few days, for those that get updates all the time.
///
/// Apps are named like tags name them, "pacman:yay", and what came from a project without being
/// a package by the key of its GitUpdate. The days count from the last update, which is not
/// kept here but asked for, so an update made outside of Forklift counts as well.
class UpdatePace : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// Key to number of days, of the apps that have one.
    Q_PROPERTY(QVariantMap days READ days NOTIFY daysChanged FINAL)
    /// Key to the day an update is due, for display. Only of those it is not due for yet.
    Q_PROPERTY(QVariantMap waiting READ waiting NOTIFY waitingChanged FINAL)
    Q_PROPERTY(int maxDays READ maxDays CONSTANT FINAL)

 public:
    /// Seconds since 1970, or 0 when it is not known; an update is due then.
    using LastUpdate = std::function<qint64(const QString& key)>;

    UpdatePace(QSettings& settings, LastUpdate lastUpdate, QObject* parent = nullptr);

    [[nodiscard]] QVariantMap days() const;
    [[nodiscard]] QVariantMap waiting() const;
    [[nodiscard]] static int maxDays() { return 365; }
    [[nodiscard]] bool isWaiting(const QString& key) const { return m_waiting.contains(key); }

    /// 0 takes updates as they come again.
    Q_INVOKABLE void setDays(const QString& key, int days);
    /// Call when something was updated.
    void refresh();

    /// The day from which on an update is due; no valid date when it is at any time.
    [[nodiscard]] static QDate dueDate(const QDate& last, int days, const QDate& today);

 signals:
    void daysChanged();
    void waitingChanged();

 private:
    QSettings& m_settings;
    LastUpdate m_lastUpdate;
    QMap<QString, int> m_days;
    QMap<QString, QDate> m_waiting;
    QTimer m_nextDay;
};
