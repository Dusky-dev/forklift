// SPDX-License-Identifier: GPL-3.0-or-later
#include "sandbox.hpp"

#include <QFileInfo>

#include <array>
#include <cerrno>
#include <utility>

#include <linux/close_range.h>
#include <linux/keyctl.h>
#include <linux/landlock.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

/// The version of Landlock that can keep a process from the sockets outside of its own circle.
constexpr long SCOPED_ABI = 6;

/// $1: folder with the PKGBUILD. The recipe is built from a copy, as many write next to it.
/// Keys that sign the sources are looked up by the fingerprints the recipe lists.
constexpr auto BUILD = R"(set -e
cp -a /recipe /build/recipe
chmod -R u+w /build/recipe
mkdir -p /build/out /build/sources
install -d -m 700 "$HOME" "$HOME/.gnupg"
printf 'keyserver hkps://keyserver.ubuntu.com\nauto-key-retrieve\n' > "$HOME/.gnupg/gpg.conf"
cd "/build/recipe/$1"
exec makepkg --noconfirm --nosign)"_L1;

constexpr auto OUTLINE = R"(cd "/recipe/$1" && exec makepkg --printsrcinfo)"_L1;

/// Like BUILD, for one step of several. A second --nosign does no harm.
constexpr auto STEP = R"(set -e
{
if [ ! -e /build/ready ]; then
    rm -rf /build/recipe
    cp -a /recipe /build/recipe
    chmod -R u+w /build/recipe
    install -d -m 700 "$HOME" "$HOME/.gnupg"
    printf 'keyserver hkps://keyserver.ubuntu.com\nauto-key-retrieve\n' > "$HOME/.gnupg/gpg.conf"
    touch /build/ready
fi
if [ -e /user.conf ]; then cat /user.conf > "$HOME/.makepkg.conf"; fi
if [ -e /keys.gpg ]; then gpg --batch --quiet --import /keys.gpg || true; fi
} >&2
cd /build/recipe
exec makepkg "$@" --nosign)"_L1;

/// Everything that is the same for all.
QStringList base(const sandbox::Job& job) {
    QStringList arguments{u"--unshare-all"_s, u"--die-with-parent"_s, u"--new-session"_s, u"--clearenv"_s,
        u"--ro-bind"_s, u"/usr"_s, u"/usr"_s, u"--ro-bind"_s, u"/etc"_s, u"/etc"_s,
        u"--ro-bind"_s, u"/var/lib/pacman"_s, u"/var/lib/pacman"_s, u"--ro-bind-try"_s, u"/opt"_s, u"/opt"_s,
        u"--symlink"_s, u"usr/bin"_s, u"/bin"_s, u"--symlink"_s, u"usr/bin"_s, u"/sbin"_s,
        u"--symlink"_s, u"usr/lib"_s, u"/lib"_s, u"--symlink"_s, u"usr/lib"_s, u"/lib64"_s,
        u"--proc"_s, u"/proc"_s, u"--dev"_s, u"/dev"_s, u"--tmpfs"_s, u"/tmp"_s,
        u"--ro-bind"_s, job.recipe, u"/recipe"_s};
    for (const auto& [name, value] : std::to_array<std::pair<QString, QString>>({{u"PATH"_s, u"/usr/local/bin:/usr/bin:/usr/bin/site_perl:/usr/bin/vendor_perl:/usr/bin/core_perl"_s},
             {u"HOME"_s, u"/build/home"_s}, {u"LANG"_s, u"C.UTF-8"_s}, {u"TERM"_s, u"dumb"_s}, {u"BUILDDIR"_s, u"/build/makepkg"_s},
             {u"PKGDEST"_s, u"/build/out"_s}, {u"SRCDEST"_s, u"/build/sources"_s}, {u"SRCPKGDEST"_s, u"/build"_s}, {u"LOGDEST"_s, u"/build"_s}})) {
        arguments << u"--setenv"_s << name << value;
    }
    return arguments;
}

