// SPDX-License-Identifier: GPL-3.0-or-later
#include "transaction.hpp"
#include "aurbuild.hpp"
#include "filescan.hpp"
#include "sandbox.hpp"
#include "helper/shared.hpp"
#include "pi/alpm.hpp"
#include "qt_utils.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>

#include <csignal>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

constexpr std::array HELPER_KINDS{Transaction::Install, Transaction::Remove, Transaction::Upgrade, Transaction::RateMirrors,
    Transaction::RefreshFiles, Transaction::MarkExplicit, Transaction::MarkDependency, Transaction::InstallFile,
    Transaction::RemoveFile, Transaction::Apply, Transaction::InstallNeeded};
/// Nothing is installed or removed, so there is no plan to work out.
constexpr std::array MARK_KINDS{Transaction::MarkExplicit, Transaction::MarkDependency};
constexpr std::array FLATPAK_KINDS{Transaction::FlatpakInstall, Transaction::FlatpakRemove, Transaction::FlatpakUpdate, Transaction::FlatpakSetup,
    Transaction::FlatpakApply};

/// What the helper is asked to do. No default: a new kind has to be named here.
QString helperVerb(Transaction::Kind kind) {
    switch (kind) {
    case Transaction::Install:
    case Transaction::InstallNeeded: return u"install"_s;
    case Transaction::Remove: return u"remove"_s;
    case Transaction::Upgrade: return u"upgrade"_s;
    case Transaction::RateMirrors: return u"rate-mirrors"_s;
    case Transaction::RefreshFiles: return u"refresh-files"_s;
    case Transaction::MarkExplicit: return u"mark-explicit"_s;
    case Transaction::MarkDependency: return u"mark-dependencies"_s;
    case Transaction::InstallFile: return u"install-file"_s;
    case Transaction::RemoveFile: return u"remove-file"_s;
    case Transaction::Apply:  // two of the above
    case Transaction::AurInstall:
    case Transaction::BuildSource:
    case Transaction::FlatpakInstall:
    case Transaction::FlatpakRemove:
    case Transaction::FlatpakUpdate:
    case Transaction::FlatpakSetup:
    case Transaction::FlatpakApply:
    case Transaction::PythonRemove:
    case Transaction::PythonUpdate:
    case Transaction::PythonApply: break;
    }
    return {};
}

/// pacman redraws progress bars after '\r': only the last drawing of a line counts.
QStringView latest(QStringView line) {
    while (line.endsWith(u'\r')) {
        line.chop(1);
    }
    return line.sliced(line.lastIndexOf(u'\r') + 1);
}

}  // namespace

QString Transaction::helperPath() {
    if (auto path = qEnvironmentVariable("FORKLIFT_HELPER"); !path.isEmpty()) {
        return path;
    }
    // an uninstalled build runs its own helper, behind polkit's generic prompt
    const auto installed = u"" PI_HELPER_PATH ""_s;
    return QFileInfo::exists(installed) ? installed : QCoreApplication::applicationDirPath() + u"/forklift-helper"_s;
}

QString Transaction::makepkgPath() {
    const auto installed = QStringLiteral(PI_SCAN_PATH);
    return QFileInfo::exists(installed) ? installed : QCoreApplication::applicationDirPath() + u"/forklift-scan"_s;
}

Transaction::Transaction(QObject* parent) : QObject(parent) {}

Transaction::~Transaction() {
    if (m_process && m_state == Running) {
        // ~QProcess would SIGKILL it and wait: let it go and finish on its own
        m_process->setParent(nullptr);
    }
}

void Transaction::setInTerminal() {
    m_inTerminal = true;
    m_sudo       = !QStandardPaths::findExecutable(u"sudo"_s).isEmpty();
}

bool Transaction::isFlatpak() const {
    return std::ranges::contains(FLATPAK_KINDS, m_kind);
}

QString Transaction::title() const {
    const auto target = m_targets.value(0);
    const int count   = static_cast<int>(m_targets.size());
    switch (m_kind) {
    case Install:
        return count > 1 ? tr("Install %n package(s)", "", count)
                         : tr("Install %1").arg(target);
    case InstallFile:
    case FlatpakInstall: return tr("Install %1").arg(target);
    case InstallNeeded: return tr("Install what the build needs");
    case BuildSource: return tr("Build %1").arg(target);
    case Remove:
    case PythonRemove:
        return count > 1 ? tr("Remove %n package(s)", "", count)
                         : tr("Remove %1").arg(target);
    case RemoveFile:
    case FlatpakRemove: return tr("Remove %1").arg(target);
    case Upgrade: return m_targets.isEmpty() ? tr("Update the system") : tr("Update the selected packages");
    case FlatpakUpdate: return tr("Update Flatpak apps");
    case FlatpakSetup: return tr("Add Flathub");
    case FlatpakApply: return tr("Apply the pending Flatpak changes");
    case PythonUpdate: return tr("Update Python packages");
    case PythonApply: return tr("Apply the pending Python changes");
    case RateMirrors: return tr("Rank the mirrors");
    case RefreshFiles: return tr("Download file lists");
    case Apply: return tr("Apply the pending changes");
    case MarkExplicit: return tr("Mark %1 as explicitly installed").arg(target);
    case MarkDependency: return tr("Mark %1 as a dependency").arg(target);
    default:
        return count > 1 ? tr("Build %n package(s) from the AUR", "", count)
                         : tr("Build %1 from the AUR").arg(target);
    }
}

