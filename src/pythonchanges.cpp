// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonchanges.hpp"
#include "pythonrules.hpp"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

const auto PYTHON = u"/usr/bin/python3"_s;

bool isPipx(const PythonPackage& package) {
    return package.origin == "pipx"_L1;
}
bool isUv(const PythonPackage& package) {
    return package.origin == "uv"_L1;
}
bool isPip(const PythonPackage& package) {
    return !isPipx(package) && !isUv(package) && !package.system;
}
/// For what is somewhere else than the package index or a git server, only the user knows the source.
bool hasSource(const PythonPackage& package) {
    return package.address.isEmpty() || !package.revisionAddress.isEmpty();
}

QString environmentName(const PythonPackage& package) {
    return QFileInfo(package.key).fileName();
}

QStringList inFolderOf(const PythonPackage& package) {
    const QFileInfo environment(package.key);
    return isUv(package) ? QStringList{"UV_TOOL_DIR="_L1 + environment.path()} : QStringList{"PIPX_HOME="_L1 + QFileInfo(environment.path()).path()};
}

/// The package as it is asked for, in the way that both pip and uv understand.
QString requestFor(const PythonPackage& package) {
    if (!package.request.isEmpty()) {
        return package.request;
    }
    const auto name = package.name + (package.extras.isEmpty() ? QString() : u'[' + package.extras.join(u',') + u']');
    return package.revisionAddress.isEmpty() ? name : name + " @ git+"_L1 + package.revisionAddress;
}

QStringList withOthers(const PythonPackage& package) {
    QStringList arguments;
    for (const auto& other : package.with) {
        const auto known    = python::parseRequirement(other);
        const bool commands = known && package.commandsFrom.contains(known->key);
        arguments << (commands ? u"--with-executables-from"_s : u"--with"_s) << other;
    }
    return arguments;
}

QStringList pipInstall(const QString& constraintsFile) {
    return {u"-m"_s, u"pip"_s, u"install"_s, u"--user"_s, u"--break-system-packages"_s, u"--no-input"_s, u"--disable-pip-version-check"_s, u"--constraint"_s, constraintsFile};
}

}  // namespace

