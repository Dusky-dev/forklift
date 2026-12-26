// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonremoval.hpp"
#include "pythonrules.hpp"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

/// pip only knows the folders of the Python it runs with. This has it look in the folder that
/// is the first argument before all others, but only for what is installed there. Nothing may be
/// imported from it (None stands for a folder without modules): it can hold another pip, or an
/// old uuid.py that hides Python's own. It runs with -s, so that it can't take the user's working
/// copy of pip instead, and with -P to import nothing from the folder it is started in.
/// pip has to take that folder for the user's own: it would look for the commands in /usr/bin
/// otherwise, and try to delete those that pacman's copy of a package has put there.
constexpr auto PIP_ELSEWHERE = "import site, sys; site.USER_SITE = folder = sys.argv.pop(1); sys.path.insert(0, folder); sys.path_importer_cache[folder] = None; from pip._internal.cli.main import main; sys.exit(main())"_L1;

bool hasOwnEnvironment(const PythonPackage& package) {
    return package.origin == "pipx"_L1 || package.origin == "uv"_L1;
}

/// Whether what `link` stands for needs `package` itself, and not just any copy.
bool dependsOn(const PythonLink& link, const PythonPackage& package) {
    return !link.optional && (package.fallback.isEmpty() || !python::satisfies(package.fallback, link.wanted).value_or(true));
}

}  // namespace