QString Transaction::summary() const {
    switch (m_kind) {
    case FlatpakInstall:
        return tr("Flatpak will download the app and the runtime it needs, and install them for all users. It asks for permission itself if that is required.");
    case FlatpakRemove:
        return tr("The app will be removed, and with it the runtimes that no other app needs. Its data in your home directory is kept.");
    case FlatpakUpdate:
        return m_targets.isEmpty() ? tr("Every installed Flatpak app and runtime will be updated.")
                                   : tr("These will be updated, with what they need: %1.").arg(m_targets.join(", "_L1));
    case FlatpakSetup: return tr("Flathub will be added as an app source for all users.");
    case FlatpakApply: {
        QStringList lines;
        if (!m_targets.isEmpty()) {
            lines << tr("Install: %1.").arg(m_targets.join(", "_L1));
        }
        if (!m_removals.isEmpty()) {
            lines << tr("Remove: %1. Runtimes that no other app needs go with them, and app data in your home directory is kept.").arg(m_removals.join(", "_L1));
        }
        lines << tr("Flatpak asks for permission itself if that is required.");
        return lines.join("\n\n"_L1);
    }
    case Upgrade:
        return m_targets.isEmpty()
            ? tr("The package databases will be refreshed and every available update installed.")
            : tr("The package databases will be refreshed and every available update installed, except for: %1.").arg(m_targets.join(", "_L1));
    case RateMirrors:
        return tr("The download speed of the Arch and CachyOS mirrors will be measured and the mirror lists rewritten to prefer the fast ones. This takes a minute or two; a copy of the current lists is kept until the next ranking.");
    case RefreshFiles:
        return tr("The lists of files in every repository package will be downloaded, a few tens of megabytes. No package is installed or changed.");
    case MarkExplicit:
        return tr("%1 will be marked as explicitly installed. It then stays when the packages that need it are removed, and is never listed as an orphan.").arg(m_targets.join(", "_L1));
    case AurInstall:
        return m_targets.size() > 1
            ? tr("paru will download the sources, build %1 in a sandbox without access to your home folder or your programs, and then ask for permission to install them. This can take a while.").arg(m_targets.join(", "_L1))
            : tr("paru will download the sources, build the package in a sandbox without access to your home folder or your programs, and then ask for permission to install it. This can take a while.");
    case PythonRemove:
    case PythonUpdate:
    case PythonApply:
    case MarkDependency: return m_consequences;
    case Remove: return tr("%n package(s) will be removed:", "", planCount());
    case InstallNeeded:
        return tr("%n package(s) will be installed from the repositories (%1 to download) and marked as dependencies, so that you can remove them as orphans when nothing needs them:", "", planCount())
            .arg(qt_utils::format_size(m_downloadSize));
    case BuildSource:
        return tr("The source code will be downloaded and built in a sandbox without access to your home folder or your programs. It does have network access. Nothing is installed yet: you see the finished package first. This can take a while.");
    case InstallFile: {
        auto text = planCount() > 1
            ? tr("%1 will be installed from the file you reviewed, and %n package(s) it needs from the repositories (%2 to download):", "", planCount() - 1)
                  .arg(m_targets.value(0), qt_utils::format_size(m_downloadSize))
            : tr("%1 will be installed from the file you reviewed:").arg(m_targets.value(0));
        if (!m_strays.isEmpty()) {
            text.prepend(tr("These files without a package are replaced or deleted, and cannot be brought back: %1").arg(m_strays.join(", "_L1)) + "\n\n"_L1);
        }
        return text;
    }
    case RemoveFile: return tr("The file will be deleted. This cannot be undone.");
    case Apply: {
        const auto removing = std::ranges::count_if(m_plan, &PlanEntry::removing);
        return tr("Packages to install: %1 (%2 to download). Packages to remove: %3.")
            .arg(m_plan.size() - removing).arg(qt_utils::format_size(m_downloadSize)).arg(removing);
    }
    default:
        return tr("%n package(s) will be installed (%1 to download):", "", planCount() - static_cast<int>(m_replacements.size()))
            .arg(qt_utils::format_size(m_downloadSize));
    }
}

QString Transaction::confirmLabel() const {
    if (m_kind == Apply) {
        return tr("Apply");
    }
    if (!m_replacements.isEmpty()) {
        return m_kind == Upgrade ? tr("Replace and update") : tr("Replace and install");
    }
    switch (m_kind) {
    case Remove:
    case RemoveFile:
    case PythonRemove:
    case FlatpakRemove: return tr("Remove");
    case Upgrade:
    case PythonUpdate:
    case FlatpakUpdate: return tr("Update");
    case FlatpakSetup: return tr("Add");
    case PythonApply:
    case FlatpakApply: return tr("Apply");
    case RateMirrors: return tr("Rank");
    case RefreshFiles: return tr("Download");
    case MarkExplicit:
    case MarkDependency: return tr("Mark");
    case BuildSource: return tr("Build");
    default: return tr("Install");
    }
}

