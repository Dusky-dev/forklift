// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>

/// Clones of git projects in folders of the user: reading the link the user gave and what
/// git prints about a clone. Text handling only, git is run by CloneClient.
namespace clones {

/// What `git clone` is given.
struct Link {
    QString url;
    QString name;  ///< of the folder it makes

    bool operator==(const Link&) const = default;
};

/// Reads the link of a project on GitHub, Codeberg or GitLab.com, any page below it or just
/// "owner/repo", like appimage::parseSource(), and else the https or ssh address of a
/// repository anywhere, "git@host:path" too. Nothing for anything else, for example a local
/// path, or an address with a password in it, which would end up in the record.
std::optional<Link> parseLink(const QString& text);

/// "host/owner/repo" for the address of a remote, without a name and password in it. A local
/// path stays as it is.
QString displayRemote(const QString& url);

/// How a clone stands to the branch it follows, as of the last fetch.
struct State {
    QString branch;         ///< empty when none is checked out
    bool follows = false;   ///< the branch has one on the remote to compare with
    int behind   = 0;       ///< commits of the remote that are not here
    int ahead    = 0;       ///< commits that are only here
    int changed  = 0;       ///< files with changes that are not committed

    bool operator==(const State&) const = default;
};

/// Reads the output of `git status --porcelain=v2 --branch`.
State parseStatus(QStringView output);

/// Percent of the download in the last progress line git wrote; -1 when it is at something else.
int downloadProgress(QStringView messages);

/// The files git names as being in the way of an update.
QStringList blockingFiles(QStringView messages);

/// The line that says what went wrong; empty when there is none.
QString reason(QStringView messages);

}  // namespace clones
