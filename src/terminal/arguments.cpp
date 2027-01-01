// SPDX-License-Identifier: GPL-3.0-or-later
#include "arguments.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(terminal)
};

std::optional<terminal::Action> wordAction(const QString& word) {
    using enum terminal::Action;
    static const QHash<QString, terminal::Action> words{
        {u"search"_s, Search}, {u"install"_s, Install}, {u"remove"_s, Remove}, {u"update"_s, Update},
        {u"upgrade"_s, Update}, {u"updates"_s, Updates}, {u"menu"_s, Menu}, {u"help"_s, Help}, {u"version"_s, Version},
        {u"--help"_s, Help}, {u"-h"_s, Help}, {u"--version"_s, Version}, {u"-V"_s, Version}};
    const auto found = words.constFind(word);
    return found == words.cend() ? std::nullopt : std::optional(*found);
}

/// "-Syu" and the like.
terminal::Command letterCommand(const QString& option) {
    using enum terminal::Action;
    terminal::Command command;
    const auto letters = QStringView(option).sliced(2);
    const auto only    = [letters](QLatin1StringView allowed) { return std::ranges::all_of(letters, [allowed](QChar c) { return allowed.contains(c); }); };
    const auto unknown = [&] {
        command.error = Text::tr("Forklift does not know %1. “forklift help” lists what it does, and pacman has the rest.").arg(option);
    };
    switch (option.at(1).unicode()) {
    case u'S':
        if (letters.isEmpty()) {
            command.action = Install;
        } else if (letters == "s"_L1 || letters == "ss"_L1) {
            command.action = Search;
        } else if (only("yu"_L1) && letters.contains(u'u')) {
            command.action = Update;
        } else if (only("y"_L1)) {
            command.error = Text::tr("New package lists without the updates that belong to them can break the system. Use -Syu.");
        } else {
            unknown();
        }
        break;
    case u'R':
        command.action = Remove;
        if (!only("sn"_L1)) {
            unknown();
        }
        break;
    case u'Q':
        command.action = Updates;
        if (letters != "u"_L1) {
            unknown();
        }
        break;
    default: unknown();
    }
    return command;
}

}  // namespace

std::optional<terminal::Command> terminal::parse(const QStringList& arguments, bool interactive) {
    Command command;
    bool known   = false;  // the first word said what to do
    bool yes     = false;
    bool literal = false;
    QStringList names;
    for (const auto& argument : arguments) {
        if (literal || (argument.size() > 0 && !argument.startsWith(u'-') && (known || !names.isEmpty()))) {
            names << argument;
        } else if (argument == "--"_L1) {
            literal = true;
        } else if (argument == "--noconfirm"_L1 || argument == "--yes"_L1 || argument == "-y"_L1) {
            yes = true;
        } else if (argument == "--needed"_L1) {
            continue;  // what is installed already is never installed again
        } else if (const auto action = wordAction(argument); action && !known && names.isEmpty()) {
            command.action = *action;
            known          = true;
        } else if (argument.size() > 1 && argument.at(0) == u'-' && "SRQ"_L1.contains(argument.at(1))) {
            if (known) {
                command.error = Text::tr("%1 does not go together with what comes before it.").arg(argument);
                return command;
            }
            command = letterCommand(argument);
            known   = true;
            if (!command.error.isEmpty()) {
                return command;
            }
        } else if (argument.startsWith(u'-')) {
            if (!known) {
                return std::nullopt;
            }
            command.error = Text::tr("Forklift does not know %1.").arg(argument);
            return command;
        } else {
            names << argument;
        }
    }
    if (!known) {
        const bool words = !names.isEmpty() && std::ranges::none_of(names, [](const QString& name) { return name.isEmpty() || name.contains(u'/') || QFileInfo::exists(name); });
        if (!words) {
            return std::nullopt;
        }
        command.action = interactive ? Action::Find : Action::Search;  // nobody is there to pick
    }
    command.names = names;
    command.yes   = yes;
    const bool needsNames = command.action == Action::Search || command.action == Action::Install || command.action == Action::Remove;
    if (needsNames && names.isEmpty()) {
        command.error = command.action == Action::Search ? Text::tr("Say what to search for.") : Text::tr("Name at least one package.");
    }
    return command;
}

terminal::Target terminal::parseTarget(const QString& text) {
    static const QRegularExpression link(u"^(https?://|[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)+/)"_s);
    const auto slash = text.indexOf(u'/');
    if (link.match(text).hasMatch()) {
        return {.source = u"git"_s, .name = text};
    }
    if (slash <= 0) {
        return {.source = {}, .name = text};
    }
    const auto source = text.first(slash);
    return {.source = source == "pypi"_L1 ? u"python"_s : source, .name = text.sliced(slash + 1)};
}

std::optional<QList<int>> terminal::parseNumbers(const QString& text, qsizetype count) {
    static const QRegularExpression separator(u"[\\s,]+"_s);
    static const QRegularExpression range(u"^(\\d{1,6})(?:-(\\d{1,6}))?$"_s);
    QList<int> numbers;
    for (const auto& part : text.split(separator, Qt::SkipEmptyParts)) {
        const auto match = range.match(part);
        const int first  = match.captured(1).toInt();
        const int last   = match.hasCaptured(2) ? match.captured(2).toInt() : first;
        if (!match.hasMatch() || first < 1 || last < first || last > count) {
            return std::nullopt;
        }
        for (int number = first; number <= last; ++number) {
            if (!numbers.contains(number - 1)) {
                numbers << number - 1;
            }
        }
    }
    return numbers;
}

QString terminal::harmless(const QString& text) {
    // sequences such as colours as a whole, then every other control character
    static const QRegularExpression sequence(u"\\x1b(?:\\[[0-?]*[ -/]*[@-~]|\\][^\\x07\\x1b]*(?:\\x07|\\x1b\\\\)?|[@-Z\\\\^_])"_s);
    auto clean = text;
    clean.remove(sequence);
    clean.removeIf([](QChar c) {
        const auto code = c.unicode();
        const bool hidden = (code >= 0x202a && code <= 0x202e) || (code >= 0x2066 && code <= 0x2069);  // turn the direction of text around
        return (code < 0x20 && code != '\n' && code != '\t') || (code >= 0x7f && code < 0xa0) || hidden;
    });
    return clean;
}