bool Transaction::usesHelper() const {
    return std::ranges::contains(HELPER_KINDS, m_kind);
}

void Transaction::setState(State state) {
    if (state == Running) {
        // a closed window must not end the process while pacman runs
        m_quitOnLastWindowClosed = QGuiApplication::quitOnLastWindowClosed();
        QGuiApplication::setQuitOnLastWindowClosed(false);
    } else if (m_state == Running) {
        QGuiApplication::setQuitOnLastWindowClosed(m_quitOnLastWindowClosed);
    }
    m_state = state;
    emit stateChanged();
}

void Transaction::appendLog(const QString& text) {
    m_partial += text;
    QStringList lines;
    qsizetype start = 0;
    for (qsizetype end = 0; (end = m_partial.indexOf(u'\n', start)) >= 0; start = end + 1) {
        const auto line = latest(QStringView(m_partial).sliced(start, end - start));
        // the helper's word that pkexec let it through, not output to show
        if (line.startsWith(QLatin1StringView(helper::kStarted))) {
            m_helperStarted = true;
            continue;
        }
        lines << line.toString();
    }
    // keep a trailing '\r': whatever comes next redraws the line
    const auto rest = QStringView(m_partial).sliced(start);
    const auto cr   = rest.size() > 1 ? rest.lastIndexOf(u'\r', rest.size() - 2) : -1;
    m_partial       = rest.sliced(cr + 1).toString();

    if (!lines.isEmpty()) {
        const auto row    = m_log.rowCount();
        qsizetype dropped = 0;
        m_log.insertRows(row, static_cast<int>(lines.size()));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            m_log.setData(m_log.index(static_cast<int>(row + i)), lines.at(i));
        }
        if (const auto excess = m_log.rowCount() - MAX_LOG_LINES; excess > 0) {
            for (int i = 0; i < excess; ++i) {
                dropped += m_log.index(i).data().toString().size() + 1;
            }
            m_log.removeRows(0, static_cast<int>(excess));
        }
        emit logChanged(lines.join(u'\n'), static_cast<int>(dropped));
    }
    auto last = latest(m_partial).trimmed();
    for (auto it = lines.crbegin(); last.isEmpty() && it != lines.crend(); ++it) {
        last = QStringView(*it).trimmed();
    }
    if (!last.isEmpty() && last != m_lastLine) {
        m_lastLine = last.toString();
        emit lastLineChanged();
    }
}

void Transaction::prepare(Kind kind, const QStringList& targets, const QList<Addon>& companions) {
    // AUR packages are only built from reviewed checkouts, see prepareAur()
    // a dependency mark has to say what needs the package, see prepareDependency()
    if (m_state != Idle || !std::ranges::contains(HELPER_KINDS, kind) || kind == InstallFile || kind == RemoveFile || kind == Apply
        || kind == MarkDependency) {
        return;
    }
    m_program = elevator();
    m_args    = {helperPath(), helperVerb(kind)};
    if (std::ranges::contains(MARK_KINDS, kind)) {
        m_args << targets;
    }
    m_workingDirectory = u"/"_s;
    m_companions       = companions;
    begin(kind, targets);
}

void Transaction::prepareDependency(const QString& name, const QStringList& requiredBy, const QStringList& optionalFor) {
    if (m_state != Idle || (requiredBy.isEmpty() && optionalFor.isEmpty())) {
        return;
    }
    // thousands of packages need the likes of glibc
    const auto listed = [](const QStringList& names) {
        constexpr qsizetype LIMIT = 20;
        const auto text = names.first(std::min(LIMIT, names.size())).join(", "_L1);
        return names.size() > LIMIT ? tr("%1 and %n more", "", static_cast<int>(names.size() - LIMIT)).arg(text) : text;
    };
    QStringList lines;
    if (!requiredBy.isEmpty()) {
        lines << tr("%1 is needed by: %2.").arg(name, listed(requiredBy));
    }
    if (!optionalFor.isEmpty()) {
        lines << tr("%1 is an optional dependency of: %2.").arg(name, listed(optionalFor));
    }
    lines << tr("It will be marked as installed for them. Once none of them is installed, it is listed as an orphan and can be removed.");
    m_consequences     = lines.join("\n\n"_L1);
    m_program          = elevator();
    m_args             = {helperPath(), helperVerb(MarkDependency), name};
    m_workingDirectory = u"/"_s;
    m_companions.clear();
    begin(MarkDependency, {name});
}

void Transaction::prepareChanges(const QStringList& install, const QStringList& remove, const QList<Addon>& companions) {
    if (m_state != Idle || install.isEmpty() || remove.isEmpty()) {
        return;
    }
    m_program          = elevator();
    m_args             = {helperPath()};
    m_workingDirectory = u"/"_s;
    m_companions       = companions;
    begin(Apply, install, remove);
}

