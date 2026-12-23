// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitrun.hpp"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <array>
#include <utility>

using namespace Qt::StringLiterals;

namespace git {

void read(QObject* context, const QStringList& arguments, qsizetype maxSize, std::function<void(Output)> done, int timeout) {
    static const auto environment = [] {
        auto env = plainEnvironment();
        for (const auto& [key, value] : std::to_array<std::pair<QString, QString>>({{u"GIT_CONFIG_NOSYSTEM"_s, u"1"_s},
                 {u"GIT_CONFIG_GLOBAL"_s, u"/dev/null"_s}, {u"GIT_TERMINAL_PROMPT"_s, u"0"_s},
                 {u"GIT_HTTP_LOW_SPEED_LIMIT"_s, u"1000"_s}, {u"GIT_HTTP_LOW_SPEED_TIME"_s, u"30"_s}})) {
            env.insert(key, value);
        }
        // a source that is gone or private answers with a request for a password, which the
        // desktop's askpass program would show in a window at every check
        env.remove(u"GIT_ASKPASS"_s);
        env.remove(u"SSH_ASKPASS"_s);
        return env;
    }();
    // the .gitattributes of a package must not hide its changes, for example as binary
    readOutput(context, u"git"_s,
        QStringList{u"-c"_s, u"core.hooksPath=/dev/null"_s, u"-c"_s, u"core.quotePath=false"_s, u"--attr-source=%1"_s.arg(EMPTY_TREE)}
            + arguments,
        environment, maxSize, std::move(done), timeout);
}

QString headCommit(const QString& directory) {
    const auto text = [&](const QString& name) {
        QFile file(directory + u"/.git/"_s + name);
        return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.read(256)).trimmed() : QString();
    };
    auto head = text(u"HEAD"_s);
    static const QRegularExpression reference(u"^ref: (refs/heads/[A-Za-z0-9._-]+)$"_s);
    if (const auto match = reference.match(head); match.hasMatch()) {
        head = text(match.captured(1));
    }
    static const QRegularExpression hash(u"^[0-9a-f]{40,64}$"_s);
    return hash.match(head).hasMatch() ? head : QString();
}

Diff textChanges(const QList<pkgscan::ScriptFile>& before, const QList<pkgscan::ScriptFile>& after) {
    const QTemporaryDir folder;
    const QDir root(folder.path());
    const auto write = [&root](const QString& path, const QString& text) {
        QFile file(root.filePath(path));
        return file.open(QIODevice::WriteOnly) && file.write(text.toUtf8()) >= 0;
    };
    if (!root.mkpath(u"a"_s) || !root.mkpath(u"b"_s)) {
        return {};
    }
    for (const auto& [side, files] : {std::pair{u"a/"_s, before}, std::pair{u"b/"_s, after}}) {
        for (const auto& file : files) {
            // one that is only on the other side is there as an empty file: git names both alike then
            const auto other = (side == "a/"_L1 ? u"b/"_s : u"a/"_s) + file.name;
            if (file.name.contains(u'/') || !write(side + file.name, file.text) || (!root.exists(other) && !write(other, {}))) {
                return {};
            }
        }
    }
    QProcess process;
    process.setWorkingDirectory(root.path());
    process.setProcessEnvironment(plainEnvironment());
    process.start(u"git"_s, {u"-c"_s, u"core.attributesFile=/dev/null"_s, u"-c"_s, u"core.quotePath=false"_s, u"diff"_s, u"--no-index"_s,
                                u"--no-color"_s, u"--no-ext-diff"_s, u"--no-textconv"_s, u"--no-renames"_s, u"--no-prefix"_s, u"--"_s, u"a"_s, u"b"_s});
    // 1: they differ
    if (!process.waitForFinished(10000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 1) {
        return {};
    }
    return readableDiff(QString::fromUtf8(process.readAllStandardOutput()));
}

}  // namespace git
