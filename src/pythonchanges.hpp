// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonenvironments.hpp"
#include "pythonremoval.hpp"

#include <QByteArray>
#include <QHash>

/// A newer version of an installed Python package.
struct PythonUpdate {
    Q_GADGET
    QML_VALUE_TYPE(pythonUpdate)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString origin MEMBER origin FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(QString latest MEMBER latest FINAL)
    Q_PROPERTY(QString pin MEMBER pin FINAL)
    Q_PROPERTY(PythonLink refusedBy MEMBER refusedBy FINAL)
    Q_PROPERTY(bool safe MEMBER safe FINAL)

 public:
    QString key;  ///< of the PythonPackage
    QString name;
    QString summary;
    QString origin;
    QString version;
    QString latest;        ///< empty for newer source code from git
    QString pin;           ///< the versions the user asked for, which this one is not among
    PythonLink refusedBy;  ///< the first package that does not accept this version
    bool safe = false;     ///< nothing else can break on it, and the user did not ask for another version

    bool operator==(const PythonUpdate&) const = default;
};

namespace python {

/// What the check found: the newest version by the key of the package, or a commit for one from git.
using Latest = QHash<QString, QString>;

/// The newest versions in what `pip list --outdated --format json` prints, by normalized name.
QHash<QString, QString> parsePip(const QByteArray& output);
/// The same for `pipx list --outdated --json`, by the name of the environment.
QHash<QString, QString> parsePipx(const QByteArray& output);
/// The same for `uv tool list --outdated`.
QHash<QString, QString> parseUv(const QByteArray& output);

/// Whether updates of a package are offered. Those that only came along with others are left
/// to pip, which updates them when that is asked for.
bool isUpdatable(const PythonPackage& package, const QString& current);

/// The updates in `latest` that are not installed yet.
QList<PythonUpdate> updates(const QList<PythonPackage>& packages, const Latest& latest);

/// What pip must keep to while it changes the packages `changing`, so that the others still
/// work: the content of a constraints file.
QByteArray constraints(const QList<PythonPackage>& packages, const QStringList& changing, const QString& current);

/// The commands that update `packages` to the versions in `latest`. `constraintsFile` is the
/// path of a file with constraints().
QList<Run> updateRuns(const QList<PythonPackage>& packages, const Latest& latest, const QString& constraintsFile);

/// Whether an app that pip installed can be installed by uv instead.
bool canMove(const PythonPackage& package, const QList<PythonPackage>& packages);
/// Whether a package that lost its Python can be installed again for the current one.
bool canRepair(const PythonPackage& package, const QList<PythonPackage>& packages);

/// Whether packages can be put into the environment of an app, and taken out again.
enum class Fixed : std::uint8_t {
    No,
    Root,     ///< it is in a folder of the system
    Broken,   ///< it does not work, or has no environment of its own
    Command,  ///< another program has taken over one of its commands, which uv would write over
    Request,  ///< uv has to be asked for the app anew, and how it was asked for is not known in full
};
Fixed fixedReason(const PythonPackage& app);

/// What to put into the environment of an app and what to take out.
struct EnvironmentChange {
    PythonPackage app;
    QStringList add;     ///< as uv and pipx take them: "rich" or "black[d]"
    QStringList remove;  ///< normalized names
};

/// What the queue asks for.
struct Changes {
    QList<PythonPackage> remove;
    QList<PythonPackage> move;
    QList<PythonPackage> repair;
    QList<EnvironmentChange> environments;
    QList<ProjectChange> projects;
    QStringList install;  ///< new apps, as uv takes them: "black" or "black[d]"

    /// Those that pip, pipx or uv uninstall.
    [[nodiscard]] QList<PythonPackage> uninstalled() const;
};

/// The commands for that. What replaces an app is tried in the empty folder `scratch` before
/// anything is removed.
QList<Run> changeRuns(const Changes& changes, const QString& current, const QString& scratch, const QString& constraintsFile);

}  // namespace python