void Transaction::prepareAur(const QStringList& names, const QStringList& directories, const QString& workingDirectory, const QString& buildFolder, bool scan) {
    if (m_state != Idle || names.isEmpty() || directories.isEmpty()) {
        return;
    }
    // paru builds the checkouts that were reviewed in our own UI and nothing else: with
    // an AUR address that cannot be reached it stops when a dependency would have to
    // come from the AUR, instead of downloading and building a recipe nobody looked at.
    // Its install steps go through our helper, under one polkit action that remembers
    // the authentication, so the password is asked for once and not once per step.
    m_program = u"paru"_s;
    // What the user set up for a chroot or a repository of their own would go past the sandbox.
    m_args    = QStringList{u"-B"_s, u"-i"_s, u"--noconfirm"_s, u"--nosudoloop"_s, u"--nochroot"_s, u"--nolocalrepo"_s,
                   u"--makepkg"_s, makepkgPath(), u"--sudo"_s, elevator(),
                   u"--sudoflags"_s, helperPath(), u"--mode=pkgbuilds"_s,
                   u"--aururl"_s, u"http://127.0.0.1:1"_s, u"--aurrpcurl"_s, u"http://127.0.0.1:1/rpc"_s}
        + directories;
    m_workingDirectory = workingDirectory;
    // another run than the one before, so nothing that was built then counts
    m_environment = {QLatin1StringView(aurbuild::FOLDER_VARIABLE) + u'=' + buildFolder,
        QLatin1StringView(aurbuild::RUN_VARIABLE) + u'=' + QUuid::createUuid().toString(QUuid::WithoutBraces),
        QLatin1StringView(aurbuild::SCAN_VARIABLE) + (scan ? "=1"_L1 : "=0"_L1)};
    begin(AurInstall, names);
    if (m_planError.isEmpty()) {
        auto obstacle = filescan::startObstacle(QString::fromLatin1(filescan::MAKEPKG));
        if (obstacle.isEmpty()) {
            obstacle = filescan::startObstacle(makepkgPath());
        }
        if (obstacle.isEmpty() && !QFileInfo(u"/usr/bin/bwrap"_s).isExecutable()) {
            obstacle = tr("The sandbox for it needs the package “bubblewrap”, which is not installed.");
        }
        if (obstacle.isEmpty() && !sandbox::supported()) {
            obstacle = tr("Building needs Linux 6.12 or newer with Landlock, which shuts the build off from your programs. This system does not have it.");
        }
        if (!obstacle.isEmpty()) {
            m_planError = tr("Packages from the AUR cannot be built. %1").arg(obstacle);
            emit planChanged();
        }
    }
}

void Transaction::installAnyway() {
    if (m_state != Finished || (m_scanHits.isEmpty() && m_unseenScripts.isEmpty())) {
        return;
    }
    // it is still the same run, in which a package is built and looked at once
    const auto targets = m_targets;
    begin(AurInstall, targets);
    confirm();
}

void Transaction::prepareFile(const QString& name, const QString& path, const QByteArray& sha256, const QStringList& strays) {
    if (m_state != Idle) {
        return;
    }
    m_program          = elevator();
    m_file             = {QString::fromLatin1(sha256.toHex()), path};
    m_args             = QStringList{helperPath(), helperVerb(InstallFile)} + m_file;
    m_workingDirectory = u"/"_s;
    m_strays           = strays;
    begin(InstallFile, {name});
}

void Transaction::prepareFileRemoval(const QString& path) {
    if (m_state != Idle) {
        return;
    }
    m_program          = elevator();
    m_args             = {helperPath(), helperVerb(RemoveFile), path};
    m_workingDirectory = u"/"_s;
    m_strays           = {path};
    begin(RemoveFile, {path});
}

void Transaction::prepareBuild(const QString& name, const QStringList& arguments) {
    if (m_state != Idle) {
        return;
    }
    m_program          = u"/usr/bin/bwrap"_s;
    m_args             = arguments;
    m_workingDirectory = u"/"_s;
    begin(BuildSource, {name});
}

QStringList Transaction::flatpakArguments(QStringList arguments) const {
    if (m_inTerminal) {
        arguments.replaceInStrings(QRegularExpression(u"^--noninteractive$"_s), u"--assumeyes"_s);
    }
    return arguments;
}

void Transaction::prepareFlatpak(Kind kind, const QStringList& names, const QStringList& arguments, const QStringList& cleanup) {
    if (m_state != Idle || !std::ranges::contains(FLATPAK_KINDS, kind) || arguments.isEmpty()) {
        return;
    }
    m_program          = u"flatpak"_s;
    m_args             = flatpakArguments(arguments);
    m_workingDirectory = u"/"_s;
    begin(kind, names);
    if (!cleanup.isEmpty()) {
        // Removing unused Flatpak runtimes is best effort.
        m_followUps = {{cleanup, {}, true}};
    }
}

