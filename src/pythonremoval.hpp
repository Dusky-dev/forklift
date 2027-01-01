// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonpackages.hpp"

#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <memory>

/// What removing some Python packages does to the others.
struct PythonRemoval {
    Q_GADGET
    QML_VALUE_TYPE(pythonRemoval)
    Q_PROPERTY(QList<PythonLink> breaks MEMBER breaks FINAL)
    Q_PROPERTY(QStringList alsoBreaks MEMBER alsoBreaks FINAL)
    Q_PROPERTY(QStringList commands MEMBER commands FINAL)
    Q_PROPERTY(QStringList usedBy MEMBER usedBy FINAL)
    Q_PROPERTY(QStringList leftovers MEMBER leftovers FINAL)
    Q_PROPERTY(QStringList leftoverNames MEMBER leftoverNames FINAL)
    Q_PROPERTY(qint64 leftoverSize MEMBER leftoverSize FINAL)
    Q_PROPERTY(qint64 size MEMBER size FINAL)

 public:
    QList<PythonLink> breaks;   ///< what stays and needs one of them
    QStringList alsoBreaks;     ///< what needs one of `breaks`, by name
    QStringList commands;       ///< that are gone afterwards
    QStringList usedBy;         ///< files of the user's own code that can't import one of them any more
    QStringList leftovers;      ///< keys of what nothing needs any more afterwards
    QStringList leftoverNames;
    qint64 leftoverSize = 0;
    qint64 size         = 0;    ///< what is freed, without the leftovers

    bool operator==(const PythonRemoval&) const = default;
};

namespace python {

/// Works out what removing the packages `keys` of `packages` does. What pacman's copy can
/// stand in for does not break.
PythonRemoval removal(const QList<PythonPackage>& packages, const QStringList& keys);

/// Why a package cannot be removed from here.
enum class Obstacle : std::uint8_t {
    None,
    Root,     ///< it is in a folder of the system
    Command,  ///< another copy has taken over one of its commands, which pip and uv would delete
    Name,     ///< its record has a name that is none
};

/// `other` gets the package that has the command, if it is one of `packages`.
Obstacle obstacle(const PythonPackage& package, const QList<PythonPackage>& packages, PythonPackage* other = nullptr);

/// Something that was left out so that the rest could be installed.
struct Skipped {
    QString environment;  ///< its folder
    QString id;           ///< normalized name
    QString name;
    QString version;  ///< the one that was wanted; empty for any
    QString reason;

    bool operator==(const Skipped&) const = default;
};

/// A command that is changed and run again when it fails.
class Attempts {
 public:
    Attempts()                           = default;
    Attempts(const Attempts&)            = delete;
    Attempts& operator=(const Attempts&) = delete;
    virtual ~Attempts()                  = default;

    /// Before the first run. Whether there is anything to run.
    virtual bool begin() = 0;
    /// What to run the program with now.
    [[nodiscard]] virtual QStringList arguments() const = 0;
    /// Whether that only looks for what is in the way, and changes nothing.
    [[nodiscard]] virtual bool looking() const = 0;
    /// Takes in how the last run ended. Whether there is another one to do.
    virtual bool next(bool success, const QString& output) = 0;
    /// Whether anything was installed in the end.
    [[nodiscard]] virtual bool succeeded() const = 0;
    /// Whether it ended because all of it was skipped.
    [[nodiscard]] virtual bool nothingLeft() const = 0;
    [[nodiscard]] virtual QList<Skipped> skipped() const = 0;
};

/// One command to run.
struct Run {
    QString program;  ///< "uv" and "pipx" have to be looked up; Python has its full path
    QStringList arguments;
    QStringList environment;  ///< NAME=value
    bool trial = false;       ///< changes nothing, only finds out whether something works
    std::shared_ptr<Attempts> attempts = {};  ///< for one that can go on without some of what it was asked for

    bool operator==(const Run&) const = default;
};

/// The commands that remove `packages`, none of which may have an obstacle. `current` is the
/// version of the Python that pip runs with, such as "3.14".
QList<Run> removalRuns(const QList<PythonPackage>& packages, const QString& current);

/// Where the program of `run` is; empty when it, or the pip it needs, is not installed.
QString programFor(const Run& run);

}  // namespace python