/// The network, with what is needed to use it: the addresses of the name servers, which are often
/// kept outside of /etc, and the proxy.
QStringList network() {
    QStringList arguments{u"--share-net"_s};
    if (const auto servers = QFileInfo(u"/etc/resolv.conf"_s).canonicalFilePath(); servers.startsWith("/run/"_L1)) {
        arguments << u"--ro-bind"_s << servers << servers;
    }
    for (const auto* name : {"http_proxy", "https_proxy", "ftp_proxy", "all_proxy", "no_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY"}) {
        if (const auto value = qEnvironmentVariable(name); !value.isEmpty()) {
            arguments << u"--setenv"_s << QString::fromLatin1(name) << value;
        }
    }
    return arguments;
}

QStringList script(QLatin1StringView text, const QString& directory) {
    // --: a folder may be called like an option
    return {u"--"_s, u"/usr/bin/bash"_s, u"-c"_s, text, u"bash"_s, directory};
}

}  // namespace

namespace sandbox {

QStringList buildArguments(const Job& job) {
    return base(job) << network() << u"--bind"_s << job.work << u"/build"_s << u"--chdir"_s << u"/build"_s << script(BUILD, job.directory);
}

QStringList outlineArguments(const Job& job) {
    return base(job) << u"--tmpfs"_s << u"/build"_s << u"--chdir"_s << u"/build"_s << script(OUTLINE, job.directory);
}

QStringList stepArguments(const Job& job, const Step& step) {
    auto arguments = base(job);
    if (step.network) {
        arguments << network();
    }
    arguments << u"--bind"_s << job.work << u"/build"_s << u"--bind"_s << step.sources << u"/sources"_s;
    // makepkg wants to be able to write there in every step
    arguments << (step.builds ? QStringList{u"--bind"_s, step.out, u"/out"_s} : QStringList{u"--tmpfs"_s, u"/out"_s});
    for (const auto& [file, name] : std::to_array<std::pair<QString, QString>>(
             {{step.keys, u"/keys.gpg"_s}, {step.userSettings, u"/user.conf"_s}, {step.settings, u"/makepkg.conf"_s}})) {
        if (!file.isEmpty()) {
            arguments << u"--ro-bind"_s << file << name;
        }
    }
    arguments << u"--setenv"_s << u"PKGDEST"_s << u"/out"_s << u"--setenv"_s << u"SRCDEST"_s << u"/sources"_s
              << u"--chdir"_s << u"/build"_s << u"--"_s << u"/usr/bin/bash"_s << u"-c"_s << STEP << u"bash"_s;
    if (!step.settings.isEmpty()) {
        arguments << u"--config"_s << u"/makepkg.conf"_s;
    }
    return arguments << step.arguments;
}

QProcessEnvironment environment() {
    QProcessEnvironment env;
    env.insert(u"PATH"_s, u"/usr/bin"_s);
    env.insert(u"LANG"_s, u"C.UTF-8"_s);
    return env;
}

bool supported() {
    return ::syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION) >= SCOPED_ABI;
}

bool confine() noexcept {
    landlock_ruleset_attr rules{};
    rules.scoped = LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET | LANDLOCK_SCOPE_SIGNAL;
    // a kernel that does not know the scopes refuses the rules
    const auto ruleset = static_cast<int>(::syscall(SYS_landlock_create_ruleset, &rules, sizeof(rules), 0));
    if (ruleset < 0 || ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || ::syscall(SYS_landlock_restrict_self, ruleset, 0) != 0) {
        return false;
    }
    // a program started from a script may have been told to ignore it, and would pass that on:
    // the build could not be stopped then
    if (::signal(SIGINT, SIG_DFL) == SIG_ERR) {
        return false;
    }
    // the session's keys, which some programs keep passwords in; a kernel without keys has none
    if (::syscall(SYS_keyctl, KEYCTL_JOIN_SESSION_KEYRING, nullptr) < 0 && errno != ENOSYS) {
        return false;
    }
    // no file of this app that happens to be open is passed on
    return ::syscall(SYS_close_range, 3U, ~0U, CLOSE_RANGE_CLOEXEC) == 0;
}

void apply(QProcess& process, void (*prepare)()) {
    process.setProcessEnvironment(environment());
    process.setStandardInputFile(QProcess::nullDevice());
    process.setChildProcessModifier([&process, prepare] {
        if (prepare != nullptr) {
            prepare();
        }
        if (!confine()) {
            process.failChildProcessModifier("The sandbox could not be set up", errno);
        }
    });
}

}  // namespace sandbox