namespace python {

QHash<QString, QString> parsePip(const QByteArray& output) {
    QHash<QString, QString> latest;
    for (const auto& entry : QJsonDocument::fromJson(output).array()) {
        latest.insert(normalized(entry.toObject().value("name"_L1).toString()), entry.toObject().value("latest_version"_L1).toString());
    }
    return latest;
}

QHash<QString, QString> parsePipx(const QByteArray& output) {
    QHash<QString, QString> latest;
    for (const auto& entry : QJsonDocument::fromJson(output).object().value("data"_L1).toObject().value("packages"_L1).toArray()) {
        const auto package = entry.toObject();
        if (!package.value("injected"_L1).toBool()) {
            latest.insert(package.value("environment"_L1).toString(), package.value("latest_version"_L1).toString());
        }
    }
    return latest;
}

QHash<QString, QString> parseUv(const QByteArray& output) {
    // "httpie v3.2.2 [latest: 3.2.4]", and its commands on the lines below
    static const QRegularExpression line(u"^(\\S+) v\\S+ .*\\[latest: ([^\\]\\s]+)\\]"_s, QRegularExpression::MultilineOption);
    QHash<QString, QString> latest;
    for (const auto& match : line.globalMatch(QString::fromUtf8(output))) {
        latest.insert(match.captured(1), match.captured(2));
    }
    return latest;
}

bool isUpdatable(const PythonPackage& package, const QString& current) {
    if (package.system || package.status == "stranded"_L1 || package.editable || !hasSource(package)) {
        return false;
    }
    return !isPip(package) || (package.python == current && package.requested);
}

QList<PythonUpdate> updates(const QList<PythonPackage>& packages, const Latest& latest) {
    QList<PythonUpdate> found;
    for (const auto& package : packages) {
        const auto newest = latest.value(package.key);
        const bool git    = !package.commit.isEmpty();
        // the installed version is read again after an update, the newest one is not
        if (newest.isEmpty() || (git ? newest == package.commit : satisfies(package.version, ">="_L1 + newest).value_or(package.version == newest))) {
            continue;
        }
        PythonUpdate update{.key = package.key, .name = package.name, .summary = package.summary, .origin = package.origin, .version = package.version, .latest = git ? QString() : newest, .pin = package.pin, .refusedBy = {}};
        for (const auto& link : package.neededBy) {
            if (!git && link.fits && !satisfies(newest, link.wanted).value_or(true)) {
                update.refusedBy = link;
                break;
            }
        }
        update.safe = !isPip(package) && package.pin.isEmpty();
        found << update;
    }
    return found;
}

QByteArray constraints(const QList<PythonPackage>& packages, const QStringList& changing, const QString& current) {
    QByteArray lines;
    for (const auto& package : packages) {
        if (!isPip(package) || package.python != current) {
            continue;
        }
        QStringList wanted;
        for (const auto& link : package.neededBy) {
            if (link.fits && !link.wanted.isEmpty() && !(changing.contains(link.key) && !link.key.isEmpty())) {
                wanted << link.wanted;
            }
        }
        wanted.removeDuplicates();
        if (!wanted.isEmpty()) {
            lines += (normalized(package.name) + wanted.join(u',') + u'\n').toUtf8();
        }
    }
    return lines;
}

QList<Run> updateRuns(const QList<PythonPackage>& packages, const Latest& latest, const QString& constraintsFile) {
    QList<Run> runs;
    QStringList fromIndex;
    QStringList fromGit;
    for (const auto& package : packages) {
        const auto name = environmentName(package);
        if (isUv(package)) {
            // its own update keeps to the version that was asked for, and says that all is well
            runs << (package.pin.isEmpty()
                    ? Run{u"uv"_s, {u"tool"_s, u"upgrade"_s, name}, inFolderOf(package)}
                    : Run{u"uv"_s, QStringList{u"tool"_s, u"install"_s, requestFor(package) + "@latest"_L1} + withOthers(package) + (package.wantedPython.isEmpty() ? QStringList() : QStringList{u"--python"_s, package.wantedPython}), inFolderOf(package)});
        } else if (isPipx(package)) {
            runs << Run{u"pipx"_s, {u"upgrade"_s, u"--include-injected"_s, name}, inFolderOf(package)};
        } else if (!package.revisionAddress.isEmpty()) {
            fromGit << requestFor(package);
        } else {
            // the exact version: pip would take an older one than is installed to keep to the constraints
            fromIndex << requestFor(package) + "=="_L1 + latest.value(package.key);
        }
    }
    if (!fromIndex.isEmpty()) {
        runs << Run{PYTHON, pipInstall(constraintsFile) + QStringList{u"--upgrade"_s} + fromIndex, {}};
    }
    if (!fromGit.isEmpty()) {
        // what they need first; new commits often come without a new version, and then pip would keep the old ones
        runs << Run{PYTHON, pipInstall(constraintsFile) + QStringList{u"--upgrade"_s} + fromGit, {}};
        runs << Run{PYTHON, pipInstall(constraintsFile) + QStringList{u"--force-reinstall"_s, u"--no-deps"_s} + fromGit, {}};
    }
    return runs;
}

bool canMove(const PythonPackage& package, const QList<PythonPackage>& packages) {
    return isPip(package) && package.requested && package.status != "stranded"_L1 && !package.commands.isEmpty() && hasSource(package)
        && obstacle(package, packages) == Obstacle::None;
}

bool canRepair(const PythonPackage& package, const QList<PythonPackage>& packages) {
    if (package.status != "stranded"_L1 || package.system || obstacle(package, packages) != Obstacle::None) {
        return false;
    }
    if (!isPip(package)) {
        return isPipx(package) || !package.request.isEmpty();
    }
    // only what was asked for: the rest comes along, if it is still needed
    return package.requested && hasSource(package) && std::ranges::none_of(packages, [&package](const PythonPackage& other) {
        return other.status != "stranded"_L1 && normalized(other.name) == normalized(package.name) && !other.system;
    });
}

Fixed fixedReason(const PythonPackage& app) {
    if (app.system) {
        return Fixed::Root;
    }
    if (isPip(app) || app.status != "wanted"_L1 || obstacle(app, {}) == Obstacle::Name) {
        return Fixed::Broken;
    }
    if (isPipx(app)) {
        return Fixed::No;
    }
    return !app.lost.isEmpty() ? Fixed::Command : app.request.isEmpty() || app.tuned ? Fixed::Request : Fixed::No;
}

QList<PythonPackage> Changes::uninstalled() const {
    auto all = remove + move;
    std::ranges::copy_if(repair, std::back_inserter(all), isPip);
    return all;
}

QList<Run> changeRuns(const Changes& changes, const QString& current, const QString& scratch, const QString& constraintsFile) {
    QStringList apps;  // that uv is to have instead of pip
    QStringList libraries;
    for (const auto& package : changes.move) {
        apps << requestFor(package);
    }
    for (const auto& package : changes.repair) {
        if (isPip(package)) {
            (package.commands.isEmpty() ? libraries : apps) << requestFor(package);
        }
    }
    QList<Run> runs;
    for (const auto& app : std::as_const(apps)) {
        // uv keeps what it downloads, so the second time is quick
        runs << Run{u"uv"_s, {u"tool"_s, u"install"_s, app}, {"UV_TOOL_DIR="_L1 + scratch + "/tools"_L1, "UV_TOOL_BIN_DIR="_L1 + scratch + "/bin"_L1}, true};
    }
    if (!libraries.isEmpty()) {
        runs << Run{PYTHON, pipInstall(constraintsFile) + libraries, {}};
    }
    runs << removalRuns(changes.uninstalled(), current);
    for (const auto& app : apps + changes.install) {
        runs << Run{u"uv"_s, {u"tool"_s, u"install"_s, app}, {}};
    }
    for (const auto& package : changes.repair) {
        if (isUv(package)) {
            // not with the Python it was asked for, as that one is gone
            runs << Run{u"uv"_s, QStringList{u"tool"_s, u"install"_s, u"--reinstall"_s, requestFor(package) + package.pin} + withOthers(package), inFolderOf(package)};
        } else if (isPipx(package)) {
            runs << Run{u"pipx"_s, {u"reinstall"_s, environmentName(package)}, inFolderOf(package)};
        }
    }
    for (const auto& [package, add, remove] : changes.environments) {
        if (isUv(package)) {
            // it has no command for this: the app is asked for again, with all that is to be in there. The versions stay.
            auto app = package;
            app.with.removeIf([&remove](const QString& other) {
                const auto known = parseRequirement(other);
                return known && remove.contains(known->key);
            });
            app.with << add;
            runs << Run{u"uv"_s, QStringList{u"tool"_s, u"install"_s, requestFor(app) + app.pin} + withOthers(app) + (app.wantedPython.isEmpty() ? QStringList() : QStringList{u"--python"_s, app.wantedPython}), inFolderOf(app)};
            continue;
        }
        if (!remove.isEmpty()) {
            runs << Run{u"pipx"_s, QStringList{u"uninject"_s, environmentName(package)} + remove, inFolderOf(package)};
        }
        if (!add.isEmpty()) {
            runs << Run{u"pipx"_s, QStringList{u"inject"_s, environmentName(package)} + add, inFolderOf(package)};
        }
    }
    for (const auto& change : changes.projects) {
        runs << projectRuns(change);
    }
    return runs;
}

}  // namespace python
