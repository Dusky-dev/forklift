// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonupdates.hpp"
#include "process.hpp"
#include "pythonrules.hpp"

#include <QFileInfo>
#include <QUrl>

#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype MAX_OUTPUT = 8 * 1024 * 1024;
constexpr int TIMEOUT          = 120'000;

/// The newest commit in the output of `git ls-remote`: the last line, as that of a tag comes after the tag itself.
QHash<QString, QString> parseGit(const QByteArray& output) {
    const auto line = QString::fromUtf8(output).trimmed().section(u'\n', -1);
    return {{QString(), line.section(u'\t', 0, 0)}};
}

}  // namespace

void PythonUpdates::check(const QList<PythonPackage>& packages) {
    if (running()) {
        return;
    }
    ++m_round;
    m_found.clear();
    m_failing.clear();
    m_open = 1;  // until all are started
    const auto current = python::versionAt(u"/usr/bin/python3"_s);
    QHash<QString, QString> pip;
    QHash<QString, QHash<QString, QString>> pipx;  // by the folder of the environments
    QHash<QString, QHash<QString, QString>> uv;
    for (const auto& package : packages) {
        if (!python::isUpdatable(package, current)) {
            continue;
        }
        const QFileInfo environment(package.key);
        if (!package.commit.isEmpty()) {
            if (!package.revisionAddress.isEmpty()) {
                askGit(package);
            }
        } else if (package.origin == "pipx"_L1) {
            pipx[environment.path()].insert(environment.fileName(), package.key);
        } else if (package.origin == "uv"_L1) {
            uv[environment.path()].insert(environment.fileName(), package.key);
        } else {
            pip.insert(python::normalized(package.name), package.key);
        }
    }
    if (!pip.isEmpty()) {
        ask(u"pip"_s, {u"/usr/bin/python3"_s, {u"-m"_s, u"pip"_s, u"list"_s, u"--user"_s, u"--outdated"_s, u"--format"_s, u"json"_s, u"--no-input"_s, u"--disable-pip-version-check"_s}, {}}, pip, python::parsePip);
    }
    for (const auto& [folder, keys] : pipx.asKeyValueRange()) {
        ask(u"pipx"_s, {u"pipx"_s, {u"list"_s, u"--outdated"_s, u"--json"_s}, {"PIPX_HOME="_L1 + QFileInfo(folder).path()}}, keys, python::parsePipx);
    }
    for (const auto& [folder, keys] : uv.asKeyValueRange()) {
        ask(u"uv"_s, {u"uv"_s, {u"tool"_s, u"list"_s, u"--outdated"_s}, {"UV_TOOL_DIR="_L1 + folder}}, keys, python::parseUv);
    }
    answered({}, true);
}

void PythonUpdates::ask(const QString& tool, const python::Run& run, const QHash<QString, QString>& keys, Parse parse) {
    ++m_open;
    const auto program = tool == "git"_L1 ? run.program : python::programFor(run);
    if (program.isEmpty()) {
        answered(tool, false);
        return;
    }
    auto environment = plainEnvironment();
    environment.insert(u"NO_COLOR"_s, u"1"_s);
    environment.insert(u"GIT_TERMINAL_PROMPT"_s, u"0"_s);
    for (const auto& entry : run.environment) {
        environment.insert(entry.section(u'=', 0, 0), entry.section(u'=', 1));
    }
    const auto done = [this, tool, keys, parse, round = m_round](std::expected<QByteArray, OutputFailure> output) {
        if (round != m_round) {
            return;
        }
        if (output) {
            for (const auto& [name, version] : parse(*output).asKeyValueRange()) {
                if (const auto key = keys.value(name); !key.isEmpty() && !version.isEmpty()) {
                    m_found.insert(key, version);
                }
            }
        }
        answered(tool, output.has_value());
    };
    if (tool == "pipx"_L1) {
        // it lists the others, but fails, when one environment is broken
        readOutput(this, u"/bin/sh"_s, QStringList{u"-c"_s, u"\"$0\" \"$@\" || [ $? -eq 1 ]"_s, program} + run.arguments, environment, MAX_OUTPUT, done, TIMEOUT);
    } else {
        readOutput(this, program, run.arguments, environment, MAX_OUTPUT, done, TIMEOUT);
    }
}

void PythonUpdates::askGit(const PythonPackage& package) {
    const auto wanted = package.revisionAddress.section(u'#', 0, 0).mid(package.address.size() + 1);
    // in full, as a plain name also finds the branches that only end with it
    const auto names = wanted.isEmpty() ? QStringList{u"HEAD"_s} : QStringList{"refs/heads/"_L1 + wanted, "refs/tags/"_L1 + wanted, "refs/tags/"_L1 + wanted + "^{}"_L1};
    ask(u"git"_s, {u"git"_s, QStringList{u"ls-remote"_s, u"--"_s, package.address} + names, {}}, {{QString(), package.key}}, parseGit);
}

void PythonUpdates::answered(const QString& tool, bool good) {
    if (!good && !m_failing.contains(tool)) {
        m_failing << tool;
    }
    if (--m_open == 0) {
        m_latest = std::exchange(m_found, {});
        m_failed = std::exchange(m_failing, {});
        emit finished();
    }
}

void PythonUpdates::clear() {
    ++m_round;
    m_open = 0;
    m_latest.clear();
    m_failed.clear();
}
