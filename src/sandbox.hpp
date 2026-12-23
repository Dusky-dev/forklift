// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

/// Runs the build recipes of strangers without letting them near the user's files.
///
/// bubblewrap gives the build a system of its own: the programs and settings of this one to
/// read, one folder to write to, and no home folder, no running programs, no session bus and
/// no display. It keeps the network when it has to download something. Landlock closes what
/// is left open then: the sockets without a file (X11 has one) that belong to the network.
///
/// What it does not do: a build with network access can reach servers on this computer and in
/// the local network, and what is installed in the end has the rights of any other package.
namespace sandbox {

struct Job {
    QString recipe;     ///< the folder that was reviewed, to be read as /recipe
    QString directory;  ///< the folder in it that has the PKGBUILD, relative; empty for the top
    QString work;       ///< the folder a build may write to, as /build; none when it is only read
};

/// The bubblewrap arguments that build the recipe of `job` in its folder `work`. The packages are
/// put into `work`/out then.
[[nodiscard]] QStringList buildArguments(const Job& job);
/// The ones that only print what the recipe says about itself, without network access.
[[nodiscard]] QStringList outlineArguments(const Job& job);

/// What bubblewrap itself is started with: nothing of the user's environment, which the
/// build could read from it.
[[nodiscard]] QProcessEnvironment environment();

/// Whether this system can close the sockets as well. Linux 6.12 is needed for it.
[[nodiscard]] bool supported();

/// To be called in the new process before bubblewrap is started. Only makes system calls.
/// False when something is left open; the process must not go on then.
[[nodiscard]] bool confine() noexcept;

/// Sets `process` up to run bubblewrap like that. `prepare` runs first in the new process.
void apply(QProcess& process, void (*prepare)() = nullptr);

}  // namespace sandbox
