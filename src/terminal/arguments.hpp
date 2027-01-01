// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

/// The command line of Forklift, without anything that acts on it.
namespace terminal {

enum class Action : std::uint8_t {
    Find,     ///< search and pick from the results: `forklift firefox`
    Search,
    Install,
    Remove,
    Update,
    Updates,  ///< only lists them
    Menu,     ///< everything above, from lists to pick from
    Help,
    Version,
};

struct Command {
    Action action = Action::Help;
    QStringList names;
    bool yes = false;  ///< answer every question with its default
    QString error;     ///< why it cannot be done; the rest means nothing then
};

/// Reads the arguments after the name of the program, in words ("install firefox") or in the
/// letters of pacman and yay ("-S firefox"). None when they are for the window: no arguments, a
/// file, or an option of Qt. Words alone are a search, to pick from when `interactive`.
[[nodiscard]] std::optional<Command> parse(const QStringList& arguments, bool interactive);

/// Where a name is to be looked for: "aur/yay" is "yay" in "aur".
struct Target {
    QString source;  ///< "aur", "flatpak", "python", "appimage", "program", "git" or a repository; empty for anywhere
    QString name;    ///< for "git" the whole link

    bool operator==(const Target&) const = default;
};
[[nodiscard]] Target parseTarget(const QString& text);

/// Reads "1 3-5,7" as positions from 0. None when something in it is no number up to `count`.
[[nodiscard]] std::optional<QList<int>> parseNumbers(const QString& text, qsizetype count);

/// Text from elsewhere without what could control the terminal. Line ends and tabs stay.
[[nodiscard]] QString harmless(const QString& text);

}  // namespace terminal