void Transaction::prepareFlatpakChanges(const QStringList& install, const QStringList& remove, const QList<QStringList>& runs,
    const QList<QStringList>& cleanups) {
    if (m_state != Idle || runs.isEmpty()) {
        return;
    }
    m_program          = u"flatpak"_s;
    m_args             = flatpakArguments(runs.first());
    m_workingDirectory = u"/"_s;
    begin(FlatpakApply, install, remove);
    for (const auto& run : runs.sliced(1)) {
        m_followUps.append({flatpakArguments(run), tr("Some of the Flatpak changes were made, but not all of them.")});
    }
    for (const auto& cleanup : cleanups) {
        m_followUps.append({cleanup, {}, true});
    }
}

void Transaction::preparePython(Kind kind, const QList<PlanEntry>& plan, const QList<python::Run>& runs, const QString& consequences, const QString& obstacle) {
    if (m_state != Idle || plan.isEmpty() || runs.isEmpty()) {
        return;
    }
    QStringList names;
    for (const auto& entry : plan) {
        names << entry.name;
    }
    m_program          = runs.first().program;
    m_args             = runs.first().arguments;
    m_environment      = runs.first().environment;
    m_consequences     = consequences;
    m_workingDirectory = u"/"_s;
    begin(kind, names);
    m_attempts = runs.first().attempts;
    for (const auto& run : runs.sliced(1)) {
        m_followUps.append({run.arguments, run.trial ? tr("uv can't install one of the apps. Nothing was changed.")
                                                   : kind == PythonRemove ? tr("Some of the packages were removed, but not all of them.")
                                                                          : tr("Some of the changes were made, but not all of them. The details say which one failed."), false, run.program, run.environment, run.attempts});
    }
    m_plan      = plan;
    m_planError = obstacle;
    emit planChanged();
}

void Transaction::begin(Kind kind, const QStringList& targets, const QStringList& removals) {
    m_kind = kind;
    m_followUps.clear();
    m_following.reset();
    m_targets  = targets;
    m_removals = removals;
    if (plansInstall()) {
        m_targets.removeDuplicates();
    } else {
        m_companions.clear();
    }
    m_optionals = m_companions;
    m_selected.clear();
    for (const auto& item : m_companions) {
        m_selected << item.name;
    }
    m_plan.clear();
    m_replacements.clear();
    m_downloadSize = 0;
    m_planError.clear();
    m_log.setStringList({});
    emit logCleared();
    m_decoder.resetState();
    m_partial.clear();
    m_lastLine.clear();
    m_helperStarted = false;
    m_success = false;
    m_failureReason.clear();
    m_scanHits.clear();
    m_unseenScripts.clear();
    m_unseenText.clear();
    m_interrupted = false;
    m_attempts.reset();
    m_skipped.clear();
    m_changed = false;
    emit lastLineChanged();

    if ((usesHelper() || kind == AurInstall) && !QFileInfo(helperPath()).isExecutable()) {
        m_optionals.clear();
        m_selected.clear();
        // the AppImage comes without the helper, which has to be installed to work
        m_planError = qEnvironmentVariableIsSet("APPIMAGE")
            ? tr("The AppImage cannot change system packages by itself. Install the forklift package for that.")
            : tr("%1 is missing. Reinstall the package installer.").arg(helperPath());
    }
    emit optionalsChanged();
    if (m_planError.isEmpty() && (plansInstall() || kind == InstallFile || kind == Remove || kind == Upgrade)) {
        replan();
    } else {
        emit planChanged();
        setState(Confirm);
    }
}

void Transaction::toggleOptional(const QString& name) {
    if (m_state != Confirm || !std::ranges::contains(m_optionals, name, &Addon::name)) {
        return;
    }
    if (!m_selected.removeOne(name)) {
        m_selected << name;
    }
    replan();
}

