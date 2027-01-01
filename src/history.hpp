// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

/// An app that was added, updated or removed, with what it takes to show it and to install it again:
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
    Q_PROPERTY(QString previous MEMBER previous FINAL)
    /// "1.0 → 1.1" for an update, else the one version that is known.
    Q_PROPERTY(QString change READ change FINAL)
    Q_PROPERTY(QString page MEMBER page FINAL)
    /// What `image://pkgicon` knows its icon by.
    Q_PROPERTY(QString icon READ icon FINAL)
    /// There is a way to install it again.
    Q_PROPERTY(bool returnable READ returnable FINAL)
    Q_PROPERTY(bool requested MEMBER requested FINAL)

 public:
    QString kind;  ///< "package", "flatpak", "python", "appimage", "program" or "clone"
    QString name;  ///< of the package, the id of a Flatpak app or an AppImage, or the path of a program or a clone
    QString title;
    QString summary;
    QString source;     ///< as SourceBadge names it
    QString version;    ///< the one that was installed; for an update the new one
    QString previous;   ///< for an update, the version before it
    QString page;       ///< "github.com/owner/repo" of what came from a project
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
    [[nodiscard]] bool returnable() const {
        return kind == QLatin1StringView("package") || kind == QLatin1StringView("flatpak") || !(kind == QLatin1StringView("python") ? request : page).isEmpty();
    }
    [[nodiscard]] QString icon() const;
    [[nodiscard]] QString change() const;
    [[nodiscard]] bool same(const HistoryItem& other) const {
        return kind == other.kind && name == other.name && environment == other.environment && (place.isEmpty() || other.place.isEmpty() || place == other.place);
    }
    bool operator==(const HistoryItem&) const = default;
};

/// A step of a run that did not work out.
struct HistoryFailure {
    Q_GADGET
    QML_VALUE_TYPE(historyFailure)
    Q_PROPERTY(QString title MEMBER title FINAL)
    Q_PROPERTY(QString reason MEMBER reason FINAL)
    Q_PROPERTY(QString output MEMBER output FINAL)

 public:
    QString title;   ///< what was to be done, such as "Update the system"
    QString reason;  ///< empty when only the output tells
    QString output;  ///< the end of what was printed

    bool operator==(const HistoryFailure&) const = default;
};

/// What applying the queue, or something else that was started at once, did.
struct HistoryRun {
    Q_GADGET
    QML_VALUE_TYPE(historyRun)
    Q_PROPERTY(qint64 time MEMBER time FINAL)
    Q_PROPERTY(QStringList actions MEMBER actions FINAL)
    Q_PROPERTY(QList<HistoryItem> added MEMBER added FINAL)
    Q_PROPERTY(QList<HistoryItem> removed MEMBER removed FINAL)
    Q_PROPERTY(QList<HistoryItem> updated MEMBER updated FINAL)
    Q_PROPERTY(QList<HistoryItem> missed MEMBER missed FINAL)
    Q_PROPERTY(QList<HistoryFailure> failures MEMBER failures FINAL)
    /// Something of it did not work out.
    Q_PROPERTY(bool failed READ failed FINAL)
    /// Something changed.
    Q_PROPERTY(bool effective READ effective FINAL)

 public:
    qint64 time = 0;  ///< seconds since the epoch
    QList<HistoryItem> added;
    QList<HistoryItem> removed;
    QList<HistoryItem> updated = {};
    QList<HistoryItem> missed  = {};  ///< what was asked for and did not happen
    QList<HistoryFailure> failures = {};
    QStringList actions = {};  ///< the steps, for a run of which nothing else is known
    /// What is recorded with the same one becomes one entry: the queue is applied in steps, and
    /// what a step changed is only known some time after it. 0 is always an entry of its own.
    qint64 id = 0;

    [[nodiscard]] static HistoryRun now();
    /// One that only failed.
    [[nodiscard]] static HistoryRun failure(const QString& title, const QString& reason, const QString& output = {});
    [[nodiscard]] bool failed() const { return !failures.isEmpty() || !missed.isEmpty(); }
    [[nodiscard]] bool effective() const { return !added.isEmpty() || !removed.isEmpty() || !updated.isEmpty(); }
    bool operator==(const HistoryRun&) const = default;
};

/// Everything Forklift did with the apps of this computer, kept in one JSON file. Another
/// Forklift may write to it at the same time.
class History : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// The newest first.
    Q_PROPERTY(QList<HistoryRun> runs READ runs NOTIFY changed FINAL)
    Q_PROPERTY(int count READ count NOTIFY changed FINAL)

 public:
    /// Older ones are forgotten.
    static constexpr qsizetype MAX_RUNS = 300;

    explicit History(QString path, QObject* parent = nullptr);

    [[nodiscard]] QList<HistoryRun> runs() const { return m_runs; }
    [[nodiscard]] int count() const { return static_cast<int>(m_runs.size()); }

    /// Adds a run, or adds to the one with the same id. A run without anything in it is not kept.
    void record(HistoryRun run);
    Q_INVOKABLE void clear();
    /// The runs with an item that a search for `query` finds. `show` is "successful", "failed",
    /// which has those that were done in part too, or empty for all.
    Q_INVOKABLE [[nodiscard]] QList<HistoryRun> find(const QString& query, const QString& show) const;

 signals:
    void changed();

 private:
    /// Reads the file, which another Forklift may have added to. Keeps what is known when there is none.
    void load();
    void save() const;

    QString m_path;
    QList<HistoryRun> m_runs;
};
