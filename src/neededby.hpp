// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>

/// A record of what needed each dependency. pacman forgets that with the package that
/// needed it, which is when the dependency turns into an orphan nobody can place.
///
/// Every load of the package database adds what it shows, so a package that was installed
/// and removed again between two of them is never seen.
class NeededBy {
 public:
    /// An installed package that depends on another one.
    struct Needer {
        QString name;
        bool optional{};
    };
    /// What needs each installed dependency now. Every installed dependency has an entry,
    /// an empty one when nothing needs it: that tells dependencies from requested packages.
    using Needs = QHash<QString, QList<Needer>>;

    /// A list this long says "system library", and a longer one says no more.
    static constexpr qsizetype MAX_NAMES = 20;

    /// When each package that is not installed now was removed, in seconds since the epoch.
    using Removals = QHash<QString, qint64>;

    /// The removals a pacman log holds, the last one of each package.
    [[nodiscard]] static Removals removalsIn(const QString& logPath);

    explicit NeededBy(QString path);

    /// Adds what needs each dependency now to the file, and forgets the packages that are
    /// no longer installed as dependencies.
    void record(const Needs& needs, const Removals& removals = {});

    /// What needed `package` before and no longer does: the removed ones first, in the order
    /// they were removed.
    [[nodiscard]] QStringList former(const QString& package) const;

    /// When `package` was removed, 0 when it is installed or the log does not say.
    [[nodiscard]] qint64 removedAt(const QString& package) const { return m_removals.value(package); }

 private:
    QString m_path;
    QHash<QString, QStringList> m_seen;     ///< dependency to everything seen needing it
    QHash<QString, QSet<QString>> m_now;    ///< dependency to what needs it now
    Removals m_removals;
};
