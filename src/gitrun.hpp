// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gitoutput.hpp"
#include "pkgscan.hpp"
#include "process.hpp"

/// Running git, apart from the user's and the system's configuration.
namespace git {

using Output = std::expected<QByteArray, OutputFailure>;

/// Runs git without waiting for it and passes on what it printed, unless it failed, printed
/// more than `maxSize` bytes or ran longer than a `timeout` in milliseconds. Hooks do not run.
void read(QObject* context, const QStringList& arguments, qsizetype maxSize, std::function<void(Output)> done, int timeout = 0);

/// The commit a checkout is at, read from the repository itself; empty when it is not clear.
[[nodiscard]] QString headCommit(const QString& directory);

/// How the files `after` differ from `before`, matched by name. Waits for git, so not for the
/// GUI thread. Empty as well when git is missing.
[[nodiscard]] Diff textChanges(const QList<pkgscan::ScriptFile>& before, const QList<pkgscan::ScriptFile>& after);

}  // namespace git
