// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

/// Starting an installed app from its details page, the way its menu entry does it.
namespace launcher {

/// The menu entry among the `files` of `package` that starts the app itself, or an empty
/// string when the package adds nothing to the menu. Reads the entries, so not for the GUI thread.
QString menuEntry(const QStringList& files, const QString& package);

/// What a menu entry runs: the program first, inside a terminal if it asks for one and there
/// is one. Empty when that cannot be told.
QStringList commandOf(const QString& desktopFile);

/// Runs `command` on its own: it goes on when this app is closed.
bool start(const QStringList& command);

}  // namespace launcher