void Transaction::replan() {
    using namespace pi::alpm;
    const auto op = plansInstall() ? Operation::Install : m_kind == Remove ? Operation::Remove
                                                                              : Operation::Upgrade;
    auto targets  = m_targets;
    QStringList addons;
    for (const auto& name : m_selected) {
        (std::ranges::contains(m_companions, name, &Addon::name) ? targets : addons) << name;
    }
    const auto generation = ++m_generation;
    m_replanning          = m_state != Idle;
    setState(Planning);
    emit planChanged();
    const auto file = m_kind == InstallFile ? qt_utils::to_std(m_file.value(1)) : std::string();
    QtConcurrent::run([op, targets, addons, file, removals = m_removals]() -> ChangePlanResult {
        auto handle = Handle::open();
        if (!handle) {
            return std::unexpected(handle.error());
        }
        if (!removals.isEmpty()) {
            return handle->plan_changes(qt_utils::to_std_strings(targets), qt_utils::to_std_strings(removals), qt_utils::to_std_strings(addons));
        }
        auto plan = file.empty() ? handle->plan(op, qt_utils::to_std_strings(targets), qt_utils::to_std_strings(addons))
                                 : handle->plan_file(file);
        if (!plan) {
            return std::unexpected(std::move(plan.error()));
        }
        ChangePlan single{{std::move(*plan)}, {}, {}, false};
        if (op != Operation::Remove) {
            std::ranges::transform(single.remove, std::back_inserter(single.replaced), &Plan::Package::name);
        }
        return single;
    }).then(this, [this, targets, addons, generation](ChangePlanResult result) {
        if (generation != m_generation) {
            return;
        }
        if (result && plansInstall() && m_kind != InstallNeeded) {
            auto choices = m_companions;
            for (const auto& opt : result->optionals) {
                const auto name = qt_utils::to_qstring(opt.name);
                if (!std::ranges::contains(choices, name, &Addon::name)) {
                    choices.append({name, qt_utils::to_qstring(opt.description)});
                }
            }
            if (choices != m_optionals) {
                m_optionals = choices;
                emit optionalsChanged();
            }
            // Removing a companion can also remove the reason for a selected add-on.
            if (m_selected.removeIf([&](const auto& name) { return !std::ranges::contains(choices, name, &Addon::name); })) {
                replan();
                return;
            }
        }
        m_plan.clear();
        m_followUps.clear();
        m_replacements.clear();
        m_planError.clear();
        m_downloadSize = 0;
        if (!result) {
            const auto& failure = result.error();
            if ((m_kind == Remove || m_kind == Apply) && !failure.dependents.empty()) {
                const auto total = static_cast<int>(failure.dependents.size());
                const auto shown = qt_utils::to_qstring_list(failure.dependents).mid(0, 8).join(u", "_s);
                const auto names = qt_utils::to_qstring_list(failure.blocked).join(u", "_s);
                const auto head  = failure.blocked.size() > 1
                    ? tr("%1 cannot be removed: %n installed package(s) depend on them.", nullptr, total).arg(names)
                    : tr("%1 cannot be removed: %n installed package(s) depend on it.", nullptr, total).arg(names);
                m_planError      = head + u'\n' + (total > 8 ? tr("Among them: %1, …").arg(shown) : tr("Needed by: %1").arg(shown));
            } else if (m_kind == InstallFile && failure.error.code == pi::ErrorCode::Unsupported) {
                m_planError = tr("%1 cannot be installed next to %2. Remove that first if you want this package instead.")
                                  .arg(m_targets.value(0), qt_utils::to_qstring_list(failure.blocked).join(u", "_s));
            } else if (m_kind != Upgrade || !m_targets.isEmpty() || failure.error.code == pi::ErrorCode::PermissionDenied) {
                m_planError = qt_utils::to_qstring(failure.error.context);
                if (m_kind == Upgrade && failure.error.code == pi::ErrorCode::InvalidArgument) {
                    m_planError.prepend(tr("Some of the selected updates need one that is left out. Select that one too, or leave out the ones that need it.") + u"\n\n"_s);
                }
            }
        } else {
            for (const auto& pkg : result->remove) {
                const auto name = qt_utils::to_qstring(pkg.name);
                m_plan.append({name, qt_utils::to_qstring(pkg.version), pkg.requested, true, true});
            }
            m_replacements = qt_utils::to_qstring_list(result->replaced);
            // --asdeps on the install itself would also change the reason for the main targets.
            QStringList dependencies;
            for (const auto& pkg : result->add) {
                const auto name = qt_utils::to_qstring(pkg.name);
                m_plan.append({name, qt_utils::to_qstring(pkg.version), pkg.requested, false, pkg.installed});
                if (!pkg.installed && (addons.contains(name) || (m_kind == InstallNeeded && pkg.requested))) {
                    dependencies << name;
                }
            }
            if (!dependencies.isEmpty()) {
                m_followUps.append({QStringList{helperPath(), u"mark-dependencies"_s} + dependencies,
                    m_kind == InstallNeeded ? tr("The packages were installed, but could not be marked as dependencies. Start the build again to go on.")
                                            : tr("Packages were installed, but the optional add-ons could not be marked as dependencies.")});
            }
            std::ranges::stable_sort(m_plan, std::greater{}, &PlanEntry::requested);
            m_downloadSize = result->download_size;
            if (m_kind != Upgrade && m_plan.isEmpty()) {
                m_planError = plansInstall() ? tr("Already installed and up to date.") : tr("Nothing to do.");
            }
        }
        m_args = {helperPath(), helperVerb(m_kind == Apply ? Install : m_kind)};
        if (!m_replacements.isEmpty()) {
            m_args.insert(1, u"replace"_s);
            m_args << m_replacements << u"--"_s;
            for (const auto& pkg : result->add) {
                m_args << qt_utils::to_qstring(pkg.name);
            }
            m_args << u"--"_s;
        }
        if (m_kind == InstallFile) {
            // pacman is held to exactly these
            m_args << m_file;
            if (!m_strays.isEmpty()) {
                m_args[1] = u"replace-file"_s;
                m_args << m_strays << u"--"_s;
            }
            for (const auto& pkg : std::as_const(m_plan)) {
                m_args << pkg.name;
            }
        } else {
            m_args << targets << addons;
        }
        if (result && m_kind == Apply && !result->removals.empty()) {
            const auto removal = QStringList{helperPath(), helperVerb(Remove)} + qt_utils::to_qstring_list(result->removals);
            if (result->remove_first) {
                m_followUps.prepend({m_args, tr("Packages were removed, but the others could not be installed.")});
                m_args = removal;
            } else {
                m_followUps.append({removal, tr("Packages were installed, but the others could not be removed.")});
            }
        }
        emit planChanged();
        setState(Confirm);
    });
}

