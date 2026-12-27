// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

/// An app that was added or removed, with what it takes to show it and to install it again:
/// once it is gone, nothing else may know it any more.
struct HistoryItem {
    Q_GADGET
    QML_VALUE_TYPE(historyItem)
    Q_PROPERTY(QString kind MEMBER kind FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString title MEMBER title FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString source MEMBER source FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    /// There is a way to install it again.
    Q_PROPERTY(bool returnable READ returnable FINAL)
    Q_PROPERTY(bool requested MEMBER requested FINAL)

 public:
    QString kind;  ///< "package", "flatpak" or "python"
    QString name;  ///< of the package, or the id of a Flatpak app
    QString title;
    QString summary;
    QString source;     ///< as SourceBadge names it
    QString version;    ///< the one that was installed
    QString page;       ///< "github.com/owner/repo" of a package that came from a project
    QString request;    ///< what to ask uv for; empty for what cannot be installed as an app
    bool requested = true;  ///< asked for, and not only along with something else
    /// The folder a removed Python package was in, which tells it from other copies of it.
    /// Empty for an installed one and for what was recorded before this was kept.
    QString place;
    QString environment;  ///< the app whose environment it was put into or taken out of, by the key of its PythonPackage
    QString kept;  ///< the folders of the copies that stayed, one a line

    /// Whether the Python copy of this name from `origin` in `location` is this one, or what
    /// installing it again made of it.
    [[nodiscard]] bool isCopy(const QString& origin, const QString& location) const;
    [[nodiscard]] bool returnable() const { return kind != QLatin1StringView("python") || !request.isEmpty(); }
    [[nodiscard]] bool same(const HistoryItem& other) const {
        return kind == other.kind && name == other.name && environment == other.environment && (place.isEmpty() || other.place.isEmpty() || place == other.place);
    }
    bool operator==(const HistoryItem&) const = default;
};

/// What applying the queue once changed.
struct HistoryRun {
    Q_GADGET
    QML_VALUE_TYPE(historyRun)
    Q_PROPERTY(qint64 time MEMBER time FINAL)
    Q_PROPERTY(QList<HistoryItem> added MEMBER added FINAL)
    Q_PROPERTY(QList<HistoryItem> removed MEMBER removed FINAL)

 public:
    qint64 time = 0;  ///< seconds since the epoch
    QList<HistoryItem> added;
    QList<HistoryItem> removed;

    bool operator==(const HistoryRun&) const = default;
};

/// Everything Forklift added and removed, kept in one JSON file.
class History : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// The newest first.
    Q_PROPERTY(QList<HistoryRun> runs READ runs NOTIFY changed FINAL)

 public:
    /// Older ones are forgotten.
    static constexpr qsizetype MAX_RUNS = 300;

    explicit History(QString path, QObject* parent = nullptr);

    [[nodiscard]] QList<HistoryRun> runs() const { return m_runs; }

    /// Adds a run, or with `join` adds to the newest one: the queue is applied in steps. A run
    /// that changed nothing is not kept.
    void record(HistoryRun run, bool join = false);
    Q_INVOKABLE void clear();
    /// Whether a search for `query` finds the item.
    Q_INVOKABLE static bool matches(const HistoryItem& item, const QString& query);

 signals:
    void changed();

 private:
    void save() const;

    QString m_path;
    QList<HistoryRun> m_runs;
};
