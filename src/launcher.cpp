// SPDX-License-Identifier: GPL-3.0-or-later
#include "launcher.hpp"
#include "appimagedesktop.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

#include <algorithm>
#include <array>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

QHash<QString, QString> readEntry(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > appimage::MAX_ENTRY_BYTES) {
        return {};
    }
    return appimage::mainGroup(QString::fromUtf8(file.readAll()));
}

bool isTrue(const QString& value) {
    return value.compare("true"_L1, Qt::CaseInsensitive) == 0;
}

/// The program and arguments that open a command in a terminal; empty without a known one.
QStringList terminal() {
    static constexpr std::array KNOWN{
        std::pair{"xdg-terminal-exec", ""},
        std::pair{"konsole", "-e"},
        std::pair{"alacritty", "-e"},
        std::pair{"kitty", ""},
        std::pair{"foot", ""},
        std::pair{"ghostty", "-e"},
        std::pair{"ptyxis", "--"},
        std::pair{"kgx", "--"},
        std::pair{"gnome-terminal", "--"},
        std::pair{"xfce4-terminal", "-x"},
        std::pair{"xterm", "-e"},
    };
    for (const auto& [name, option] : KNOWN) {
        if (const auto program = QStandardPaths::findExecutable(QString::fromLatin1(name)); !program.isEmpty()) {
            return *option == '\0' ? QStringList{program} : QStringList{program, QString::fromLatin1(option)};
        }
    }
    return {};
}

}  // namespace

namespace launcher {

QString menuEntry(const QStringList& files, const QString& package) {
    QString best;
    for (const auto& path : files) {
        if (!path.endsWith(".desktop"_L1) || !path.contains("/share/applications/"_L1)) {
            continue;
        }
        const auto entry = readEntry(path);
        if (entry.value(u"Type"_s) != "Application"_L1 || entry.value(u"Exec"_s).isEmpty()
            || isTrue(entry.value(u"NoDisplay"_s)) || isTrue(entry.value(u"Hidden"_s))) {
            continue;
        }
        // "firefox.desktop" or "org.kde.kate.desktop": a suite has others next to it
        const auto id = QFileInfo(path).completeBaseName();
        if (id.section(u'.', -1).compare(package, Qt::CaseInsensitive) == 0) {
            return path;
        }
        if (best.isEmpty()) {
            best = path;
        }
    }
    return best;
}

QStringList commandOf(const QString& desktopFile) {
    const auto entry = readEntry(desktopFile);
    auto command     = appimage::commandLine(entry.value(u"Exec"_s));
    if (command.isEmpty() || !isTrue(entry.value(u"Terminal"_s))) {
        return command;
    }
    const auto host = terminal();
    return host.isEmpty() ? QStringList() : host + command;
}

bool start(const QStringList& command) {
    if (command.isEmpty()) {
        return false;
    }
    QProcess process;
    process.setProgram(command.first());
    process.setArguments(command.mid(1));
    process.setWorkingDirectory(QDir::homePath());
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    return process.startDetached();
}

}  // namespace launcher