void Transaction::launch(const QString& program, const QStringList& args, const QString& workingDirectory, const QStringList& variables) {
    auto* process = new QProcess(this);
    m_process     = process;
    process->setProcessChannelMode(QProcess::MergedChannels);
    // script that asks reads the end of input, not a pipe that stays open
    process->setStandardInputFile(QProcess::nullDevice());
    process->setWorkingDirectory(workingDirectory);
    if (!variables.isEmpty()) {
        auto all = QProcessEnvironment::systemEnvironment();
        for (const auto& entry : variables) {
            all.insert(entry.section(u'=', 0, 0), entry.section(u'=', 1));
        }
        process->setProcessEnvironment(all);
    }
    // a group of its own, so one SIGINT reaches everything it started (makepkg, ...)
    // except in a terminal, which sends it to everything itself, and lets only its foreground group read
    if (m_kind == BuildSource) {
        sandbox::apply(*process, m_inTerminal ? +[] { } : +[] { ::setpgid(0, 0); });
    } else if (!m_inTerminal) {
        process->setChildProcessModifier([] { ::setpgid(0, 0); });
    }
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        if (process == m_process && m_state == Running) {
            onOutput(m_decoder(process->readAllStandardOutput()));
        }
    });
    connect(process, &QProcess::finished, this, [this, process](int exitCode, QProcess::ExitStatus status) {
        process->deleteLater();
        m_process = nullptr;
        onOutput(m_decoder(process->readAllStandardOutput()));
        onRunFinished(exitCode, status);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && process == m_process) {
            process->deleteLater();
            m_process = nullptr;
            appendLog(tr("Could not start %1").arg(process->program()) + u'\n');
            finish(false);
        }
    });
    process->start(program, args);
}

void Transaction::interrupt() {
    if (m_process && m_process->processId() > 0) {
        m_interrupted = true;
        if (m_inTerminal) {
            return;  // the key that stops it reached everything in the foreground already
        }
        ::kill(-static_cast<pid_t>(m_process->processId()), SIGINT);
    }
}

void Transaction::confirm() {
    if (m_state != Confirm || !m_planError.isEmpty()) {
        return;
    }
    setState(Running);
    if (m_attempts) {
        startAttempts();
        return;
    }
    // the script at the end of the arguments has several lines
    appendLog(m_kind == BuildSource ? u"$ makepkg\n"_s : u"$ %1 %2\n"_s.arg(m_program, m_args.join(u' ')));
    launch(m_program, m_args, m_workingDirectory, isPython() || m_kind == AurInstall ? m_environment : QStringList());
}

void Transaction::startAttempts() {
    m_told = 0;
    m_attemptOutput.clear();
    if (m_attempts->begin()) {
        tellSkipped();
        launchAttempt();
    } else {
        onRunFinished(0, QProcess::NormalExit);
    }
}

void Transaction::tellSkipped() {
    const auto skipped = m_attempts->skipped();
    for (const auto& entry : skipped.sliced(m_told)) {
        appendLog(u'\n' + tr("Skipped %1: %2").arg(entry.version.isEmpty() ? entry.name : entry.name + u' ' + entry.version, entry.reason) + u"\n\n"_s);
    }
    m_told = skipped.size();
}

void Transaction::launchAttempt() {
    const auto program = m_following && !m_following->program.isEmpty() ? m_following->program : m_program;
    const auto args    = m_attempts->arguments();
    m_attemptOutput.clear();
    if (!m_attempts->looking()) {
        appendLog(u"$ %1 %2\n"_s.arg(program, args.join(u' ')));
    }
    launch(program, args, m_workingDirectory, m_following ? m_following->environment : m_environment);
}

void Transaction::onOutput(const QString& text) {
    if (m_attempts) {
        m_attemptOutput += text;
        if (m_attempts->looking()) {
            return;
        }
    }
    appendLog(text);
}

QString Transaction::skippedText() const {
    QStringList lines;
    for (const auto& entry : m_skipped) {
        lines << tr("%1: %2").arg(entry.version.isEmpty() ? entry.name : entry.name + u' ' + entry.version, entry.reason);
    }
    return lines.join(u'\n');
}

