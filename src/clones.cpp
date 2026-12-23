// SPDX-License-Identifier: GPL-3.0-or-later
#include "clones.hpp"
#include "appimagesource.hpp"

#include <QRegularExpression>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace {

const QRegularExpression& scpAddress() {
    static const QRegularExpression expression(u"^([A-Za-z0-9_][A-Za-z0-9._-]*)@([A-Za-z0-9][A-Za-z0-9.-]*):([^\\s:][^\\s]*)$"_s);
    return expression;
}

/// The last part of a path without ".git"; empty when that is no name for a folder.
QString folderName(const QString& path) {
    auto name = path.section(u'/', -1, -1, QString::SectionSkipEmpty);
    if (name.endsWith(".git"_L1)) {
        name.chop(4);
    }
    static const QRegularExpression usable(u"^[A-Za-z0-9_][A-Za-z0-9._+-]*$"_s);
    return usable.match(name).hasMatch() ? name : QString();
}

std::optional<clones::Link> named(const QString& url, const QString& path) {
    const auto name = folderName(path);
    return name.isEmpty() ? std::nullopt : std::optional{clones::Link{.url = url, .name = name}};
}

QString withoutSuffix(QString path) {
    while (path.endsWith(u'/')) {
        path.chop(1);
    }
    if (path.endsWith(".git"_L1)) {
        path.chop(4);
    }
    return path;
}

}  // namespace

namespace clones {

std::optional<Link> parseLink(const QString& text) {
    if (const auto source = appimage::parseSource(text)) {
        return named(u"https://%1.git"_s.arg(source->page()), source->repo);
    }
    const auto link = text.trimmed();
    if (const auto match = scpAddress().match(link); match.hasMatch()) {
        return named(link, match.captured(3));
    }
    const QUrl url(link, QUrl::StrictMode);
    static const QRegularExpression host(u"^[A-Za-z0-9][A-Za-z0-9.-]*$"_s);
    if (!url.isValid() || !host.match(url.host()).hasMatch() || url.hasQuery() || url.hasFragment() || !url.password().isEmpty()) {
        return std::nullopt;
    }
    static const QRegularExpression user(u"^[A-Za-z0-9_][A-Za-z0-9._-]*$"_s);
    const bool ssh = url.scheme() == "ssh"_L1 && (url.userName().isEmpty() || user.match(url.userName()).hasMatch());
    // a name in an https address is mostly a token
    if (!ssh && (url.scheme() != "https"_L1 || !url.userInfo().isEmpty())) {
        return std::nullopt;
    }
    return named(url.toString(QUrl::FullyEncoded), url.path());
}

QString displayRemote(const QString& url) {
    if (const auto match = scpAddress().match(url); match.hasMatch()) {
        return withoutSuffix(match.captured(2) + u'/' + match.captured(3));
    }
    const QUrl parsed(url);
    return parsed.host().isEmpty() ? url : withoutSuffix(parsed.host() + parsed.path());
}

State parseStatus(QStringView output) {
    State state;
    for (const auto line : output.split(u'\n', Qt::SkipEmptyParts)) {
        if (line.startsWith("# branch.head "_L1)) {
            const auto branch = line.sliced(14);
            state.branch      = branch == "(detached)"_L1 ? QString() : branch.toString();
        } else if (line.startsWith("# branch.ab "_L1)) {
            // only there when the remote still has the branch: "+1 -3"
            const auto counts = line.sliced(12).split(u' ');
            if (counts.size() == 2) {
                state.follows = true;
                state.ahead   = counts.at(0).sliced(1).toInt();
                state.behind  = counts.at(1).sliced(1).toInt();
            }
        } else if (!line.startsWith(u'#') && !line.startsWith(u'?') && !line.startsWith(u'!')) {
            ++state.changed;
        }
    }
    return state;
}

int downloadProgress(QStringView messages) {
    const auto lines = messages.split(u'\r').constLast().split(u'\n');
    // git ends a line before the next one is written, so the last part is mostly empty
    auto last = lines.constLast();
    if (last.trimmed().isEmpty()) {
        const auto parts = messages.trimmed();
        last             = parts.sliced(std::max(parts.lastIndexOf(u'\r'), parts.lastIndexOf(u'\n')) + 1);
    }
    static const QRegularExpression receiving(u"^Receiving objects:\\s+(\\d+)%"_s);
    const auto match = receiving.matchView(last);
    return match.hasMatch() && match.captured(1) != "100"_L1 ? match.captured(1).toInt() : -1;
}

QStringList blockingFiles(QStringView messages) {
    QStringList files;
    if (messages.contains("would be overwritten by"_L1)) {
        for (const auto line : messages.split(u'\n')) {
            if (line.startsWith(u'\t')) {
                files << line.trimmed().toString();
            }
        }
    }
    return files;
}

QString reason(QStringView messages) {
    QString found;
    for (const auto line : messages.split(u'\n')) {
        for (const auto prefix : {"fatal: "_L1, "error: "_L1}) {
            // the first one is the cause, what follows mostly its effect
            if (line.startsWith(prefix) && found.isEmpty()) {
                found = line.sliced(prefix.size()).trimmed().toString();
            }
        }
    }
    return found;
}

}  // namespace clones