namespace python {

PythonRemoval removal(const QList<PythonPackage>& packages, const QStringList& keys) {
    PythonRemoval result;
    const QSet<QString> gone(keys.cbegin(), keys.cend());
    QHash<QString, const PythonPackage*> byKey;
    QSet<QString> goneNames;
    for (const auto& package : packages) {
        byKey.insert(package.key, &package);
        if (gone.contains(package.key)) {
            goneNames.insert(package.name);
        }
    }
    const auto isGone = [&gone](const PythonLink& link) { return !link.key.isEmpty() && gone.contains(link.key); };

    for (const auto& package : packages) {
        if (!gone.contains(package.key)) {
            continue;
        }
        result.size += package.size;
        for (const auto& command : package.commands) {
            // pipx leaves a command alone that pip has put in place of its own
            const bool stays = package.origin == "pipx"_L1 && std::ranges::any_of(packages, [&](const PythonPackage& other) {
                return !hasOwnEnvironment(other) && !other.system && !gone.contains(other.key) && other.commands.contains(command);
            });
            if (!stays) {
                result.commands << command;
            }
        }
        if (package.status == "stranded"_L1) {
            continue;  // nothing that needs it works either
        }
        if (package.fallback.isEmpty()) {
            result.usedBy << package.usedBy;
        }
        bool any = false;
        for (const auto& link : package.neededBy) {
            if (isGone(link) || !dependsOn(link, package)) {
                continue;
            }
            any = true;
            if (!std::ranges::any_of(result.breaks, [&link](const PythonLink& known) { return known.name == link.name && known.key == link.key; })) {
                result.breaks << link;
            }
        }
        if (any) {
            result.alsoBreaks << package.alsoAffected;
        }
    }
    result.usedBy.removeDuplicates();
    result.commands.removeDuplicates();
    result.commands.sort();
    result.alsoBreaks.removeDuplicates();
    result.alsoBreaks.removeIf([&](const QString& name) { return goneNames.contains(name) || std::ranges::contains(result.breaks, name, &PythonLink::name); });
    result.alsoBreaks.sort(Qt::CaseInsensitive);

    // follow what is still wanted, and see what that does not lead to any more
    QSet<QString> reached;
    QList<const PythonPackage*> open;
    for (const auto& package : packages) {
        const bool asked = package.status == "wanted"_L1 || package.status == "unclear"_L1 || !package.usedBy.isEmpty();
        if (!gone.contains(package.key) && (asked || std::ranges::any_of(package.neededBy, &PythonLink::packaged))) {
            reached.insert(package.key);
            open << &package;
        }
    }
    while (!open.isEmpty()) {
        for (const auto& link : open.takeLast()->needs) {
            const auto* next = byKey.value(link.key);
            if (next != nullptr && !gone.contains(link.key) && !reached.contains(link.key)) {
                reached.insert(link.key);
                open << next;
            }
        }
    }
    QList<const PythonPackage*> unused;
    for (const auto& package : packages) {
        const bool useful = package.status == "needed"_L1 || package.status == "optional"_L1;
        if (useful && !gone.contains(package.key) && !reached.contains(package.key) && obstacle(package, packages) == Obstacle::None) {
            unused << &package;
        }
    }
    // a leftover from before may still need one, and would break
    const auto stays = [&](const PythonLink& link) { return !link.optional && !isGone(link) && !std::ranges::contains(unused, link.key, &PythonPackage::key); };
    while (unused.removeIf([&](const PythonPackage* package) { return std::ranges::any_of(package->neededBy, stays); }) > 0) {
    }
    for (const auto* package : std::as_const(unused)) {
        result.leftovers << package->key;
        result.leftoverNames << package->name;
        result.leftoverSize += package->size;
    }
    return result;
}

Obstacle obstacle(const PythonPackage& package, const QList<PythonPackage>& packages, PythonPackage* other) {
    static const QRegularExpression name(u"^[A-Za-z0-9][A-Za-z0-9._-]*$"_s);
    if (package.system) {
        return Obstacle::Root;
    }
    if (!name.match(hasOwnEnvironment(package) ? QFileInfo(package.key).fileName() : package.name).hasMatch()) {
        return Obstacle::Name;
    }
    if (package.origin == "pipx"_L1) {
        return Obstacle::None;  // it only takes what is its own
    }
    const auto has = [&package](const PythonPackage& candidate) {
        // of two copies that pip made for different Pythons, the one that works has the command
        const bool newer = package.status == "stranded"_L1 && candidate.status != "stranded"_L1;
        return candidate.key != package.key && !candidate.system && std::ranges::any_of(candidate.commands, [&](const QString& command) {
            return package.lost.contains(command) || (newer && package.commands.contains(command));
        });
    };
    // one that works is the likelier owner
    auto taken = std::ranges::find_if(packages, [&has](const PythonPackage& candidate) { return candidate.status != "stranded"_L1 && has(candidate); });
    if (taken == packages.end()) {
        taken = std::ranges::find_if(packages, has);
    }
    if (taken == packages.end()) {
        return package.lost.isEmpty() ? Obstacle::None : Obstacle::Command;
    }
    if (other != nullptr) {
        *other = *taken;
    }
    return Obstacle::Command;
}

QList<Run> removalRuns(const QList<PythonPackage>& packages, const QString& current) {
    QMap<QString, QStringList> pipx;  // by the folder of the environments
    QMap<QString, QStringList> uv;
    QMap<QString, QStringList> elsewhere;  // by site-packages
    QStringList here;
    for (const auto& package : packages) {
        const QFileInfo record(package.key);
        if (package.origin == "pipx"_L1) {
            pipx[record.path()] << record.fileName();
        } else if (package.origin == "uv"_L1) {
            uv[record.path()] << record.fileName();
        } else if (package.python == current) {
            here << package.name;
        } else {
            elsewhere[package.location] << package.name;
        }
    }
    // the apps first, as pipx and uv may be among the packages of pip
    QList<Run> runs;
    for (const auto& [folder, names] : uv.asKeyValueRange()) {
        runs << Run{u"uv"_s, QStringList{u"tool"_s, u"uninstall"_s} + names, {"UV_TOOL_DIR="_L1 + folder}};
    }
    for (const auto& [folder, names] : pipx.asKeyValueRange()) {
        for (const auto& name : names) {
            runs << Run{u"pipx"_s, {u"uninstall"_s, name}, {"PIPX_HOME="_L1 + QFileInfo(folder).path()}};
        }
    }
    const auto python    = u"/usr/bin/python3"_s;  // not one of an environment that happens to be active
    const auto uninstall = QStringList{u"uninstall"_s, u"--yes"_s, u"--break-system-packages"_s};
    for (const auto& [folder, names] : elsewhere.asKeyValueRange()) {
        runs << Run{python, QStringList{u"-s"_s, u"-P"_s, u"-c"_s, PIP_ELSEWHERE, folder} + uninstall + names, {}};
    }
    if (!here.isEmpty()) {
        runs << Run{python, QStringList{u"-m"_s, u"pip"_s} + uninstall + here, {}};
    }
    return runs;
}

QString programFor(const Run& run) {
    if (!run.program.startsWith(u'/')) {
        const auto found = QStandardPaths::findExecutable(run.program);
        // a desktop session often has only the folders of the system in its PATH
        return !found.isEmpty() ? found : QStandardPaths::findExecutable(run.program, {QDir::homePath() + "/.local/bin"_L1, QDir::homePath() + "/.cargo/bin"_L1});
    }
    const auto pip = "/lib/python"_L1 + versionAt(run.program) + "/site-packages/pip"_L1;
    return QFileInfo(u"/usr"_s + pip).isDir() || (!run.arguments.contains(u"-s"_s) && QFileInfo(places().user + pip).isDir()) ? run.program : QString();
}

}  // namespace python