void Transaction::onRunFinished(int exitCode, QProcess::ExitStatus status) {
    bool success = status == QProcess::NormalExit && exitCode == 0;
    if (m_attempts) {
        const bool looked  = m_attempts->looking();
        const bool another = !m_interrupted && status == QProcess::NormalExit && m_attempts->next(success, m_attemptOutput);
        tellSkipped();
        if (another) {
            if (m_attempts->looking() && !looked) {
                appendLog(u'\n' + tr("Looking for what is in the way…") + u'\n');
            }
            launchAttempt();
            return;
        }
        if (looked && !success) {
            appendLog(m_attemptOutput);  // it ended the search, so it has to be shown after all
        }
        const auto attempts = std::exchange(m_attempts, {});
        m_skipped << attempts->skipped();
        // the other projects have nothing to do with it
        success = attempts->succeeded() || (attempts->nothingLeft() && (m_changed || !m_followUps.isEmpty()));
        m_changed = m_changed || attempts->succeeded();
        if (!success && !attempts->skipped().isEmpty()) {
            m_failureReason = (m_following ? m_following->failure : tr("None of it could be installed.")) + u'\n' + skippedText();
            finish(false);
            return;
        }
    } else {
        m_changed = m_changed || success;
    }
    if (!success && m_following && m_following->optional) {
        appendLog(tr("\nThe unused runtimes could not be removed (exit code %1).\n").arg(exitCode));
        finish(true);
        return;
    }
    if (success && !m_followUps.isEmpty()) {
        m_following = m_followUps.takeFirst();
        if (m_following->attempts) {
            m_attempts = m_following->attempts;
            startAttempts();
            return;
        }
        const auto program = m_following->program.isEmpty() ? m_program : m_following->program;
        appendLog(u"$ %1 %2\n"_s.arg(program, m_following->args.join(u' ')));
        launch(program, m_following->args, m_workingDirectory, m_following->environment);
        return;
    }
    if (!success && m_following) {
        m_failureReason = m_following->failure;
        finish(false);
        return;
    }
    // pkexec: 126 = dismissed by the user, 127 = not authorized. What the helper starts can
    // end with the same codes, but then the helper has announced itself first.
    if (!success && m_kind == AurInstall) {
        const QLatin1StringView found(aurbuild::FOUND_MARK);
        const QLatin1StringView unseen(aurbuild::UNSEEN_MARK);
        const QLatin1StringView quote(aurbuild::QUOTE_MARK);
        for (const auto& line : m_log.stringList()) {
            if (line.startsWith(found)) {
                m_scanHits << line.sliced(found.size());
            } else if (line.startsWith(unseen)) {
                m_unseenScripts << line.sliced(unseen.size());
            } else if (line.startsWith(quote)) {
                m_unseenText << line.sliced(quote.size());
            }
        }
        m_scanHits.removeDuplicates();
        m_unseenScripts.removeDuplicates();
    }
    if (!m_scanHits.isEmpty() || !m_unseenScripts.isEmpty()) {
        QStringList reasons;
        if (!m_scanHits.isEmpty()) {
            reasons << tr("The malware scan recognised something in what was built, so it was not installed:\n%1").arg(m_scanHits.join(u'\n'));
        }
        if (!m_unseenScripts.isEmpty()) {
            reasons << tr("This was built with an install script that was not part of your review, so it was not installed: %1. Read the script first: it would run as administrator.")
                           .arg(m_unseenScripts.join(", "_L1));
        }
        m_failureReason = reasons.join("\n\n"_L1);
    } else if (!success && usesHelper() && (m_sudo ? exitCode == 1 : exitCode == 126 || exitCode == 127) && !m_helperStarted) {
        m_failureReason = tr("Authentication was cancelled or denied. Nothing was changed.");
    } else if (!success) {
        appendLog(tr("\nThe operation failed (exit code %1).\n").arg(exitCode));
    }
    finish(success);
}

void Transaction::finish(bool success) {
    if (!m_partial.isEmpty()) {
        appendLog(u"\n"_s);
    }
    m_success = success;
    if (!success && m_interrupted) {
        m_failureReason = m_following ? tr("You stopped it. Some of it was done already.") : tr("You stopped it.");
    }
    m_following.reset();
    setState(Finished);
    emit finished(success);
    // the window may have been closed while the transaction kept the application alive
    if (QGuiApplication::quitOnLastWindowClosed() && std::ranges::none_of(QGuiApplication::topLevelWindows(), &QWindow::isVisible)) {
        QCoreApplication::quit();
    }
}

QString Transaction::logEnd(qsizetype lines) const {
    const auto all = m_log.stringList();
    return all.last(std::min(lines, all.size())).join(u'\n').trimmed();
}

void Transaction::copyLog() const {
    QGuiApplication::clipboard()->setText(m_log.stringList().join(u'\n'));
}

void Transaction::cancel() {
    switch (m_state) {
    case Planning:
        ++m_generation;  // Ignore the result even if another plan is already running.
        [[fallthrough]];
    case Confirm: setState(Idle); break;
    case Running:
        // Never interrupt pacman itself; only work done as the user can be stopped.
        // In a terminal the key press reached pip or uv already, and is only to be noted.
        if (cancellable() || (m_inTerminal && isPython())) {
            interrupt();
        }
        break;
    default: break;
    }
}

void Transaction::dismiss() {
    if (m_state == Finished) {
        setState(Idle);
    }
}
